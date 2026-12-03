#include "door_prompt.hpp"
#include "player_device.h"
#include "player_renderer.h"
#include "player_view.h"

#include <ludus/content/content.h>
#include <ludus/foundation/math/projection.hpp>
#include <ludus/foundation/math/scalar.hpp>
#include <ludus/foundation/threading/thread.hpp>
#include <ludus/foundation/time/time.hpp>
#include <ludus/gameplay/camera/control.hpp>
#include <ludus/input/keyboard.h>
#include <ludus/platform/base/window.h>

#include <csignal>
#include <cstdio>
#include <new>
#include <string_view>

namespace
{
using namespace ludus::foundation;
namespace ludus_content = ludus::content;
namespace input = ludus::input;
namespace platform = ludus::platform;
namespace camera = ludus::gameplay::camera;
namespace first_person = ludus::first_person;
namespace renderer = ludus::graphics::renderer;
namespace rhi = ludus::graphics::rhi;
using ludus::gameplay::traversal::WalkingController;

enum class Check : uint8
{
    None,
    Route,
    RejectedDestination,
};

struct Room final
{
    const char* Name;
    const char* Prompt;
    std::string_view SnapshotPath;
    std::string_view DoorEntity;
    float64 DoorSide;
};

constexpr Room OPENING{"ANIMA — Opening Room", "ANIMA — [E] Enter Level 2", "out/opening.luplay", "north-exit", 1};
constexpr Room CORRIDOR{"ANIMA — Level 2",
                        "ANIMA — [E] Return to Opening Room",
                        "out/level-02.luplay",
                        "south-return",
                        -1};
constexpr std::string_view START_SPAWN = "opening-spawn";
constexpr std::string_view CORRIDOR_SPAWN = "from-level-01";
constexpr std::string_view RETURN_SPAWN = "from-level-02";
constexpr camera::CameraLookSettings LOOK_SETTINGS{};
constexpr float64 DOOR_HALF_WIDTH_METRES = 0.8;
constexpr float64 DOOR_REACH_METRES = 1.6;
constexpr float64 DOOR_HALF_HEIGHT_METRES = 1.1;
constexpr uint32 WINDOW_WIDTH = 640;
constexpr uint32 WINDOW_HEIGHT = 480;
constexpr uint64 VERIFY_FRAME_LIMIT = 500;
constexpr float64 VERIFY_STEP_SECONDS = 1.0 / 60;
volatile std::sig_atomic_t gShouldStop = 0;

struct Level final
{
    first_person::PlayableSnapshot Snapshot;
    first_person::PlayerScene Scene;
    WalkingController Walk;
    camera::CameraControlView Aim;
    math::Vector3d EyeWorld;
    math::Vector3 DoorWorld;
    float32 Speed = 0;
};

void RequestStop(int) noexcept
{
    gShouldStop = 1;
}

[[nodiscard]] bool
PrepareLevel(std::string_view root, const Room& room, std::string_view spawnId, Level& outLevel) noexcept
{
    ludus_content::Bytes bytes;
    if (ludus_content::ReadFile(root, room.SnapshotPath, first_person::MAX_PLAYABLE_SNAPSHOT_BYTES, bytes) !=
            ludus_content::Status::Ok ||
        first_person::DecodePlayableSnapshot({bytes.Data().data(), bytes.Data().size()}, outLevel.Snapshot) == false ||
        outLevel.Scene.Build(outLevel.Snapshot) == false)
    {
        std::fprintf(stderr, "%s: rebuild the World snapshot and try again.\n", room.Name);
        return false;
    }

    const parsing::JsonValue objects = outLevel.Snapshot.Manifest.Root().Get("objects");
    bool hasDoor = false;
    for (usize i = 0; i < objects.Count(); ++i)
    {
        const parsing::JsonValue object = objects.At(i);
        std::string_view id;
        bool isCollider = false;
        if (object.Get("entity").String(id) == true && id == room.DoorEntity &&
            object.Get("staticCollider").Boolean(isCollider) == true && isCollider == true)
        {
            outLevel.DoorWorld = outLevel.Scene.Items[i].MeshToWorld.Translation;
            hasDoor = true;
            break;
        }
    }
    if (hasDoor == false)
    {
        std::fprintf(stderr,
                     "%s: restore the route door and its Static Collider, then prepare the World.\n",
                     room.Name);
        return false;
    }

    for (const first_person::PlayerSpawn& spawn : outLevel.Snapshot.Spawns)
    {
        if (spawn.Entity != spawnId)
        {
            continue;
        }
        if (first_person::StartWalking(outLevel.Snapshot, spawn, outLevel.Walk) !=
            WalkingController::StartStatus::Ready)
        {
            std::fprintf(stderr, "%s: put the arrival spawn on a clear floor and prepare the World.\n", room.Name);
            return false;
        }
        const math::Vector3 forwardWorld = math::Rotate(spawn.Pose.Orientation, {0, 0, -1});
        const float32 horizontal = math::Sqrt(forwardWorld.X * forwardWorld.X + forwardWorld.Z * forwardWorld.Z);
        outLevel.Aim.Yaw = math::Atan2(-forwardWorld.X, -forwardWorld.Z);
        outLevel.Aim.Pitch = math::Clamp(math::Atan2(forwardWorld.Y, horizontal),
                                         LOOK_SETTINGS.Pitch.Minimum,
                                         LOOK_SETTINGS.Pitch.Maximum);
        outLevel.EyeWorld = spawn.Pose.Position;
        outLevel.Speed = spawn.Speed;
        return true;
    }
    std::fprintf(stderr,
                 "%s: restore the arrival spawn %.*s and prepare the World.\n",
                 room.Name,
                 static_cast<int>(spawnId.size()),
                 spawnId.data());
    return false;
}

[[nodiscard]] bool CanUseDoor(const Level& level, const Room& room) noexcept
{
    const float64 depth = (level.EyeWorld.Z - level.DoorWorld.Z) * room.DoorSide;
    return depth >= 0 && depth <= DOOR_REACH_METRES &&
           math::Abs(level.EyeWorld.X - level.DoorWorld.X) <= DOOR_HALF_WIDTH_METRES &&
           math::Abs(level.EyeWorld.Y - level.DoorWorld.Y) <= DOOR_HALF_HEIGHT_METRES;
}

void RecordInput(void* context, const input::KeyboardRecord& record) noexcept
{
    static_cast<void>(static_cast<input::InputSystem*>(context)->Ingest(record));
}

void ResetInput(void* context, input::ResetReason reason, const input::FocusBaseline& baseline) noexcept
{
    static_cast<input::InputSystem*>(context)->RequestReset(reason, baseline);
}

struct KeyboardAttachment final
{
    platform::Window& Window;
    ~KeyboardAttachment() noexcept
    {
        Window.DetachKeyboardSink();
    }
};

void ClearHeldActions(input::InputSystem& inoutInput, const input::KeyboardSnapshot& keys) noexcept
{
    input::FocusBaseline baseline{.Focused = keys.Focused};
    for (usize i = 0; i < input::KEY_COUNT; ++i)
    {
        baseline.Keys[i] = keys.Down[i];
    }
    inoutInput.RequestReset(input::ResetReason::ExplicitLive, baseline);
}

[[nodiscard]] float32 KeyAxis(const input::KeyboardSnapshot& keys, input::Key positive, input::Key negative) noexcept
{
    const usize positiveIndex = static_cast<usize>(positive);
    const usize negativeIndex = static_cast<usize>(negative);
    const bool hasPositive = keys.Down[positiveIndex] == true && keys.Suppressed[positiveIndex] == false;
    const bool hasNegative = keys.Down[negativeIndex] == true && keys.Suppressed[negativeIndex] == false;
    return static_cast<float32>(hasPositive) - static_cast<float32>(hasNegative);
}

[[nodiscard]] bool AdvancePlayer(Level& inoutLevel,
                                 const input::KeyboardSnapshot& keys,
                                 input::RelativePointerMotion motion,
                                 float64 elapsed) noexcept
{
    if (camera::TryAdvanceControlView(inoutLevel.Aim,
                                      {{motion.Horizontal, motion.Vertical}, {}},
                                      LOOK_SETTINGS,
                                      elapsed,
                                      inoutLevel.Aim) != camera::CameraStatus::Success)
    {
        return false;
    }
    math::Vector3 forwardWorld;
    if (camera::TryComputeMovementForward(inoutLevel.Aim, forwardWorld) != camera::CameraStatus::Success)
    {
        return false;
    }
    const math::Vector3 rightWorld = math::Cross(forwardWorld, {0, 1, 0});
    math::Vector3 movement = forwardWorld * KeyAxis(keys, input::Key::KeyW, input::Key::KeyS) +
                             rightWorld * KeyAxis(keys, input::Key::KeyD, input::Key::KeyA);
    movement = movement * (inoutLevel.Speed / math::Max(1.0F, math::Length(movement)));
    inoutLevel.EyeWorld = inoutLevel.Walk.Advance({movement.X, movement.Y, movement.Z},
                                                  elapsed,
                                                  keys.Pressed[static_cast<usize>(input::Key::Space)]);
    return true;
}

[[nodiscard]] bool
UpdateView(first_person::PlayerRenderer& inoutRenderer, const Level& level, uint32 width, uint32 height) noexcept
{
    math::Quaternion orientation;
    if (camera::TryComputeControlOrientation(level.Aim, orientation) != camera::CameraStatus::Success)
    {
        return false;
    }
    renderer::ViewDescription view;
    view.CameraPosition = {static_cast<float32>(level.EyeWorld.X),
                           static_cast<float32>(level.EyeWorld.Y),
                           static_cast<float32>(level.EyeWorld.Z)};
    view.CameraForward = math::Rotate(orientation, {0, 0, -1});
    view.Depth = renderer::DepthConvention::ReverseZ;
    view.Atmosphere = level.Snapshot.Atmosphere;

    math::Matrix4 worldToView;
    math::Matrix4 viewToClip;
    constexpr float32 NEAR_METRES = 0.05F;
    constexpr float32 FAR_METRES = 80.0F;
    if (first_person::TryBuildPlayerWorldToView(view.CameraPosition, orientation, worldToView) !=
            math::MathStatus::Success ||
        math::TryPerspectiveReverseZ(level.Snapshot.Scene.VerticalFov,
                                     static_cast<float32>(width) / height,
                                     NEAR_METRES,
                                     FAR_METRES,
                                     viewToClip) != math::MathStatus::Success)
    {
        return false;
    }
    view.WorldToClip = viewToClip * worldToView;
    return inoutRenderer.Update(level.Scene, view) == rhi::RasterStatus::Ready;
}

struct VerificationInput final
{
    enum class Phase : uint8
    {
        OutsideDoor,
        WalkNorth,
        WalkEast,
        AtDoor,
        EnteredCorridor,
        WalkSouth,
        AtReturnDoor
    };
    Phase Current = Phase::OutsideDoor;
};

void IngestVerification(input::InputSystem& inoutInput, input::Key key, input::KeyTransition transition) noexcept
{
    static_cast<void>(
        inoutInput.Ingest({.Source = input::RecordSource::Replay, .Transition = transition, .PhysicalKey = key}));
}

void AdvanceVerification(VerificationInput& inoutScript,
                         input::InputSystem& inoutInput,
                         const Level& level,
                         uint64 frame) noexcept
{
    using enum input::KeyTransition;
    using enum VerificationInput::Phase;
    if (inoutScript.Current == OutsideDoor && frame == 1)
    {
        IngestVerification(inoutInput, input::Key::KeyE, Down);
    }
    if (inoutScript.Current == OutsideDoor && frame == 2)
    {
        IngestVerification(inoutInput, input::Key::KeyE, Up);
        IngestVerification(inoutInput, input::Key::KeyW, Down);
        inoutScript.Current = WalkNorth;
    }
    // Walk north to the far side of the furniture before cutting east to the door.
    constexpr float64 TURN_WORLD_Z = -3.9;
    if (inoutScript.Current == WalkNorth && level.EyeWorld.Z <= TURN_WORLD_Z)
    {
        IngestVerification(inoutInput, input::Key::KeyW, Up);
        IngestVerification(inoutInput, input::Key::KeyD, Down);
        inoutScript.Current = WalkEast;
    }
    if (inoutScript.Current == WalkEast && level.EyeWorld.X >= level.DoorWorld.X)
    {
        IngestVerification(inoutInput, input::Key::KeyD, Up);
        IngestVerification(inoutInput, input::Key::KeyE, Down);
        inoutScript.Current = AtDoor;
    }
    if (inoutScript.Current == EnteredCorridor)
    {
        IngestVerification(inoutInput, input::Key::KeyE, Up);
        IngestVerification(inoutInput, input::Key::KeyS, Down);
        inoutScript.Current = WalkSouth;
    }
    constexpr float64 RETURN_WORLD_Z = -1.2;
    if (inoutScript.Current == WalkSouth && level.EyeWorld.Z >= RETURN_WORLD_Z)
    {
        IngestVerification(inoutInput, input::Key::KeyS, Up);
        IngestVerification(inoutInput, input::Key::KeyE, Down);
        inoutScript.Current = AtReturnDoor;
    }
}

[[nodiscard]] bool Play(std::string_view root,
                        Check check,
                        platform::Window& window,
                        rhi::DeviceHandle device,
                        rhi::SurfaceHandle surface,
                        core::UniquePtr<Level>& inoutInitial) noexcept
{
    // Level storage stays at a fixed address so the raster views retain their owner.
    core::UniquePtr<Level> active = Move(inoutInitial);
    const Room* room = &OPENING;
    core::UniquePtr<Level> next;
    first_person::PlayerRenderer raster;
    input::InputSystem keyboard;
    if (raster.Open(device) == false || keyboard.IsValid() == false)
    {
        return false;
    }
    if (check == Check::None)
    {
        window.AttachKeyboardSink({RecordInput, ResetInput, &keyboard});
    }
    else
    {
        keyboard.RequestReset(input::ResetReason::FocusEntered, {.Focused = true});
    }
    const KeyboardAttachment attachment{window};

    uint32 width = 0;
    uint32 height = 0;
    uint64 frame = 0;
    uint64 inputStep = 0;
    uint64 previous = time::NowTicks();
    bool hasPresented = false;
    bool wasNearDoor = false;
    bool hasDoorError = false;
    VerificationInput script;
    while (gShouldStop == 0 && window.HandleEvent({}) == true)
    {
        const platform::NativeWindowInfo native = window.GetNativeWindowInfo();
        if (native.Width == 0 || native.Height == 0)
        {
            threading::SleepFor(time::Milliseconds(1));
            previous = time::NowTicks();
            continue;
        }
        const uint64 now = time::NowTicks();
        const float64 elapsed = check == Check::None
                                    ? static_cast<float64>(now - previous) / time::NANOSECONDS_PER_SECOND
                                    : VERIFY_STEP_SECONDS;
        previous = now;
        const bool isResized = width != native.Width || height != native.Height;
        if (isResized == true)
        {
            width = native.Width;
            height = native.Height;
            if (rhi::SetFrameTarget(device, surface, {.Width = width, .Height = height}) != rhi::DeviceStatus::Ready ||
                raster.Resize(width, height) == false)
            {
                return false;
            }
        }

        const math::Vector3d oldEyeWorld = active->EyeWorld;
        const input::RelativePointerMotion motion = window.TakeRelativePointerMotion();
        if (check != Check::None && hasPresented == true && next.Get() == nullptr)
        {
            AdvanceVerification(script, keyboard, *active, frame);
        }
        if (keyboard.ConsumeStep(++inputStep) != input::StepStatus::Ok)
        {
            return false;
        }
        const input::KeyboardSnapshot& keys = keyboard.GetKeyboardSnapshot();
        if (keys.Pressed[static_cast<usize>(input::Key::Enter)] == true)
        {
            static_cast<void>(window.TryCaptureRelativePointer());
        }
        if (keys.Pressed[static_cast<usize>(input::Key::Escape)] == true)
        {
            window.ReleaseRelativePointer();
        }
        if (next.Get() == nullptr && AdvancePlayer(*active, keys, motion, elapsed) == false)
        {
            return false;
        }

        const Room* destination = room == &OPENING ? &CORRIDOR : &OPENING;
        const bool isNearDoor = CanUseDoor(*active, *room);
        if (next.Get() == nullptr && isNearDoor != wasNearDoor)
        {
            anima::SetWalkthroughTitle(native, isNearDoor == true ? room->Prompt : room->Name);
        }
        wasNearDoor = isNearDoor;
        if (next.Get() == nullptr && isNearDoor == true && keys.Pressed[static_cast<usize>(input::Key::KeyE)] == true)
        {
            anima::SetWalkthroughTitle(native, "ANIMA — Opening door…");
            next.Reset(new (std::nothrow) Level);
            const std::string_view spawnId = destination == &CORRIDOR ? CORRIDOR_SPAWN : RETURN_SPAWN;
            const bool isPrepared = next.Get() != nullptr && PrepareLevel(root, *destination, spawnId, *next) == true;
            if (isPrepared == false || UpdateView(raster, *next, width, height) == false)
            {
                next.Reset();
                hasDoorError = true;
                anima::SetWalkthroughTitle(native, "ANIMA — Can't enter. See Terminal, then press E to retry.");
                std::fputs("Door destination could not be prepared. You are still in the current room.\n", stderr);
            }
            ClearHeldActions(keyboard, keys);
        }

        const Level& drawable = next.Get() == nullptr ? *active : *next;
        if ((isResized == true || hasPresented == false || hasDoorError == true ||
             (next.Get() == nullptr &&
              (oldEyeWorld != active->EyeWorld || motion.Horizontal != 0 || motion.Vertical != 0))) &&
            UpdateView(raster, drawable, width, height) == false)
        {
            return false;
        }
        const rhi::RasterStatus presented = raster.Present(surface);
        if (presented == rhi::RasterStatus::NotReady)
        {
            threading::SleepFor(time::Milliseconds(1));
            continue;
        }
        if (presented != rhi::RasterStatus::Ready)
        {
            return false;
        }
        if (hasPresented == false)
        {
            std::puts("World ready. WASD moves, Space jumps, E uses doors, Enter captures the pointer.");
            std::fflush(stdout);
            hasPresented = true;
        }
        if (hasDoorError == true)
        {
            if (check != Check::None)
            {
                return check == Check::RejectedDestination && room == &OPENING &&
                       script.Current == VerificationInput::Phase::AtDoor;
            }
            hasDoorError = false;
        }
        if (next.Get() != nullptr)
        {
            active = Move(next);
            room = destination;
            previous = time::NowTicks();
            wasNearDoor = false;
            anima::SetWalkthroughTitle(native, room->Name);
            std::printf("Arrived in %s at (%.2f, %.2f, %.2f).\n",
                        room->Name,
                        active->EyeWorld.X,
                        active->EyeWorld.Y,
                        active->EyeWorld.Z);
            std::fflush(stdout);
            if (check != Check::None)
            {
                using enum VerificationInput::Phase;
                if (check == Check::Route && room == &CORRIDOR && script.Current == AtDoor)
                {
                    script.Current = EnteredCorridor;
                }
                else
                {
                    return check == Check::Route && room == &OPENING && script.Current == AtReturnDoor;
                }
            }
        }
        ++frame;
        if (check != Check::None && frame >= VERIFY_FRAME_LIMIT)
        {
            std::fprintf(stderr,
                         "Door verification timed out at (%.2f, %.2f, %.2f).\n",
                         active->EyeWorld.X,
                         active->EyeWorld.Y,
                         active->EyeWorld.Z);
            return false;
        }
    }
    return check == Check::None;
}

[[nodiscard]] bool Run(std::string_view root, Check check) noexcept
{
    core::UniquePtr<Level> initial;
    initial.Reset(new (std::nothrow) Level);
    if (initial.Get() == nullptr || PrepareLevel(root, OPENING, START_SPAWN, *initial) == false)
    {
        return false;
    }
    platform::WindowManager manager;
    core::UniquePtr<platform::Window> window;
    if (manager.Initialize({}) == false ||
        manager.CreateWindow({.Name = OPENING.Name, .Width = WINDOW_WIDTH, .Height = WINDOW_HEIGHT}, window) == false)
    {
        std::fputs("Cannot open the walkthrough window. Launch ANIMA from a macOS desktop session.\n", stderr);
        return false;
    }
    rhi::DeviceHandle device;
    rhi::SurfaceHandle surface;
    const rhi::DeviceStatus ready = rhi::CreateDevice({.Name = "ANIMA", .Version = 1},
                                                      window->GetNativeWindowInfo(),
                                                      first_person::MakePlayerDeviceDescription(),
                                                      device,
                                                      surface);
    const bool isSuccessful =
        ready == rhi::DeviceStatus::Ready && Play(root, check, *window, device, surface, initial) == true;
    rhi::Shutdown();
    return isSuccessful;
}
} // namespace

int main(int argumentCount, char** arguments)
{
    std::signal(SIGTERM, RequestStop);
    std::signal(SIGINT, RequestStop);
    constexpr int CHECK_ARGUMENT_COUNT = 3;
    if (argumentCount == 2)
    {
        return Run(arguments[1], Check::None) ? 0 : 1;
    }
    if (argumentCount == CHECK_ARGUMENT_COUNT)
    {
        const std::string_view option = arguments[2];
        if (option == "--verify-route" || option == "--verify-rejected-destination")
        {
            return Run(arguments[1], option == "--verify-route" ? Check::Route : Check::RejectedDestination) ? 0 : 1;
        }
    }
    std::fputs("Usage: anima-walkthrough PROJECT_ROOT [--verify-route | --verify-rejected-destination]\n", stderr);
    return 2;
}
