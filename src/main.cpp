#include "walkthrough_audio.hpp"

#include <ludus/foundation/math/scalar.hpp>
#include <ludus/foundation/threading/thread.hpp>
#include <ludus/foundation/time/time.hpp>

#include <csignal>
#include <cstdio>

namespace
{
namespace audio = ludus::audio;
using namespace ludus::foundation;

constexpr uint32 VERIFY_BLOCK_FRAMES = 480;
constexpr uint32 VERIFY_TAIL_FRAMES = 24000;
constexpr float32 MIN_VERIFY_PEAK = 0.001F;
constexpr uint32 CONTROL_INTERVAL_MS = 10;
volatile std::sig_atomic_t gShouldStop = 0;

void RequestStop(int) noexcept
{
    gShouldStop = 1;
}

[[nodiscard]] bool RunAudio(std::string_view root, audio::Mode mode) noexcept
{
    anima::WalkthroughAudio session;
    if (session.Open(root, mode) == false)
    {
        return false;
    }
    const bool shouldVerify = mode == audio::Mode::Offline;
    float32 loopPeak = 0;
    uint64 previousCursor = 0;
    float32 samples[VERIFY_BLOCK_FRAMES * 2]{};
    while (gShouldStop == 0)
    {
        if (shouldVerify == true && session.GetSystem().RenderOffline(samples,
                                                                      audio::ChannelLayout::Stereo,
                                                                      audio::BufferLayout::Interleaved,
                                                                      VERIFY_BLOCK_FRAMES) != audio::Status::Ok)
        {
            return false;
        }
        if (session.Service() == false)
        {
            return false;
        }
        if (shouldVerify == false)
        {
            threading::SleepFor(time::Milliseconds(CONTROL_INTERVAL_MS));
            continue;
        }
        const uint64 cursor = session.GetAmbienceCursor();
        const uint64 loopEnd = session.GetAmbienceLoopEnd();
        if (cursor > loopEnd + VERIFY_BLOCK_FRAMES)
        {
            for (const float32 sample : samples)
            {
                loopPeak = math::Max(loopPeak, math::Abs(sample));
            }
        }
        if (cursor >= loopEnd + VERIFY_TAIL_FRAMES)
        {
            std::printf("Opening ambience offline peak %.5f after the full-track loop.\n",
                        static_cast<double>(loopPeak));
            return session.HasFadedAmbience() == true && loopPeak >= MIN_VERIFY_PEAK;
        }
        if (cursor == previousCursor)
        {
            threading::SleepFor(time::Milliseconds(1));
        }
        previousCursor = cursor;
    }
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
        return RunAudio("content", audio::Mode::Device) ? 0 : 1;
    }
    if (argumentCount == CONTENT_ARGUMENT_COUNT && std::string_view(arguments[1]) == "--ambience")
    {
        return RunAudio(arguments[2], audio::Mode::Device) ? 0 : 1;
    }
    if (argumentCount == CONTENT_ARGUMENT_COUNT && std::string_view(arguments[1]) == "--verify-ambience")
    {
        return RunAudio(arguments[2], audio::Mode::Offline) ? 0 : 1;
    }
    std::fputs("Usage: ANIMA [--ambience CONTENT_ROOT | --verify-ambience CONTENT_ROOT]\n", stderr);
    return 2;
}
