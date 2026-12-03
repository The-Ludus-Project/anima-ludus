#pragma once

#include "player_scene.h"

namespace anima
{
enum class FlashlightState : ludus::foundation::uint8
{
    OnGround,
    CarriedOff,
    CarriedOn,
};

class WalkthroughFlashlight final
{
public:
    [[nodiscard]] bool Bind(const ludus::first_person::PlayableSnapshot& snapshot,
                            bool hasPickup,
                            ludus::first_person::PlayerScene& inoutScene) noexcept;
    [[nodiscard]] bool IsInReach(ludus::foundation::math::Vector3d eyeWorld) const noexcept;
    void Update(FlashlightState state,
                ludus::foundation::math::Vector3 eyeWorld,
                ludus::foundation::math::Quaternion orientation,
                ludus::first_person::PlayerScene& inoutScene) const noexcept;
    [[nodiscard]] bool Matches(FlashlightState state, const ludus::first_person::PlayerScene& scene) const noexcept;

private:
    ludus::foundation::usize mBodyIndex = 0;
    ludus::foundation::usize mLensIndex = 0;
    ludus::foundation::usize mWorldLightCount = 0;
    ludus::foundation::math::Vector3 mPickupCentreWorld;
    bool mHasPickup = false;
};
} // namespace anima
