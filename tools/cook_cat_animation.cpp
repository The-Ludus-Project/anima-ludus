#include <ludus/animation/compressed_clip.hpp>
#include <ludus/animation/cook/compressed_clip_cook.hpp>
#include <ludus/animation/skin_binding.hpp>
#include <ludus/content/content.h>

#include <cstdio>
#include <iterator>
#include <string_view>

namespace anima
{
namespace animation = ludus::animation;
namespace content = ludus::content;
namespace foundation = ludus::foundation;
namespace math = foundation::math;

struct ClipSource final
{
    const char* Filename;
    foundation::uint64 Id;
    foundation::uint32 SampleCount;
    animation::ClipWrapMode WrapMode;
    foundation::BorrowedView<const math::TransformTRS> Samples;
};
} // namespace anima

#include "cat_animation_data.hpp"

namespace
{
using namespace anima;
using animation::AnimationStatus;
using foundation::float32;
using foundation::float64;
using foundation::uint8;
using foundation::usize;

constexpr usize PALETTE_COUNT = std::size(cat_data::BINDS);
constexpr usize PROBES_PER_INTERVAL = 2;
constexpr float32 SHELL_METERS = animation::cook::DEFAULT_COOK_SHELL_DISTANCE_METERS;
constexpr float32 MAX_ERROR_METERS = 0.0005F;

[[nodiscard]] bool ReportFailure(const char* operation) noexcept
{
    std::fprintf(stderr, "ANIMA cat animation: %s\n", operation);
    return false;
}

[[nodiscard]] bool CheckStatus(AnimationStatus status, const char* operation) noexcept
{
    if (status != AnimationStatus::Success)
    {
        std::fprintf(stderr,
                     "ANIMA cat animation: %s failed with status %u\n",
                     operation,
                     static_cast<unsigned>(status));
        return false;
    }
    return true;
}

[[nodiscard]] bool CheckPackage(const animation::Skeleton& skeleton,
                                const animation::SkinBinding& binding,
                                const animation::Clip& reference,
                                foundation::BorrowedView<const uint8> bytes,
                                float32& outWorstError) noexcept
{
    animation::CompressedClip compressed;
    animation::CompressedClipDecoder decoder;
    animation::LocalPose referenceLocal;
    animation::LocalPose decodedLocal;
    animation::ComponentPose referenceComponent;
    animation::ComponentPose decodedComponent;
    if (CheckStatus(animation::TryPrepareCompressedClip(bytes, skeleton, {}, compressed), "read compressed clip") ==
            false ||
        CheckStatus(animation::TryPrepareCompressedClipDecoder(compressed.GetTrackCount(), decoder),
                    "prepare decoder") == false ||
        CheckStatus(animation::TryPrepareLocalPose(skeleton, referenceLocal), "prepare reference pose") == false ||
        CheckStatus(animation::TryPrepareLocalPose(skeleton, decodedLocal), "prepare decoded pose") == false ||
        CheckStatus(animation::TryPrepareComponentPose(skeleton, referenceComponent),
                    "prepare reference component pose") == false ||
        CheckStatus(animation::TryPrepareComponentPose(skeleton, decodedComponent), "prepare decoded component pose") ==
            false)
    {
        return false;
    }
    if (compressed.GetIdentity() != reference.GetIdentity() ||
        compressed.GetSourceFingerprint() != reference.GetFingerprint())
    {
        return ReportFailure("clip differs from the authored source; regenerate the resource pack");
    }

    math::Affine3 referencePalette[PALETTE_COUNT];
    math::Affine3 decodedPalette[PALETTE_COUNT];
    math::Affine3 bindToMesh[PALETTE_COUNT];
    const foundation::BorrowedView<const math::Affine3> inverseBinds = binding.GetInverseBindTransforms();
    for (usize joint = 0; joint < PALETTE_COUNT; ++joint)
    {
        if (math::TryInverse(inverseBinds[joint], bindToMesh[joint]) != math::MathStatus::Success)
        {
            return ReportFailure("could not resolve test points around an inverse bind");
        }
    }
    constexpr math::Vector3 CHECK_POINTS[] = {
        {0, 0, 0},
        {SHELL_METERS, 0, 0},
        {0, SHELL_METERS, 0},
        {0, 0, SHELL_METERS},
    };
    float32 worstError = 0;
    const usize probes = (reference.GetSampleCount() - 1) * PROBES_PER_INTERVAL;
    for (usize probe = 0; probe <= probes; ++probe)
    {
        const float64 time =
            reference.GetDurationSeconds() * static_cast<float64>(probe) / static_cast<float64>(probes);
        if (CheckStatus(animation::TrySampleClip(reference, time, referenceLocal), "sample authored pose") == false ||
            CheckStatus(decoder.TrySampleClip(compressed, time, decodedLocal), "decode pose") == false ||
            CheckStatus(animation::TryEvaluateComponentPose(skeleton, referenceLocal, referenceComponent),
                        "evaluate authored joints") == false ||
            CheckStatus(animation::TryEvaluateComponentPose(skeleton, decodedLocal, decodedComponent),
                        "evaluate decoded joints") == false ||
            CheckStatus(animation::TryComputeSkinningPalette(binding, referenceComponent, referencePalette),
                        "evaluate authored skin palette") == false ||
            CheckStatus(animation::TryComputeSkinningPalette(binding, decodedComponent, decodedPalette),
                        "evaluate decoded skin palette") == false)
        {
            return false;
        }
        for (usize joint = 0; joint < PALETTE_COUNT; ++joint)
        {
            for (const math::Vector3 pointJoint : CHECK_POINTS)
            {
                const math::Vector3 pointMesh = math::TransformPoint(bindToMesh[joint], pointJoint);
                const math::Vector3 expectedComponent = math::TransformPoint(referencePalette[joint], pointMesh);
                const math::Vector3 decodedComponentPoint = math::TransformPoint(decodedPalette[joint], pointMesh);
                const float32 error = math::Length(decodedComponentPoint - expectedComponent);
                worstError = math::Max(worstError, error);
            }
        }
    }
    outWorstError = worstError;
    return worstError <= MAX_ERROR_METERS;
}

[[nodiscard]] bool CookOrVerify(const ClipSource& source,
                                const animation::Skeleton& skeleton,
                                const animation::SkinBinding& binding,
                                std::string_view directory,
                                bool shouldCook) noexcept
{
    const animation::ClipPackage input{
        .Identity = {source.Id, cat_data::SOURCE_REVISION},
        .DurationSeconds = static_cast<float64>(source.SampleCount - 1) / cat_data::SAMPLE_RATE,
        .SampleRateHertz = cat_data::SAMPLE_RATE,
        .SampleCount = source.SampleCount,
        .WrapMode = source.WrapMode,
        .TrackJointIds = cat_data::TRACK_JOINT_IDS,
        .Samples = source.Samples,
    };
    animation::Clip reference;
    if (CheckStatus(animation::TryPrepareClip(input, skeleton, {}, reference), "prepare authored clip") == false)
    {
        return false;
    }

    foundation::Array<uint8> cooked;
    content::Bytes existing;
    foundation::BorrowedView<const uint8> bytes;
    if (shouldCook == true)
    {
        animation::cook::CompressedClipCookResult result;
        if (CheckStatus(animation::cook::TryCookCompressedClip(reference, skeleton, {}, cooked, result), "cook clip") ==
            false)
        {
            return false;
        }
        bytes = {cooked.GetData(), cooked.GetSize()};
    }
    else
    {
        if (content::ReadFile(directory, source.Filename, animation::DEFAULT_COMPRESSED_CLIP_MAX_BYTES, existing) !=
            content::Status::Ok)
        {
            return ReportFailure("could not read the checked-in animation package");
        }
        bytes = {existing.Data().data(), existing.Data().size()};
    }

    float32 worstError = 0;
    if (CheckPackage(skeleton, binding, reference, bytes, worstError) == false)
    {
        std::fprintf(stderr,
                     "%s: verification failed, worst measured error %.6f m\n",
                     source.Filename,
                     static_cast<double>(worstError));
        return false;
    }
    if (shouldCook == true &&
        content::SaveFile(directory, source.Filename, {cooked.GetData(), cooked.GetSize()}, nullptr) !=
            content::Status::Ok)
    {
        return ReportFailure("could not write the LACL package; use an existing empty output directory");
    }
    std::printf("%s: %u samples, %zu bytes, worst measured skinning error %.6f m\n",
                source.Filename,
                source.SampleCount,
                bytes.GetSize(),
                static_cast<double>(worstError));
    return true;
}
} // namespace

int main(int argumentCount, char** arguments)
{
    constexpr int EXPECTED_ARGUMENTS = 3;
    if (argumentCount != EXPECTED_ARGUMENTS)
    {
        std::fputs("Usage: anima-cook-cat (--cook | --verify) ANIMATION_DIRECTORY\n", stderr);
        return 2;
    }
    const std::string_view mode = arguments[1];
    if (mode != "--cook" && mode != "--verify")
    {
        std::fputs("Select --cook to produce clips or --verify to check the existing pack.\n", stderr);
        return 2;
    }
    animation::Skeleton skeleton;
    const animation::SkeletonPackage rig{
        .Identity = {cat_data::AUTHORING_ID, cat_data::SOURCE_REVISION},
        .Joints = cat_data::JOINTS,
    };
    if (CheckStatus(animation::TryPrepareSkeleton(rig, {}, skeleton), "prepare skeleton") == false)
    {
        return 1;
    }
    animation::SkinBinding binding;
    const animation::SkinBindingPackage skin{
        .SkeletonCompatibility = skeleton.GetCompatibility(),
        .Palette = cat_data::BINDS,
    };
    if (CheckStatus(animation::TryPrepareSkinBinding(skeleton, skin, {}, binding), "prepare inverse binds") == false)
    {
        return 1;
    }
    for (const ClipSource& clip : cat_data::CLIPS)
    {
        if (CookOrVerify(clip, skeleton, binding, arguments[2], mode == "--cook") == false)
        {
            return 1;
        }
    }
    return 0;
}
