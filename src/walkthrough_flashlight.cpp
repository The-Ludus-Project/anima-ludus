#include "walkthrough_flashlight.hpp"

#include <ludus/foundation/math/scalar.hpp>

namespace anima
{
namespace
{
using namespace ludus::foundation;
namespace renderer = ludus::graphics::renderer;
using ludus::gameplay::traversal::WalkingController;

constexpr float32 PICKUP_RADIUS_METRES = 0.7F;
constexpr float32 PICKUP_CENTRE_HEIGHT_METRES = 0.3F;
constexpr std::string_view PICKUP_BODY_ENTITY = "3f3297e5-81bc-45cb-afc2-41a69956af12";
constexpr std::string_view PICKUP_LENS_ENTITY = "20c85d22-aab3-4859-b1ff-0f5b0acbd993";
constexpr float32 BEAM_RANGE_METRES = 16;
constexpr float32 BEAM_OUTER_DEGREES = 26;
constexpr float32 BEAM_INNER_DEGREES = 17;
constexpr float32 HOTSPOT_OUTER_DEGREES = 10;
constexpr float32 HOTSPOT_INNER_DEGREES = 5;
constexpr float32 BEAM_CANDELA = 95;
constexpr float32 HOTSPOT_CANDELA = 130;
constexpr usize FLASHLIGHT_LIGHT_COUNT = 2;
constexpr math::Vector3 FLASHLIGHT_OFFSET_VIEW{0.12F, -0.13F, -0.06F};

[[nodiscard]] uint64 FindUnusedLightId(BorrowedView<const renderer::DirectLight> lights) noexcept
{
    for (uint64 candidate = 1; candidate <= lights.GetSize(); ++candidate)
    {
        bool hasMatch = false;
        for (const renderer::DirectLight& light : lights)
        {
            if (light.SourceId == candidate)
            {
                hasMatch = true;
                break;
            }
        }
        if (hasMatch == false)
        {
            return candidate;
        }
    }
    return lights.GetSize() + 1;
}

[[nodiscard]] renderer::DirectLight
MakeSpot(uint64 source, math::Vector3 color, float32 candela, float32 innerDegrees, float32 outerDegrees) noexcept
{
    return {.SourceId = source,
            .Kind = renderer::LightKind::Spot,
            .Color = color,
            .Intensity = candela,
            .Range = BEAM_RANGE_METRES,
            .InnerCos = math::Cos(math::DegreesToRadians(innerDegrees)),
            .OuterCos = math::Cos(math::DegreesToRadians(outerDegrees))};
}
} // namespace

bool WalkthroughFlashlight::Bind(const ludus::first_person::PlayableSnapshot& snapshot,
                                 bool hasPickup,
                                 ludus::first_person::PlayerScene& inoutScene) noexcept
{
    if (hasPickup == true)
    {
        const parsing::JsonValue objects = snapshot.Manifest.Root().Get("objects");
        mBodyIndex = objects.Count();
        mLensIndex = objects.Count();
        for (usize i = 0; i < objects.Count(); ++i)
        {
            std::string_view entity;
            if (objects.At(i).Get("entity").String(entity) == false)
            {
                continue;
            }
            if (entity == PICKUP_BODY_ENTITY)
            {
                mBodyIndex = i;
            }
            if (entity == PICKUP_LENS_ENTITY)
            {
                mLensIndex = i;
            }
        }
        if (mBodyIndex >= inoutScene.Items.GetSize() || mLensIndex >= inoutScene.Items.GetSize())
        {
            return false;
        }
        mPickupCentreWorld = inoutScene.Items[mBodyIndex].MeshToWorld.Translation;
        mPickupCentreWorld.Y = mPickupCentreWorld.Y + PICKUP_CENTRE_HEIGHT_METRES;
        mHasPickup = true;
    }

    Array<renderer::DirectLight>& lights = inoutScene.Lights;
    mWorldLightCount = lights.GetSize();
    if (mWorldLightCount > renderer::MAX_DIRECT_LIGHTS - FLASHLIGHT_LIGHT_COUNT ||
        lights.TryEnsureCapacity(mWorldLightCount + FLASHLIGHT_LIGHT_COUNT) == false)
    {
        return false;
    }
    const uint64 beamId = FindUnusedLightId(lights.AsView());
    if (lights.TryAdd(MakeSpot(beamId, {1, 0.95F, 0.82F}, BEAM_CANDELA, BEAM_INNER_DEGREES, BEAM_OUTER_DEGREES)) ==
        false)
    {
        return false;
    }
    const uint64 hotspotId = FindUnusedLightId(lights.AsView());
    if (lights.TryAdd(
            MakeSpot(hotspotId, {1, 0.97F, 0.88F}, HOTSPOT_CANDELA, HOTSPOT_INNER_DEGREES, HOTSPOT_OUTER_DEGREES)) ==
        false)
    {
        return false;
    }
    inoutScene.Inputs.Lights = {lights.GetData(), mWorldLightCount};
    return true;
}

bool WalkthroughFlashlight::IsInReach(math::Vector3d eyeWorld) const noexcept
{
    if (mHasPickup == false)
    {
        return false;
    }
    const math::Aabb3 body = WalkingController::ComputeBodyBounds(eyeWorld);
    const math::Vector3 nearestWorld{math::Clamp(mPickupCentreWorld.X, body.Min.X, body.Max.X),
                                     math::Clamp(mPickupCentreWorld.Y, body.Min.Y, body.Max.Y),
                                     math::Clamp(mPickupCentreWorld.Z, body.Min.Z, body.Max.Z)};
    const math::Vector3 differenceWorld = nearestWorld - mPickupCentreWorld;
    return math::Dot(differenceWorld, differenceWorld) <= PICKUP_RADIUS_METRES * PICKUP_RADIUS_METRES;
}

void WalkthroughFlashlight::Update(FlashlightState state,
                                   math::Vector3 eyeWorld,
                                   math::Quaternion orientation,
                                   ludus::first_person::PlayerScene& inoutScene) const noexcept
{
    if (mHasPickup == true)
    {
        const bool hasBeenTaken = state != FlashlightState::OnGround;
        inoutScene.Items[mBodyIndex].IsIntentionallyExcluded = hasBeenTaken;
        inoutScene.Items[mLensIndex].IsIntentionallyExcluded = hasBeenTaken;
    }
    Array<renderer::DirectLight>& lights = inoutScene.Lights;
    usize count = mWorldLightCount;
    if (state == FlashlightState::CarriedOn)
    {
        const math::Vector3 originWorld = eyeWorld + math::Rotate(orientation, FLASHLIGHT_OFFSET_VIEW);
        const math::Vector3 directionWorld = math::Rotate(orientation, {0, 0, -1});
        count += FLASHLIGHT_LIGHT_COUNT;
        for (usize i = mWorldLightCount; i < count; ++i)
        {
            lights[i].Position = originWorld;
            lights[i].Direction = directionWorld;
        }
    }
    inoutScene.Inputs.Lights = {lights.GetData(), count};
}

bool WalkthroughFlashlight::Matches(FlashlightState state, const ludus::first_person::PlayerScene& scene) const noexcept
{
    const usize lightCount = mWorldLightCount + (state == FlashlightState::CarriedOn ? FLASHLIGHT_LIGHT_COUNT : 0);
    if (scene.Inputs.Lights.GetSize() != lightCount)
    {
        return false;
    }
    const bool hasBeenTaken = state != FlashlightState::OnGround;
    return mHasPickup == false || (scene.Items[mBodyIndex].IsIntentionallyExcluded == hasBeenTaken &&
                                   scene.Items[mLensIndex].IsIntentionallyExcluded == hasBeenTaken);
}
} // namespace anima
