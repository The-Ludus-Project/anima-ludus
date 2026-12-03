#pragma once

#include <ludus/audio/audio_system.h>
#include <ludus/audio/content/loader.h>

namespace anima
{
/// One control owner for a walkthrough session and its AudioContent leases.
class WalkthroughAudio final
{
public:
    [[nodiscard]] bool Open(std::string_view contentRoot, ludus::audio::Mode mode) noexcept;
    [[nodiscard]] bool Service() noexcept;
    [[nodiscard]] bool PlayDoor(ludus::audio::AudioVec3 emitter, const ludus::audio::ListenerPose& listener) noexcept;

    [[nodiscard]] bool HasAudibleAmbience() const noexcept
    {
        return mHasAudibleAmbience;
    }
    [[nodiscard]] ludus::foundation::uint32 GetPlayedDoorCues() const noexcept
    {
        return mDoorCues;
    }
    [[nodiscard]] bool HasFadedAmbience() const noexcept
    {
        return mHasFadedAmbience;
    }
    [[nodiscard]] ludus::foundation::uint64 GetAmbienceCursor() const noexcept
    {
        return mAmbienceCursor;
    }
    [[nodiscard]] ludus::foundation::uint64 GetAmbienceLoopEnd() const noexcept
    {
        return mAmbienceLoopEnd;
    }
    [[nodiscard]] ludus::audio::AudioSystem& GetSystem() noexcept
    {
        return mSystem;
    }

private:
    ludus::audio::AudioSystem mSystem;
    ludus::audio::content::Loader mLoader{mSystem};
    ludus::audio::content::Lease mDoorLease;
    ludus::audio::app::EventDescriptor mDoor;
    ludus::audio::VoiceHandle mAmbienceVoice;
    ludus::audio::VoiceHandle mDoorVoice;
    ludus::foundation::uint64 mAmbienceCursor = 0;
    ludus::foundation::uint64 mAmbienceLoopEnd = 0;
    ludus::foundation::uint64 mFadeFrames = 0;
    ludus::foundation::float32 mAmbienceGain = 0;
    ludus::foundation::uint32 mDoorCues = 0;
    bool mHasAudibleAmbience = false;
    bool mHasFadedAmbience = false;
    bool mHasPendingDoorCue = false;
};
} // namespace anima
