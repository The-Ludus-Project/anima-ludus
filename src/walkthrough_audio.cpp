#include "walkthrough_audio.hpp"

#include <ludus/foundation/math/scalar.hpp>
#include <ludus/foundation/threading/thread.hpp>
#include <ludus/foundation/time/time.hpp>

#include <cstdio>

namespace anima
{
namespace
{
namespace audio = ludus::audio;
namespace content = audio::content;
using namespace ludus::foundation;

constexpr uint32 AMBIENCE_BUS = 1;
constexpr uint32 EFFECTS_BUS = 2;
constexpr float32 START_GAIN = 0.001F;
constexpr float64 AMBIENCE_FADE_SECONDS = 1.5;
constexpr uint32 POLL_INTERVAL_MS = 10;
constexpr uint32 CONTENT_POLL_LIMIT = 1000;

[[nodiscard]] bool
Acquire(content::Loader& loader, std::string_view root, const char* id, content::Lease& outLease) noexcept
{
    constexpr std::string_view BUS_NAMES[] = {"master", "ambience", "effects"};
    constexpr std::string_view GROUP_NAMES[] = {"default"};
    const content::Routing routing{BUS_NAMES, GROUP_NAMES};
    if (loader.Begin(root, id) != content::ContentStatus::Pending)
    {
        std::fprintf(stderr, "Cannot acquire %s. Check the ANIMA content directory.\n", id);
        return false;
    }
    for (uint32 i = 0; i < CONTENT_POLL_LIMIT; ++i)
    {
        content::Diagnostic diagnostic;
        const content::ContentStatus status = loader.Poll(routing, outLease, diagnostic);
        if (status == content::ContentStatus::Pending)
        {
            threading::SleepFor(time::Milliseconds(POLL_INTERVAL_MS));
            continue;
        }
        if (status != content::ContentStatus::Ok)
        {
            std::fprintf(stderr,
                         "Cannot load %s (status %u, field '%s'). Check the catalog and audio file.\n",
                         id,
                         static_cast<unsigned>(status),
                         diagnostic.Field);
        }
        return status == content::ContentStatus::Ok;
    }
    loader.RequestCancel();
    std::fprintf(stderr, "Acquisition timed out for %s. Check the local content directory.\n", id);
    return false;
}

[[nodiscard]] bool FadeAmbience(audio::AudioSystem& system, float32 gain, uint64 elapsed, uint64 duration) noexcept
{
    const float64 remaining = 1 - static_cast<float64>(math::Min(elapsed, duration)) / static_cast<float64>(duration);
    const float64 initialRatio = math::Min(START_GAIN / gain, 1.0F);
    const audio::Command command{
        .Kind = audio::CommandKind::SetBusBaseGain,
        .BusIndex = AMBIENCE_BUS,
        .BusGain = static_cast<float32>(math::Pow(initialRatio, remaining)),
    };
    return system.TrySubmitBatch({&command, 1}).Result == audio::Status::Ok;
}
} // namespace

bool WalkthroughAudio::Open(std::string_view contentRoot, audio::Mode mode) noexcept
{
    constexpr audio::BusConfig BUSES[] = {{.Id = 0},
                                          {.Id = AMBIENCE_BUS, .ParentIndex = 0, .BaseGain = 0},
                                          {.Id = EFFECTS_BUS, .ParentIndex = 0}};
    const audio::Status opened = mSystem.Initialize({.SystemMode = mode, .Buses = BUSES});
    if (opened != audio::Status::Ok)
    {
        std::fprintf(stderr,
                     "Cannot initialize Ludus audio: %s. Check the system output device.\n",
                     audio::ToString(opened));
        return false;
    }

    content::Lease ambience;
    content::Music music;
    if (Acquire(mLoader, contentRoot, "music/opening-ambience", ambience) == false ||
        mLoader.GetMusic(ambience, music) != content::ContentStatus::Ok || music.Region.Enabled == false ||
        music.Gain <= 0)
    {
        std::fputs("Check the opening ambience cue and its loop settings.\n", stderr);
        return false;
    }
    const audio::Status played = mLoader.PlayMusic(ambience, mAmbienceVoice);
    static_cast<void>(mLoader.Release(ambience));
    if (played != audio::Status::Ok)
    {
        std::fprintf(stderr, "Cannot start the opening ambience stream: %s\n", audio::ToString(played));
        return false;
    }
    mAmbienceGain = music.Gain;
    mAmbienceLoopEnd = music.Region.End;
    mFadeFrames = static_cast<uint64>(AMBIENCE_FADE_SECONDS * mSystem.GetSampleRate());

    content::Sound door;
    if (Acquire(mLoader, contentRoot, "sound/door-open", mDoorLease) == false ||
        mLoader.GetSound(mDoorLease, door, mDoor) != content::ContentStatus::Ok)
    {
        std::fputs("The door creak is unavailable. Check the sound/door-open cue.\n", stderr);
    }
    return true;
}

bool WalkthroughAudio::Service() noexcept
{
    mLoader.Service();
    if (mSystem.GetMode() == audio::Mode::Device && mSystem.GetDeviceStatus() != audio::Status::Ok)
    {
        std::fputs("Ludus lost the audio output device. Check the selected device and relaunch.\n", stderr);
        return false;
    }
    audio::VoiceInfo ambience;
    if (mSystem.GetVoiceInfo(mAmbienceVoice, ambience) != audio::Status::Ok ||
        ambience.State == audio::VoiceState::Terminal)
    {
        std::fputs("Opening ambience stopped. Check the FLAC and authored loop.\n", stderr);
        return false;
    }
    mAmbienceCursor = ambience.CursorFrame;
    if (ambience.State == audio::VoiceState::Mixed && mAmbienceCursor > 0)
    {
        if (mHasFadedAmbience == false)
        {
            if (FadeAmbience(mSystem, mAmbienceGain, mAmbienceCursor, mFadeFrames) == false)
            {
                std::fputs("Could not update the opening ambience gain.\n", stderr);
                return false;
            }
            mHasFadedAmbience = mAmbienceCursor >= mFadeFrames;
        }
        if (mHasAudibleAmbience == false)
        {
            std::puts("Opening ambience playing through Ludus Audio.");
            std::fflush(stdout);
            mHasAudibleAmbience = true;
        }
    }

    if (mHasPendingDoorCue == true)
    {
        audio::VoiceInfo door;
        const audio::Status status = mSystem.GetVoiceInfo(mDoorVoice, door);
        if (status == audio::Status::Ok && door.CursorFrame > 0)
        {
            ++mDoorCues;
            mHasPendingDoorCue = false;
            std::puts("Door creak playing through Ludus Audio.");
            std::fflush(stdout);
        }
        else if (status != audio::Status::Ok || door.State == audio::VoiceState::Terminal)
        {
            mHasPendingDoorCue = false;
        }
    }
    return true;
}

bool WalkthroughAudio::PlayDoor(audio::AudioVec3 emitter, const audio::ListenerPose& listener) noexcept
{
    if (mDoor.VariationCount != 1 || mDoor.Looping == true || mDoor.Positional == false)
    {
        return false;
    }
    const audio::Command commands[] = {
        {.Kind = audio::CommandKind::SetListener, .Listener = listener},
        {.Kind = audio::CommandKind::Play,
         .Play =
             {
                 .Clip = mDoor.Variations[0],
                 .BusIndex = mDoor.BusIndex,
                 .GroupIndex = mDoor.GroupIndex,
                 .Priority = mDoor.Priority,
                 .Gain = mDoor.DefaultGain,
                 .Rate = mDoor.Rate,
                 .Positional = true,
                 .EmitterPosition = emitter,
                 .MinDistance = mDoor.MinDistance,
                 .MaxDistance = mDoor.MaxDistance,
             }},
    };
    const audio::BatchResult result = mSystem.TrySubmitBatch(commands);
    if (result.Result != audio::Status::Ok)
    {
        std::fprintf(stderr, "Cannot start the door creak: %s\n", audio::ToString(result.Result));
        return false;
    }
    mDoorVoice = result.Voices[0];
    mHasPendingDoorCue = true;
    return true;
}
} // namespace anima
