"""Extract the ANIMA cat's authored rig and 30 Hz tracks for the Ludus SDK cooker."""

import argparse
import hashlib
import json
import math
from pathlib import Path
import struct

SAMPLE_RATE = 30
SAMPLE_TIME_TOLERANCE = 0.000001
SOURCE_CLIPS = {
    "canine_000007": ("walk", True),
    "canine_000011": ("unassigned", False),
    "canine_000020": ("jump", False),
    "canine_000030": ("scratch", False),
    "canine_000033": ("run", True),
}


def identity(name):
    return int.from_bytes(hashlib.sha256(name.encode()).digest()[:8], "big")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def read_glb(source):
    require(len(source) >= 20, "the GLB header is incomplete")
    magic, version, length, json_bytes, json_type = struct.unpack_from("<4sIII4s", source)
    require((magic, version, length, json_type) == (b"glTF", 2, len(source), b"JSON"),
            "expected a glTF 2 binary document")
    binary_header = 20 + json_bytes
    require(binary_header + 8 <= len(source), "the GLB binary chunk header is missing")
    binary_bytes, binary_type = struct.unpack_from("<I4s", source, binary_header)
    binary_start = binary_header + 8
    require(binary_type == b"BIN\0" and binary_start + binary_bytes == len(source),
            "expected one embedded GLB buffer")
    model = json.loads(source[20:binary_header])
    require(len(model["buffers"]) == 1 and "uri" not in model["buffers"][0],
            "external animation buffers are unsupported")
    return model, memoryview(source)[binary_start:]


def read_accessor(model, binary, index, kind, components):
    accessor = model["accessors"][index]
    view = model["bufferViews"][accessor["bufferView"]]
    require(accessor["type"] == kind and accessor["componentType"] == 5126
            and "sparse" not in accessor and not accessor.get("normalized", False)
            and view["buffer"] == 0, f"accessor {index} needs ordinary float {kind} samples")
    record = struct.Struct("<" + "f" * components)
    stride = view.get("byteStride", record.size)
    offset_view = view.get("byteOffset", 0)
    size_view = view["byteLength"]
    offset_accessor = accessor.get("byteOffset", 0)
    count = accessor["count"]
    require(count > 0 and stride >= record.size and offset_accessor >= 0
            and offset_accessor + (count - 1) * stride + record.size <= size_view
            and 0 <= offset_view <= offset_view + size_view <= len(binary),
            f"accessor {index} exceeds its buffer view")
    values = [record.unpack_from(binary, offset_view + offset_accessor + i * stride) for i in range(count)]
    require(all(math.isfinite(value) for row in values for value in row), f"nonfinite accessor {index}")
    return values


def read_rig(model, binary):
    nodes = model["nodes"]
    require(len(model["skins"]) == 1, "expected the cat's single armature")
    skin = model["skins"][0]
    palette = skin["joints"]
    require(len(palette) == len(set(palette)) and all(0 <= index < len(nodes) for index in palette),
            "invalid mesh palette joint indices")
    palette_set = set(palette)
    parented = {child for index in palette for child in nodes[index].get("children", [])}
    roots = palette_set - parented
    require(len(roots) == 1, "expected a single root joint")
    joint_indices = {}
    joints = []

    def visit(index, parent):
        require(index in palette_set and index not in joint_indices, "skin must be a connected joint tree")
        node = nodes[index]
        require("matrix" not in node, "joint matrix must be authored as TRS")
        label = node["name"]
        joint_index = len(joints)
        joint_indices[index] = joint_index
        joint = {
            "id": identity("anima/cat/joint/" + label), "name": label, "source_node": index,
            "parent": parent, "subtree_end": 0,
            "translation": node.get("translation", (0, 0, 0)),
            "rotation": node.get("rotation", (0, 0, 0, 1)), "scale": node.get("scale", (1, 1, 1)),
        }
        joints.append(joint)
        for child in node.get("children", []):
            visit(child, joint_index)
        joint["subtree_end"] = len(joints)

    visit(roots.pop(), None)
    require(len(joints) == len(palette), "hierarchy does not cover the mesh palette")
    inverses = read_accessor(model, binary, skin["inverseBindMatrices"], "MAT4", 16)
    require(len(inverses) == len(palette), "inverse bind count does not match the mesh palette")
    require(all((matrix[3], matrix[7], matrix[11], matrix[15]) == (0, 0, 0, 1)
                for matrix in inverses), "expected affine inverse bind matrices")
    bindings = [{"joint": joint_indices[index], "inverse_bind_column_major": matrix}
                for index, matrix in zip(palette, inverses)]
    return joints, joint_indices, bindings


def read_clips(model, binary, joints, joint_indices):
    clips = {}
    layout = {"translation": ("VEC3", 3), "rotation": ("VEC4", 4)}
    for animation in model["animations"]:
        name = animation["name"]
        require(name in SOURCE_CLIPS and name not in clips, f"unexpected animation {name}")
        by_joint = [{} for _ in joints]
        sample_count = None
        for channel in animation["channels"]:
            target = channel["target"]
            path = target["path"]
            sampler = animation["samplers"][channel["sampler"]]
            require(path in layout and target["node"] in joint_indices
                    and sampler.get("interpolation", "LINEAR") == "LINEAR",
                    f"unsupported {path} channel in {name}")
            times = read_accessor(model, binary, sampler["input"], "SCALAR", 1)
            values = read_accessor(model, binary, sampler["output"], *layout[path])
            sample_count = len(times) if sample_count is None else sample_count
            require(len(times) == sample_count == len(values) and
                    all(abs(time[0] - index / SAMPLE_RATE) < SAMPLE_TIME_TOLERANCE
                        for index, time in enumerate(times)), f"{name} needs a uniform 30 Hz timeline")
            tracks = by_joint[joint_indices[target["node"]]]
            require(path not in tracks, f"duplicate {path} channel in {name}")
            tracks[path] = values
        require(sample_count is not None and sample_count > 1 and
                all(set(tracks) == set(layout) for tracks in by_joint), f"incomplete clip {name}")
        poses = [(tracks["translation"][sample], tracks["rotation"][sample], joint["scale"])
                 for sample in range(sample_count) for joint, tracks in zip(joints, by_joint)]
        role, loop = SOURCE_CLIPS[name]
        clips[name] = dict(id=identity("anima/cat/clip/" + name), role=role, loop=loop,
                           samples=sample_count, poses=poses)
    require(set(clips) == set(SOURCE_CLIPS), "expected all five source animations")
    return clips


def cpp_values(values):
    return "{" + ", ".join(f"{float(value):.9e}F" for value in values) + "}"


def cpp_transform(translation, rotation, scale):
    return "{" + ", ".join(cpp_values(value) for value in (translation, rotation, scale)) + "}"


def write_header(file, joints, bindings, clips, skeleton_id, revision):
    def write(line):
        file.write(line + "\n")

    write("// Generated from the ANIMA cat GLB. Rebuild the cooker to regenerate.")
    write("#pragma once")
    write("namespace anima::cat_data {")
    write(f"inline constexpr foundation::uint64 AUTHORING_ID = {skeleton_id}ULL;")
    write(f"inline constexpr foundation::uint64 SOURCE_REVISION = {revision}ULL;")
    write(f"inline constexpr foundation::float64 SAMPLE_RATE = {SAMPLE_RATE}.0;")
    write("inline constexpr animation::SkeletonJointRecord JOINTS[] = {")
    for joint in joints:
        parent = "animation::NO_PARENT_JOINT" if joint["parent"] is None else str(joint["parent"])
        transform = cpp_transform(joint["translation"], joint["rotation"], joint["scale"])
        write(f'    {{{joint["id"]}ULL, {parent}, {joint["subtree_end"]}, {transform}}},')
    write("};")
    write("inline constexpr foundation::uint64 TRACK_JOINT_IDS[] = {")
    for joint in joints:
        write(f'    {joint["id"]}ULL,')
    write("};")
    write("inline constexpr animation::SkinBindingJointRecord BINDS[] = {")
    for binding in bindings:
        joint = joints[binding["joint"]]
        matrix = binding["inverse_bind_column_major"]
        columns = "{" + ", ".join(cpp_values(matrix[start:start + 3]) for start in (0, 4, 8)) + "}"
        write(f'    {{{joint["id"]}ULL, {{{columns}, {cpp_values(matrix[12:15])}}}}},')
    write("};")
    for index, clip in enumerate(clips.values()):
        write(f"inline constexpr foundation::math::TransformTRS POSES_{index}[] = {{")
        for pose in clip["poses"]:
            write("    " + cpp_transform(*pose) + ",")
        write("};")
    write("inline constexpr ClipSource CLIPS[] = {")
    for index, (name, clip) in enumerate(clips.items()):
        wrap = "Loop" if clip["loop"] else "Clamp"
        write(f'    {{"{name}.lacl", {clip["id"]}ULL, {clip["samples"]}, animation::ClipWrapMode::{wrap}, '
              f'POSES_{index}}},')
    write("};")
    write("}")


def export(source_path, output):
    source = source_path.read_bytes()
    model, binary = read_glb(source)
    joints, joint_indices, bindings = read_rig(model, binary)
    clips = read_clips(model, binary, joints, joint_indices)
    digest = hashlib.sha256(source).hexdigest()
    revision = int(digest[:16], 16)
    skeleton_id = identity("anima/cat/skeleton")
    output.mkdir(parents=True, exist_ok=True)
    with (output / "cat_animation_data.hpp").open("w") as file:
        write_header(file, joints, bindings, clips, skeleton_id, revision)
    # Use hex strings for full-width identities in JSON readers that store numbers as doubles.
    for joint in joints:
        joint["id"] = f'{joint["id"]:016x}'
    rig = dict(version=1, source="assets/source/characters/cat.glb", source_sha256=digest,
               authoring_id=f"{skeleton_id:016x}", revision=f"{revision:016x}", meters_per_unit=1,
               sample_rate_hz=SAMPLE_RATE, joints=joints, skin_palette=bindings,
               clips=[dict(file=name + ".lacl", id=f'{clip["id"]:016x}', role=clip["role"],
                           loop=clip["loop"], samples=clip["samples"]) for name, clip in clips.items()])
    (output / "rig.json").write_text(json.dumps(rig, indent=2) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        export(args.source, args.output)
    except (OSError, ValueError, KeyError, IndexError, TypeError, struct.error) as error:
        parser.exit(1, f"ANIMA cat export failed: {error}\n")
