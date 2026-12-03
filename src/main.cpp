#include <ludus/audio/audio_system.h>
#include <ludus/audio/content/loader.h>
#include <ludus/foundation/math/scalar.hpp>
#include <ludus/foundation/threading/thread.hpp>
#include <ludus/foundation/time/time.hpp>

#include <csignal>
#include <cstdio>
#include <string_view>

namespace
{
namespace audio = ludus::audio;
namespace content = audio::content;
namespace foundation = ludus::foundation;

constexpr foundation::uint32 AMBIENCE_BUS = 1;
constexpr foundation::float32 START_GAIN = 0.001F;
constexpr foundation::float64 FADE_SECONDS = 1.5;
constexpr foundation::uint32 CONTROL_INTERVAL_MS = 10;
constexpr foundation::uint32 OFFLINE_REFILL_WAIT_MS = 1;
constexpr foundation::uint32 CONTENT_POLL_LIMIT = 1000;
constexpr foundation::uint32 VERIFY_BLOCK_FRAMES = 480;
constexpr foundation::uint32 VERIFY_TAIL_FRAMES = 24000;
constexpr foundation::float32 MIN_VERIFY_PEAK = 0.001F;
volatile std::sig_atomic_t gShouldStop = 0;

void RequestStop(int) noexcept
{
    gShouldStop = 1;
}

void WaitForControl() noexcept
{
    foundation::threading::SleepFor(foundation::time::Milliseconds(CONTROL_INTERVAL_MS));
}

[[nodiscard]] bool AcquireAmbience(content::Loader& loader, std::string_view root, content::Lease& outLease) noexcept
{
    constexpr std::string_view busNames[] = {"master", "ambience"};
    constexpr std::string_view groupNames[] = {"default"};
    const content::Routing routing{busNames, groupNames};
    if (loader.Begin(root, "music/opening-ambience") != content::ContentStatus::Pending)
    {
        std::fputs("Cannot start ambience acquisition. Check the ANIMA content directory.\n", stderr);
        return false;
    }
    for (foundation::uint32 i = 0; i < CONTENT_POLL_LIMIT && gShouldStop == 0; ++i)
    {
        content::Diagnostic diagnostic;
        const content::ContentStatus status = loader.Poll(routing, outLease, diagnostic);
        if (status == content::ContentStatus::Pending)
        {
            WaitForControl();
            continue;
        }
        if (status != content::ContentStatus::Ok)
        {
            std::fprintf(stderr,
                         "Cannot load opening ambience (status %u, field '%s'). Check the catalog and FLAC.\n",
                         static_cast<unsigned>(status),
                         diagnostic.Field);
        }
        return status == content::ContentStatus::Ok;
    }
    loader.RequestCancel();
    if (gShouldStop == 0)
    {
        std::fputs("Opening ambience acquisition timed out. Check the local content directory.\n", stderr);
    }
    return false;
}

[[nodiscard]] bool UpdateFade(audio::AudioSystem& system,
                              foundation::float32 gain,
                              foundation::uint64 elapsedFrames,
                              foundation::uint64 fadeFrames) noexcept
{
    const foundation::float64 remaining =
        1 - static_cast<foundation::float64>(foundation::math::Min(elapsedFrames, fadeFrames)) /
                static_cast<foundation::float64>(fadeFrames);
    const foundation::float32 initialRatio = foundation::math::Min(START_GAIN / gain, 1.0F);
    const audio::Command command{
        .Kind = audio::CommandKind::SetBusBaseGain,
        .BusIndex = AMBIENCE_BUS,
        .BusGain = static_cast<foundation::float32>(foundation::math::Pow(initialRatio, remaining)),
    };
    const audio::Status status = system.TrySubmitBatch({&command, 1}).Result;
    if (status != audio::Status::Ok)
    {
        std::fprintf(stderr, "Cannot update the opening ambience fade: %s\n", audio::ToString(status));
    }
    return status == audio::Status::Ok;
}

[[nodiscard]] bool PlayAmbience(std::string_view root, audio::Mode mode) noexcept
{
    constexpr audio::BusConfig buses[] = {{.Id = 0}, {.Id = AMBIENCE_BUS, .ParentIndex = 0, .BaseGain = 0}};
    audio::AudioSystem system;
    const audio::Status initialized = system.Initialize({.SystemMode = mode, .Buses = buses});
    if (initialized != audio::Status::Ok)
    {
        std::fprintf(stderr,
                     "Cannot initialize Ludus audio: %s. Check the system output device.\n",
                     audio::ToString(initialized));
        return false;
    }

    content::Loader loader(system);
    content::Lease lease;
    if (AcquireAmbience(loader, root, lease) == false)
    {
        return gShouldStop != 0;
    }
    content::Music definition;
    if (loader.GetMusic(lease, definition) != content::ContentStatus::Ok || definition.Region.Enabled == false ||
        definition.Gain <= 0)
    {
        std::fputs("Opening ambience needs a positive gain and an enabled loop. Check opening-ambience.json.\n",
                   stderr);
        return false;
    }
    audio::VoiceHandle voice;
    const audio::Status played = loader.PlayMusic(lease, voice);
    (void)loader.Release(lease);
    if (played != audio::Status::Ok)
    {
        std::fprintf(stderr, "Cannot start the opening ambience stream: %s\n", audio::ToString(played));
        return false;
    }

    const foundation::uint64 fadeFrames = static_cast<foundation::uint64>(FADE_SECONDS * system.GetSampleRate());
    foundation::float32 samples[VERIFY_BLOCK_FRAMES * 2]{};
    bool hasAnnounced = false;
    bool hasFaded = false;
    foundation::float32 loopPeak = 0;
    foundation::uint64 previousCursor = 0;
    while (gShouldStop == 0)
    {
        if (mode == audio::Mode::Offline && system.RenderOffline(samples,
                                                                 audio::ChannelLayout::Stereo,
                                                                 audio::BufferLayout::Interleaved,
                                                                 VERIFY_BLOCK_FRAMES) != audio::Status::Ok)
        {
            return false;
        }
        loader.Service();
        audio::VoiceInfo info;
        if (system.GetVoiceInfo(voice, info) != audio::Status::Ok || info.State == audio::VoiceState::Terminal)
        {
            std::fputs("The opening ambience stream ended unexpectedly. Check the FLAC and loop bounds.\n", stderr);
            return false;
        }
        if (info.State == audio::VoiceState::Mixed && info.CursorFrame != 0)
        {
            if (hasAnnounced == false)
            {
                std::puts("Opening ambience playing through Ludus Audio.");
                std::fflush(stdout);
                hasAnnounced = true;
            }
            if (hasFaded == false)
            {
                if (UpdateFade(system, definition.Gain, info.CursorFrame, fadeFrames) == false)
                {
                    return false;
                }
                hasFaded = info.CursorFrame >= fadeFrames;
            }
        }
        if (mode == audio::Mode::Offline)
        {
            if (info.CursorFrame > definition.Region.End + VERIFY_BLOCK_FRAMES)
            {
                for (const foundation::float32 sample : samples)
                {
                    loopPeak = foundation::math::Max(loopPeak, foundation::math::Abs(sample));
                }
            }
            if (info.CursorFrame >= definition.Region.End + VERIFY_TAIL_FRAMES)
            {
                std::printf("Opening ambience offline peak %.5f after the full-track loop.\n",
                            static_cast<double>(loopPeak));
                return hasFaded == true && loopPeak >= MIN_VERIFY_PEAK;
            }
            if (info.CursorFrame == previousCursor)
            {
                foundation::threading::SleepFor(foundation::time::Milliseconds(OFFLINE_REFILL_WAIT_MS));
            }
            previousCursor = info.CursorFrame;
            continue;
        }
        if (mode == audio::Mode::Device && system.GetDeviceStatus() != audio::Status::Ok)
        {
            std::fputs("Ludus lost the audio output device. Check the selected device and relaunch.\n", stderr);
            return false;
        }
        WaitForControl();
    }
    (void)system.Stop(voice);
    return true;
}
} // namespace

int main(int argumentCount, char** arguments)
{
    std::signal(SIGTERM, RequestStop);
    std::signal(SIGINT, RequestStop);
    constexpr int CONTENT_ARGUMENT_COUNT = 3;
    if (argumentCount == 1)
    {
        return PlayAmbience("content", audio::Mode::Device) ? 0 : 1;
    }
    if (argumentCount == CONTENT_ARGUMENT_COUNT && std::string_view(arguments[1]) == "--ambience")
    {
        return PlayAmbience(arguments[2], audio::Mode::Device) ? 0 : 1;
    }
    if (argumentCount == CONTENT_ARGUMENT_COUNT && std::string_view(arguments[1]) == "--verify-ambience")
    {
        return PlayAmbience(arguments[2], audio::Mode::Offline) ? 0 : 1;
    }
    std::fputs("Usage: ANIMA [--ambience CONTENT_ROOT | --verify-ambience CONTENT_ROOT]\n", stderr);
    return 2;
}
