extends SceneTree
## Run with Godot 4.7.2 from a working copy of the source ANIMA project.

const EXPORTS := [
	["level_03", "level-03-hall", "", ["Hall", "Platforms"]],
	["level_04", "level-04-backrooms-tile", "Tile", ["Floor", "Ceiling", "Walls", "Lights"]],
	["level_05", "level-05-shaft", "", ["Shaft", "Pit", "Rim", "Course"]],
	["level_05", "level-05-grate", "Grate", ["."]],
	["level_05", "level-05-button", "TopButton", ["."]],
	["level_05", "level-05-water-surface", "Water", ["Surface"]],
	["scene_door", "scene-door", "", ["Hinge", "Void"]],
	["enemies/shadow_octopus", "shadow-octopus-body", "", ["Body/Head", "Body/Mantle", "Body/EyeL", "Body/EyeR"]],
	["level_02", "level-02-corridor", "", ["Corridor"]],
]

var output_directory: String
var material_names := PackedStringArray()
var material_definitions := PackedStringArray()
var vertex_offset: int
var triangle_count: int
var mesh_count: int


func _initialize() -> void:
	_export_all.call_deferred()


func _export_all() -> void:
	var arguments := OS.get_cmdline_user_args()
	if arguments.size() != 1 or not arguments[0].is_absolute_path():
		push_error("Usage: godot --headless --path SOURCE --script EXPORTER -- ABSOLUTE_OUTPUT_DIRECTORY")
		quit(2)
		return
	output_directory = arguments[0]
	if DirAccess.make_dir_recursive_absolute(output_directory.path_join("textures")) != OK:
		push_error("Could not create the export directory: " + output_directory)
		quit(1)
		return
	for recipe in EXPORTS:
		if not await _export_asset(recipe[0], recipe[1], recipe[2], recipe[3]):
			quit(1)
			return
	var materials := FileAccess.open(output_directory.path_join("materials.mtl"), FileAccess.WRITE)
	if materials == null:
		push_error("Could not write materials.mtl in " + output_directory)
		quit(1)
		return
	materials.store_string("\n".join(material_definitions).strip_edges() + "\n")
	quit()


func _disable_gameplay(node: Node) -> void:
	# WallBlock builds the authored boxes and their material when it enters the tree.
	# Keep its internal geometry children and disable the rest of the scene scripts.
	if not node is WallBlock:
		node.set_script(null)
	if node is AudioStreamPlayer:
		node.autoplay = false
	if node is CSGShape3D:
		node.use_collision = false
	for child in node.get_children(true):
		_disable_gameplay(child)


func _export_asset(scene_name: String, asset_name: String, anchor_path: String, mesh_paths: Array) -> bool:
	var scene := load("res://scenes/" + scene_name + ".tscn") as PackedScene
	if scene == null:
		push_error("Could not load scene " + scene_name)
		return false
	var instance := scene.instantiate() as Node3D
	_disable_gameplay(instance)
	if scene_name == "level_03":
		# Cook the pit surface separately so the World can leave it out of traversal collision.
		var pit_floor := instance.get_node_or_null("Hall/PitFloor") as CSGBox3D
		if pit_floor == null or not pit_floor.material is ShaderMaterial:
			push_error("Expected a textured CSG pit floor at Hall/PitFloor in " + scene_name)
			instance.free()
			return false
		var pit_material := pit_floor.material.duplicate() as ShaderMaterial
		pit_material.resource_name = "abyss_pit_floor"
		pit_floor.material = pit_material
	root.add_child(instance)
	# CSG baking publishes updated surfaces on the next process frame.
	await process_frame
	await process_frame
	var anchor: Node3D = instance if anchor_path.is_empty() else instance.get_node_or_null(anchor_path)
	var file := FileAccess.open(output_directory.path_join(asset_name + ".obj"), FileAccess.WRITE)
	if anchor == null or file == null:
		push_error("Could not resolve the anchor or open the output for " + asset_name)
		instance.free()
		return false
	var world_to_asset := anchor.global_transform.affine_inverse()
	vertex_offset = 1
	mesh_count = 0
	triangle_count = 0
	file.store_line("# Exported from scenes/%s.tscn in ANIMA with Godot 4.7.2." % scene_name)
	file.store_line("mtllib materials.mtl")
	for path: String in mesh_paths:
		var mesh_node := anchor.get_node_or_null(path)
		if mesh_node == null or not _visit_meshes(mesh_node, instance, world_to_asset, file):
			push_error("Could not export %s from %s" % [path, scene_name])
			instance.free()
			return false
	instance.free()
	if triangle_count == 0:
		push_error("No triangles exported for " + asset_name)
		return false
	print("%s: %d meshes, %d triangles" % [asset_name, mesh_count, triangle_count])
	return true


func _visit_meshes(node: Node, instance: Node3D, world_to_asset: Transform3D, file: FileAccess) -> bool:
	if node is Node3D and not node.visible:
		return true
	if node is CSGShape3D or node is MeshInstance3D:
		var mesh: Mesh = node.bake_static_mesh() if node is CSGShape3D else node.mesh
		if mesh == null or mesh.get_surface_count() == 0:
			push_error("Missing evaluated mesh at " + str(instance.get_path_to(node)))
			return false
		var name_node := node.get_parent() if node.get_parent() is WallBlock else node
		var name := str(instance.get_path_to(name_node)).replace("/", "-")
		file.store_line("o " + name)
		for surface in mesh.get_surface_count():
			var material := mesh.surface_get_material(surface)
			if node is MeshInstance3D:
				material = node.get_active_material(surface)
			var material_name := _register_material(material)
			if material_name.is_empty():
				return false
			file.store_line("usemtl " + material_name)
			if not _write_surface(mesh.surface_get_arrays(surface), material, node.global_transform, world_to_asset, file):
				return false
		mesh_count += 1
		# A CSG root's output already includes all its CSG children.
		return true
	for child in node.get_children(true):
		if not _visit_meshes(child, instance, world_to_asset, file):
			return false
	return true


func _write_surface(arrays: Array, material: Material, mesh_to_world: Transform3D,
		world_to_asset: Transform3D, file: FileAccess) -> bool:
	var positions: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
	var normals: PackedVector3Array = arrays[Mesh.ARRAY_NORMAL]
	var uv: PackedVector2Array = arrays[Mesh.ARRAY_TEX_UV]
	var indices: PackedInt32Array = arrays[Mesh.ARRAY_INDEX] if arrays[Mesh.ARRAY_INDEX] != null else PackedInt32Array()
	var corner_count := positions.size() if indices.is_empty() else indices.size()
	if positions.size() != normals.size() or corner_count % 3 != 0:
		push_error("Expected complete normals and triangle topology.")
		return false

	var mesh_to_asset := world_to_asset * mesh_to_world
	var normal_to_asset := mesh_to_asset.basis.inverse().transposed()
	var psx := _is_psx_material(material)
	var world_uv: bool = psx and (material as ShaderMaterial).get_shader_parameter("world_uv") == true
	var uv_scale := Vector2.ONE
	var world_scale := 1.0
	if psx:
		var shader := material as ShaderMaterial
		var authored_uv_scale: Variant = shader.get_shader_parameter("uv_scale")
		if authored_uv_scale is Vector2:
			uv_scale = authored_uv_scale
		if world_uv:
			world_scale = shader.get_shader_parameter("world_uv_scale")

	for index in positions.size():
		var position := mesh_to_asset * positions[index]
		var normal := (normal_to_asset * normals[index]).normalized()
		var texture_uv := uv[index] * uv_scale if index < uv.size() else Vector2.ZERO
		if world_uv:
			var position_world := mesh_to_world * positions[index]
			var axis := (mesh_to_world.basis * normals[index]).abs()
			if axis.y >= axis.x and axis.y >= axis.z:
				texture_uv = Vector2(position_world.x, position_world.z) * world_scale
			elif axis.x >= axis.z:
				texture_uv = Vector2(position_world.z, -position_world.y) * world_scale
			else:
				texture_uv = Vector2(position_world.x, -position_world.y) * world_scale
		file.store_line("v %.8f %.8f %.8f" % [position.x, position.y, position.z])
		file.store_line("vt %.8f %.8f" % [texture_uv.x, 1.0 - texture_uv.y])
		file.store_line("vn %.8f %.8f %.8f" % [normal.x, normal.y, normal.z])

	# Godot's front faces wind clockwise. OBJ uses counterclockwise winding.
	var order := [0, 2, 1] if mesh_to_asset.basis.determinant() > 0.0 else [0, 1, 2]
	for first in range(0, corner_count, 3):
		var corners := PackedStringArray()
		for corner: int in order:
			var index := (first + corner) if indices.is_empty() else indices[first + corner]
			var obj_index := vertex_offset + index
			corners.append("%d/%d/%d" % [obj_index, obj_index, obj_index])
		file.store_line("f " + " ".join(corners))
	vertex_offset += positions.size()
	triangle_count += corner_count / 3
	return true


func _is_psx_material(material: Material) -> bool:
	return material is ShaderMaterial and (material as ShaderMaterial).shader.resource_path.ends_with("/psx_lit.gdshader")


func _register_material(material: Material) -> String:
	var name := "Unassigned-CSG-face"
	var base := Color(0.5, 0.5, 0.5)
	var emission := Color.BLACK
	var texture: Texture2D
	if material is ShaderMaterial:
		var source_name := material.resource_path.get_file()
		name = source_name.get_slice("::", 1) if "::" in source_name else source_name.get_basename()
		if source_name.is_empty() and not material.resource_name.is_empty():
			name = material.resource_name
		if _is_psx_material(material):
			var albedo: Variant = material.get_shader_parameter("albedo")
			base = albedo if albedo is Color else Color.WHITE
			texture = material.get_shader_parameter("albedo_texture")
			var emission_color: Variant = material.get_shader_parameter("emission")
			var emission_energy: Variant = material.get_shader_parameter("emission_energy")
			if emission_color is Color and emission_energy is float:
				emission = emission_color * emission_energy
		else:
			match material.shader.resource_path.get_file():
				"water_psx.gdshader":
					base = material.get_shader_parameter("shallow_color")
				"shadow_core.gdshader":
					base = Color.BLACK
				"glow_eye.gdshader":
					base = Color(0.7, 0.88, 1.0)
				_:
					push_error("Unsupported material shader: " + material.shader.resource_path)
					return ""
	elif material is StandardMaterial3D:
		name = material.resource_path.get_slice("::", 1)
		base = material.albedo_color
		texture = material.albedo_texture
	elif material != null:
		push_error("Unsupported material type: " + material.get_class())
		return ""
	if name in material_names:
		return name
	var definition := "newmtl %s\nKd %.8f %.8f %.8f\nPr 1\nPm 0\n" % [name, base.r, base.g, base.b]
	if emission.r > 0.0 or emission.g > 0.0 or emission.b > 0.0:
		definition += "Ke %.8f %.8f %.8f\n" % [emission.r, emission.g, emission.b]
	if texture != null:
		var relative := "textures/" + texture.resource_path.get_file()
		var bytes := FileAccess.get_file_as_bytes(texture.resource_path)
		var copy := FileAccess.open(output_directory.path_join(relative), FileAccess.WRITE)
		if bytes.is_empty() or copy == null:
			push_error("Could not copy texture " + texture.resource_path)
			return ""
		copy.store_buffer(bytes)
		definition += "map_Kd " + relative + "\n"
	material_names.append(name)
	material_definitions.append(definition)
	return name
