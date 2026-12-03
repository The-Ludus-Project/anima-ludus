#include <ludus/content/scene_cook/scene_assets.h>
#include <ludus/foundation/base/core.h>
#include <ludus/foundation/identity/uuid.hpp>
#include <ludus/foundation/strings/string.hpp>
#include <ludus/platform/entropy.h>

#include <cstdio>
#include <string_view>

namespace
{
namespace foundation = ludus::foundation;
namespace identity = foundation::identity;
namespace scene = ludus::content::scene_cook;

struct Source final
{
    std::string_view Directory;
    std::string_view Entry;
    std::string_view ImportId;
};

// These import IDs belong to the source assets. Keep them stable so that a
// fresh cook resolves the mesh and material IDs in the authored World.
constexpr Source SOURCES[] = {
    {"opening/room", "room.obj", "70aaf634-1e06-435c-9534-1572a8924339"},
    {"opening/props", "table.glb", "372af39d-c929-420c-8f93-07a089f1f74f"},
    {"opening/props", "filing-cabinet.glb", "5b13fa71-ace1-406b-8e57-c55c58d18f84"},
    {"opening/props", "cage.glb", "854ffbf6-ec6a-4223-8945-9f9825877dfd"},
    {"opening/props", "chair.glb", "8e945f48-7971-4f49-b86b-618e8f511a6b"},
    {"opening/props", "drawer.glb", "013a7eca-7e1d-4950-8169-702cf81a63f3"},
    {"opening/props", "flashlight.obj", "1725b95f-5746-4bbc-9d5e-cca7fda7bdf6"},
    {"opening/room", "level-02.obj", "c924825e-56f6-467b-b776-a46cd738e141"},
    {"backrooms", "backrooms-materials.obj", "69df6e23-699d-400c-b1bc-43f687903f21"},
};

struct ImportIdentities final
{
    identity::Uuid ImportId;
    identity::EntropySource System;
    bool HasUsedImportId = false;
    bool HasEntropyFailure = false;
};

void GenerateImportUuid(void* context, foundation::uint8 (&outBytes)[identity::UUID_BYTE_COUNT]) noexcept
{
    ImportIdentities& identities = *static_cast<ImportIdentities*>(context);
    identity::Uuid value = identities.ImportId;
    if (identities.HasUsedImportId == true)
    {
        value = {};
        if (identity::TryGenerateUuidV4(identities.System, value) != identity::UuidStatus::Success)
        {
            identities.HasEntropyFailure = true;
        }
    }
    for (foundation::usize i = 0; i < identity::UUID_BYTE_COUNT; ++i)
    {
        outBytes[i] = value.Bytes[i];
    }
    identities.HasUsedImportId = true;
}

void ReportFailure(std::string_view operation, std::string_view message) noexcept
{
    std::fprintf(stderr,
                 "%.*s: %.*s\n",
                 static_cast<int>(operation.size()),
                 operation.data(),
                 static_cast<int>(message.size()),
                 message.data());
}
} // namespace

int main(int argumentCount, char** arguments)
{
    if (argumentCount != 2)
    {
        std::fputs("Usage: anima-cook-opening ABSOLUTE_PROJECT_ROOT\n", stderr);
        return 2;
    }

    const std::string_view root = arguments[1];
    const identity::EntropySource system = ludus::platform::GetSystemEntropySource();
    const scene::AssetOptions levelOptions{.EntropyOrNull = &system};
    scene::AssetError error;
    foundation::Array<foundation::uint8> level;
    if (scene::CreateLevel("ANIMA Resource Imports", levelOptions, level, error) == false)
    {
        ReportFailure("Create import level", error.Message.View());
        return 1;
    }

    for (const Source& source : SOURCES)
    {
        ImportIdentities context{.System = system};
        if (identity::TryParseUuid(source.ImportId.data(),
                                   source.ImportId.size(),
                                   identity::UuidPolicy::RequireVersion4,
                                   context.ImportId) != identity::UuidStatus::Success)
        {
            ReportFailure(source.Entry, "Invalid import identity");
            return 1;
        }
        const scene::UuidSource identities{.Generate = GenerateImportUuid, .ContextOrNull = &context};
        const scene::AssetOptions options{.UuidsOrNull = &identities, .SourceEntry = source.Entry};
        const std::string_view directoryParts[] = {root, "/assets/source/", source.Directory};
        foundation::String directory;
        if (directory.TryAppendMany(directoryParts) != foundation::StringStatus::Ok)
        {
            ReportFailure(source.Entry, "Cannot build the source directory path");
            return 1;
        }

        foundation::Array<foundation::uint8> imported;
        const bool isImported =
            scene::ImportScene(root, directory.GetView(), {level.GetData(), level.GetSize()}, options, imported, error);
        if (isImported == false || context.HasEntropyFailure == true)
        {
            ReportFailure(source.Entry,
                          context.HasEntropyFailure == true ? std::string_view{"System UUID generation failed"}
                                                            : error.Message.View());
            return 1;
        }
        level = foundation::Move(imported);
    }
    return 0;
}
