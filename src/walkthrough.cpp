#include "door_prompt.hpp"
#include "player_device.h"
#include "player_scene.h"
#include "player_view.h"
#include "walkthrough_audio.hpp"
#include "walkthrough_flashlight.hpp"
#include "walkthrough_presenter.hpp"

#include <ludus/content/content.h>
#include <ludus/foundation/math/projection.hpp>
#include <ludus/foundation/math/scalar.hpp>
#include <ludus/foundation/strings/string.hpp>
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
using anima::FlashlightState;
using ludus::gameplay::traversal::WalkingController;

enum class Check : uint8
{
    None,
    Startup,
    Route,
    Flashlight,
    RejectedDestination,
};

struct Room final
{
    const char* Name;
    const char* Prompt;
    std::string_view SnapshotPath;
    std::string_view DoorEntity;
    std::string_view HandleEntity;
    float64 DoorSide;
    bool HasHingeAtMeshOrigin = false;
};

constexpr Room OPENING{"ANIMA — Opening Room",
                       "ANIMA — [E] Enter Level 2",
                       "out/opening.luplay",
                       "4cb35b50-88ad-4dcc-a1ec-343b77f5b650",
                       "e5160f3a-5afa-4c69-9bc4-6100596c6ecd",
                       1,
                       true};
constexpr Room CORRIDOR{"ANIMA — Level 2",
                        "ANIMA — [E] Return to Opening Room",
                        "out/level-02.luplay",
                        "south-return",
                        "south-return-handle",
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
constexpr uint64 VERIFY_FRAME_LIMIT = 900;
constexpr float64 DOOR_SWING_SECONDS = 1;
constexpr float64 FADE_DELAY_SECONDS = 0.35;
constexpr float64 FADE_OUT_SECONDS = 0.9;
constexpr float64 BLACK_HOLD_SECONDS = 0.3;
constexpr float64 FADE_IN_SECONDS = 0.8;
constexpr float32 DOOR_SWING_DEGREES = 25;
constexpr float64 VERIFY_STEP_SECONDS = 1.0 / 60;
volatile std::sig_atomic_t gShouldStop = 0;

struct DoorPart final
{
    usize Index = 0;
    math::Affine3 Closed;
};

struct Level final
{
    first_person::PlayableSnapshot Snapshot;
    first_person::PlayerScene Scene;
    WalkingController Walk;
    anima::WalkthroughFlashlight Flashlight;
    camera::CameraControlView Aim;
    math::Vector3d EyeWorld;
    math::Vector3 DoorWorld;
    math::Vector3 HingeWorld;
    DoorPart Panel;
    DoorPart Handle;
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
    bool hasHandle = false;
    for (usize i = 0; i < objects.Count(); ++i)
    {
        const parsing::JsonValue object = objects.At(i);
        std::string_view id;
        if (object.Get("entity").String(id) == false)
        {
            continue;
        }
        bool isCollider = false;
        if (id == room.DoorEntity && object.Get("staticCollider").Boolean(isCollider) == true && isCollider == true)
        {
            const math::Affine3 closed = outLevel.Scene.Items[i].MeshToWorld;
            outLevel.Panel = {i, closed};
            outLevel.DoorWorld = closed.Translation;
            outLevel.HingeWorld = closed.Translation - closed.Columns[0] * static_cast<float32>(room.DoorSide * 0.5);
            if (room.HasHingeAtMeshOrigin == true)
            {
                // The opening leaf's mesh origin is the Sequencer pivot. Interact still tests the mesh centre.
                const renderer::MeshDescription& geometry =
                    outLevel.Scene.Meshes[outLevel.Scene.Items[i].MeshIndex].Geometry;
                if (geometry.Positions == nullptr || geometry.VertexCount == 0)
                {
                    std::fprintf(stderr, "%s: restore the north door leaf mesh and prepare the World again.\n",
                                 room.Name);
                    return false;
                }
                float32 leftMesh = geometry.Positions[0].X;
                float32 rightMesh = leftMesh;
                for (usize vertex = 1; vertex < geometry.VertexCount; ++vertex)
                {
                    leftMesh = math::Min(leftMesh, geometry.Positions[vertex].X);
                    rightMesh = math::Max(rightMesh, geometry.Positions[vertex].X);
                }
                outLevel.DoorWorld = math::TransformPoint(closed, {(leftMesh + rightMesh) * 0.5F, 0, 0});
                outLevel.HingeWorld = closed.Translation;
            }
            hasDoor = true;
        }
        if (id == room.HandleEntity)
        {
            outLevel.Handle = {i, outLevel.Scene.Items[i].MeshToWorld};
            hasHandle = true;
        }
    }
    if (hasDoor == false || hasHandle == false)
    {
        std::fprintf(stderr,
                     "%s: restore the door, its Static Collider and its handle, then prepare the World.\n",
                     room.Name);
        return false;
    }

    if (outLevel.Flashlight.Bind(outLevel.Snapshot, &room == &OPENING, outLevel.Scene) == false)
    {
        std::fprintf(
            stderr,
            "%s: prepare the World with the flashlight pickup in the opening room and room for two spotlights.\n",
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

[[nodiscard]] const char* GetRoomPrompt(const Room& room, const Level& level, FlashlightState flashlight) noexcept
{
    if (flashlight == FlashlightState::OnGround && level.Flashlight.IsInReach(level.EyeWorld) == true)
    {
        return "ANIMA — [E] Pick up flashlight";
    }
    if (CanUseDoor(level, room) == true)
    {
        return room.Prompt;
    }
    switch (flashlight)
    {
        case FlashlightState::CarriedOff:
            return "ANIMA — [F] Turn flashlight on";
        case FlashlightState::CarriedOn:
            return "ANIMA — [F] Turn flashlight off";
        case FlashlightState::OnGround:
            return room.Name;
    }
    return room.Name;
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

[[nodiscard]] bool UpdateView(anima::WalkthroughPresenter& inoutRenderer,
                              Level& inoutLevel,
                              FlashlightState flashlight,
                              uint32 width,
                              uint32 height,
                              bool hasChangedContent) noexcept
{
    math::Quaternion orientation;
    if (camera::TryComputeControlOrientation(inoutLevel.Aim, orientation) != camera::CameraStatus::Success)
    {
        return false;
    }
    renderer::ViewDescription view;
    view.CameraPosition = {static_cast<float32>(inoutLevel.EyeWorld.X),
                           static_cast<float32>(inoutLevel.EyeWorld.Y),
                           static_cast<float32>(inoutLevel.EyeWorld.Z)};
    view.CameraForward = math::Rotate(orientation, {0, 0, -1});
    view.Depth = renderer::DepthConvention::ReverseZ;
    view.Atmosphere = inoutLevel.Snapshot.Atmosphere;
    inoutLevel.Flashlight.Update(flashlight, view.CameraPosition, orientation, inoutLevel.Scene);

    math::Matrix4 worldToView;
    math::Matrix4 viewToClip;
    constexpr float32 NEAR_METRES = 0.05F;
    constexpr float32 FAR_METRES = 80.0F;
    if (first_person::TryBuildPlayerWorldToView(view.CameraPosition, orientation, worldToView) !=
            math::MathStatus::Success ||
        math::TryPerspectiveReverseZ(inoutLevel.Snapshot.Scene.VerticalFov,
                                     static_cast<float32>(width) / height,
                                     NEAR_METRES,
                                     FAR_METRES,
                                     viewToClip) != math::MathStatus::Success)
    {
        return false;
    }
    view.WorldToClip = viewToClip * worldToView;
    return inoutRenderer.Update(inoutLevel.Scene.Meshes.AsView(),
                                inoutLevel.Scene.Items.AsView(),
                                inoutLevel.Scene.Inputs,
                                view,
                                hasChangedContent) == rhi::RasterStatus::Ready;
}

enum class DoorPhase : uint8
{
    Idle,
    Swinging,
    Covered,
    Revealing,
};

struct DoorSequence final
{
    DoorPhase Phase = DoorPhase::Idle;
    float64 Age = 0;
    bool HasRejectedDestination = false;
    bool HasShownSwing = false;
};

[[nodiscard]] float32 ComputeBlackOpacity(const DoorSequence& door) noexcept
{
    switch (door.Phase)
    {
        case DoorPhase::Idle:
            return 0;
        case DoorPhase::Swinging:
            return static_cast<float32>(math::Clamp((door.Age - FADE_DELAY_SECONDS) / FADE_OUT_SECONDS, 0.0, 1.0));
        case DoorPhase::Covered:
            return 1;
        case DoorPhase::Revealing:
            return static_cast<float32>(1 - math::Clamp((door.Age - BLACK_HOLD_SECONDS) / FADE_IN_SECONDS, 0.0, 1.0));
    }
    return 0;
}

void RotatePart(Level& inoutLevel, const DoorPart& part, math::Quaternion swing) noexcept
{
    math::Affine3 transformed;
    for (usize axis = 0; axis < 3; ++axis)
    {
        transformed.Columns[axis] = math::Rotate(swing, part.Closed.Columns[axis]);
    }
    transformed.Translation =
        inoutLevel.HingeWorld + math::Rotate(swing, part.Closed.Translation - inoutLevel.HingeWorld);
    inoutLevel.Scene.Items[part.Index].MeshToWorld = transformed;
}

[[nodiscard]] bool SwingDoor(Level& inoutLevel, float64 age) noexcept
{
    const float64 progress = math::Clamp(age / DOOR_SWING_SECONDS, 0.0, 1.0);
    const float32 angle =
        math::DegreesToRadians(DOOR_SWING_DEGREES) * static_cast<float32>(math::Sin(progress * math::kHalfPi));
    math::Quaternion swing;
    if (math::TryFromAxisAngle({0, 1, 0}, angle, swing) != math::MathStatus::Success)
    {
        return false;
    }
    RotatePart(inoutLevel, inoutLevel.Panel, swing);
    RotatePart(inoutLevel, inoutLevel.Handle, swing);
    return true;
}

void PlayDoorCreak(anima::WalkthroughAudio& audio, const Level& level) noexcept
{
    math::Quaternion orientation;
    if (camera::TryComputeControlOrientation(level.Aim, orientation) != camera::CameraStatus::Success)
    {
        return;
    }
    const math::Vector3 forward = math::Rotate(orientation, {0, 0, -1});
    const math::Vector3 up = math::Rotate(orientation, {0, 1, 0});
    const ludus::audio::AudioVec3 ear{static_cast<float32>(level.EyeWorld.X),
                                      static_cast<float32>(level.EyeWorld.Y),
                                      static_cast<float32>(level.EyeWorld.Z)};
    if (audio.PlayDoor({level.DoorWorld.X, level.DoorWorld.Y, level.DoorWorld.Z},
                       {.PanningPosition = ear,
                        .AttenuationPosition = ear,
                        .Forward = {forward.X, forward.Y, forward.Z},
                        .Up = {up.X, up.Y, up.Z}}) == false)
    {
        std::fputs("Door creak could not play. Check the cue in the audio catalog.\n", stderr);
    }
}

struct VerificationInput final
{
    enum class Phase : uint8
    {
        OutsideDoor,
        WalkNorth,
        TestFlashlight,
        WalkEast,
        AtDoor,
        EnteredCorridor,
        WalkSouth,
        AtReturnDoor
    };
    Phase Current = Phase::OutsideDoor;
    usize FlashlightStep = 0;
    float32 FloorWithLightOff = 0;
    math::Vector3 BeamDirectionWorld;
};

void IngestVerification(input::InputSystem& inoutInput, input::Key key, input::KeyTransition transition) noexcept
{
    static_cast<void>(
        inoutInput.Ingest({.Source = input::RecordSource::Replay, .Transition = transition, .PhysicalKey = key}));
}

void AdvanceVerification(VerificationInput& inoutScript,
                         input::InputSystem& inoutInput,
                         input::RelativePointerMotion& inoutMotion,
                         const Level& level,
                         uint64 frame,
                         bool shouldVerifyFlashlight) noexcept
{
    using enum input::KeyTransition;
    using enum VerificationInput::Phase;
    if (inoutScript.Current == OutsideDoor && frame == 1)
    {
        IngestVerification(inoutInput, input::Key::KeyE, Down);
        if (shouldVerifyFlashlight == true)
        {
            IngestVerification(inoutInput, input::Key::KeyF, Down);
        }
    }
    if (inoutScript.Current == OutsideDoor && frame == 2)
    {
        IngestVerification(inoutInput, input::Key::KeyE, Up);
        if (shouldVerifyFlashlight == true)
        {
            IngestVerification(inoutInput, input::Key::KeyF, Up);
        }
        IngestVerification(inoutInput, input::Key::KeyW, Down);
        inoutScript.Current = WalkNorth;
    }
    constexpr float32 FLOOR_LOOK_MOTION = 145;
    constexpr float32 SWEEP_LOOK_MOTION = 90;
    if (shouldVerifyFlashlight == true && inoutScript.Current == WalkNorth && inoutScript.FlashlightStep == 0 &&
        level.Flashlight.IsInReach(level.EyeWorld) == true)
    {
        IngestVerification(inoutInput, input::Key::KeyW, Up);
        IngestVerification(inoutInput, input::Key::KeyE, Down);
        IngestVerification(inoutInput, input::Key::KeyF, Down);
        inoutMotion.Vertical = FLOOR_LOOK_MOTION;
        inoutScript.Current = TestFlashlight;
    }
    else if (inoutScript.Current == TestFlashlight)
    {
        switch (inoutScript.FlashlightStep)
        {
            case 1:
                IngestVerification(inoutInput, input::Key::KeyE, Up);
                IngestVerification(inoutInput, input::Key::KeyF, Up);
                break;
            case 2:
                IngestVerification(inoutInput, input::Key::KeyF, Down);
                break;
            case 3:
                inoutMotion.Horizontal = SWEEP_LOOK_MOTION;
                break;
            case 4:
                IngestVerification(inoutInput, input::Key::KeyF, Up);
                inoutMotion.Horizontal = -SWEEP_LOOK_MOTION;
                break;
            case 5:
                IngestVerification(inoutInput, input::Key::KeyF, Down);
                break;
            case 6:
                IngestVerification(inoutInput, input::Key::KeyF, Up);
                break;
            default:
                IngestVerification(inoutInput, input::Key::KeyF, Down);
                IngestVerification(inoutInput, input::Key::KeyW, Down);
                inoutMotion.Vertical = -FLOOR_LOOK_MOTION;
                inoutScript.Current = WalkNorth;
                break;
        }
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

[[nodiscard]] bool VerifyFlashlightFrame(VerificationInput& inoutScript,
                                         anima::WalkthroughPresenter& presenter,
                                         const Level& level,
                                         FlashlightState flashlight) noexcept
{
    using enum VerificationInput::Phase;
    if (inoutScript.Current == OutsideDoor)
    {
        return flashlight == FlashlightState::OnGround && level.Flashlight.Matches(flashlight, level.Scene) == true;
    }
    if (inoutScript.Current != TestFlashlight)
    {
        return true;
    }
    const usize step = inoutScript.FlashlightStep++;
    const FlashlightState expected = step >= 2 && step <= 4 ? FlashlightState::CarriedOn : FlashlightState::CarriedOff;
    if (flashlight != expected || level.Flashlight.Matches(flashlight, level.Scene) == false)
    {
        std::fprintf(stderr, "Flashlight pickup or toggle verification failed at step %zu.\n", step);
        return false;
    }
    if (step == 1)
    {
        return presenter.ReadCentreBrightness(inoutScript.FloorWithLightOff);
    }
    if (step == 2)
    {
        float32 floorWithLightOn = 0;
        if (presenter.ReadCentreBrightness(floorWithLightOn) == false)
        {
            std::fputs("Could not read the floor from the Raster graph.\n", stderr);
            return false;
        }
        constexpr float32 MINIMUM_BRIGHTNESS_INCREASE = 4;
        std::printf("Raster floor brightness with flashlight off and on: %.2f and %.2f.\n",
                    inoutScript.FloorWithLightOff,
                    floorWithLightOn);
        if (floorWithLightOn < inoutScript.FloorWithLightOff + MINIMUM_BRIGHTNESS_INCREASE)
        {
            return false;
        }
        const BorrowedView<const renderer::DirectLight> lights = level.Scene.Inputs.Lights;
        inoutScript.BeamDirectionWorld = lights[lights.GetSize() - 1].Direction;
    }
    if (step == 3)
    {
        const BorrowedView<const renderer::DirectLight> lights = level.Scene.Inputs.Lights;
        if (inoutScript.BeamDirectionWorld == lights[lights.GetSize() - 1].Direction)
        {
            std::fputs("The flashlight beam did not follow the camera turn.\n", stderr);
            return false;
        }
    }
    if (step == 5)
    {
        float32 floorAfterTurningOff = 0;
        constexpr float32 MAXIMUM_BRIGHTNESS_DIFFERENCE = 1;
        if (presenter.ReadCentreBrightness(floorAfterTurningOff) == false ||
            math::Abs(floorAfterTurningOff - inoutScript.FloorWithLightOff) > MAXIMUM_BRIGHTNESS_DIFFERENCE)
        {
            std::fputs("The floor did not return to its original brightness when the flashlight turned off.\n", stderr);
            return false;
        }
        std::puts("Flashlight pickup, toggle, held key and camera following verified.");
    }
    return true;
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
    anima::WalkthroughPresenter raster;
    anima::WalkthroughAudio audio;
    input::InputSystem keyboard;
    if (raster.Open(device) == false || keyboard.IsValid() == false)
    {
        return false;
    }
    if (check == Check::None || check == Check::Startup)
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
    const char* titleOrNull = nullptr;
    bool hasAudio = false;
    DoorSequence door;
    FlashlightState flashlight = FlashlightState::OnGround;
    VerificationInput script;
    const bool shouldVerifyFlashlight = check == Check::Flashlight;
    const bool shouldReplayRoute = check == Check::Route || shouldVerifyFlashlight == true;
    const bool shouldReplay = shouldReplayRoute == true || check == Check::RejectedDestination;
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
        const float64 elapsed = shouldReplay == false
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
        input::RelativePointerMotion motion = window.TakeRelativePointerMotion();
        if (shouldReplay == true && hasPresented == true && door.Phase == DoorPhase::Idle)
        {
            motion = {};
            AdvanceVerification(script, keyboard, motion, *active, frame, shouldVerifyFlashlight);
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
        if (hasAudio == true && audio.Service() == false)
        {
            hasAudio = false;
        }
        if (check == Check::Startup && hasPresented == true && audio.HasAudibleAmbience() == true)
        {
            return true;
        }

        if (door.Phase == DoorPhase::Idle && AdvancePlayer(*active, keys, motion, elapsed) == false)
        {
            return false;
        }

        const Room* destination = room == &OPENING ? &CORRIDOR : &OPENING;
        bool hasChangedScene = false;
        if (door.Phase == DoorPhase::Idle)
        {
            const bool hasInteractPress = keys.Pressed[static_cast<usize>(input::Key::KeyE)];
            const bool hasTakenFlashlight = flashlight == FlashlightState::OnGround && hasInteractPress == true &&
                                            active->Flashlight.IsInReach(active->EyeWorld) == true;
            if (hasTakenFlashlight == true)
            {
                flashlight = FlashlightState::CarriedOff;
                hasChangedScene = true;
            }
            else if (flashlight != FlashlightState::OnGround &&
                     keys.Pressed[static_cast<usize>(input::Key::KeyF)] == true)
            {
                flashlight =
                    flashlight == FlashlightState::CarriedOn ? FlashlightState::CarriedOff : FlashlightState::CarriedOn;
                hasChangedScene = true;
            }

            const char* prompt = GetRoomPrompt(*room, *active, flashlight);
            if (prompt != titleOrNull)
            {
                anima::SetWalkthroughTitle(native, prompt);
                titleOrNull = prompt;
            }
            if (hasInteractPress == true && CanUseDoor(*active, *room) == true && hasTakenFlashlight == false)
            {
                door = {.Phase = DoorPhase::Swinging};
                anima::SetWalkthroughTitle(native, "ANIMA — Opening door…");
                if (hasAudio == true)
                {
                    PlayDoorCreak(audio, *active);
                }
            }
        }
        else if (door.Phase == DoorPhase::Swinging || door.Phase == DoorPhase::Revealing)
        {
            door.Age += elapsed;
        }

        if (door.Phase == DoorPhase::Swinging)
        {
            if (SwingDoor(*active, door.Age) == false)
            {
                return false;
            }
            hasChangedScene = true;
        }
        if (door.Phase == DoorPhase::Covered && next.Get() == nullptr)
        {
            next.Reset(new (std::nothrow) Level);
            const std::string_view spawnId = destination == &CORRIDOR ? CORRIDOR_SPAWN : RETURN_SPAWN;
            if (next.Get() == nullptr || PrepareLevel(root, *destination, spawnId, *next) == false ||
                UpdateView(raster, *next, flashlight, width, height, true) == false)
            {
                next.Reset();
                active->Scene.Items[active->Panel.Index].MeshToWorld = active->Panel.Closed;
                active->Scene.Items[active->Handle.Index].MeshToWorld = active->Handle.Closed;
                door = {.Phase = DoorPhase::Revealing, .HasRejectedDestination = true};
                hasChangedScene = true;
                std::fputs("Door destination could not be prepared. You are still in the current room.\n", stderr);
            }
            previous = time::NowTicks();
        }

        Level& drawable = next.Get() == nullptr ? *active : *next;
        const bool hasMovedView = door.Phase == DoorPhase::Idle &&
                                  (oldEyeWorld != active->EyeWorld || motion.Horizontal != 0 || motion.Vertical != 0);
        const bool hasChangedContent =
            hasChangedScene == true || (hasMovedView == true && flashlight == FlashlightState::CarriedOn);
        if ((isResized == true || hasPresented == false || hasChangedContent == true || hasMovedView == true) &&
            UpdateView(raster, drawable, flashlight, width, height, hasChangedContent) == false)
        {
            return false;
        }
        const float32 opacity = ComputeBlackOpacity(door);
        const rhi::RasterStatus presented = raster.Present(surface, opacity);
        if (presented == rhi::RasterStatus::NotReady)
        {
            threading::SleepFor(time::Milliseconds(1));
            continue;
        }
        if (presented != rhi::RasterStatus::Ready)
        {
            std::fputs("Could not present the walkthrough frame and its fade.\n", stderr);
            return false;
        }
        if (shouldVerifyFlashlight == true && door.Phase == DoorPhase::Idle &&
            VerifyFlashlightFrame(script, raster, *active, flashlight) == false)
        {
            return false;
        }
        if (hasPresented == false)
        {
            std::puts("World ready. WASD moves, Space jumps, E interacts, Enter captures the pointer.");
            std::fflush(stdout);
            hasPresented = true;
            const std::string_view contentPath[] = {root, "/content"};
            String contentRoot;
            hasAudio = contentRoot.TryAppendMany(contentPath) == StringStatus::Ok &&
                       audio.Open(contentRoot.GetView(), ludus::audio::Mode::Device) == true;
            if (hasAudio == false && check != Check::None)
            {
                return false;
            }
            previous = time::NowTicks();
        }
        if (door.Phase == DoorPhase::Swinging && opacity < 1 && door.Age > 0)
        {
            door.HasShownSwing = active->Scene.Items[active->Panel.Index].MeshToWorld != active->Panel.Closed &&
                                 active->Scene.Items[active->Handle.Index].MeshToWorld != active->Handle.Closed;
        }
        if (door.Phase == DoorPhase::Swinging && opacity == 1)
        {
            if (shouldReplay == true && door.HasShownSwing == false)
            {
                return false;
            }
            door.Phase = DoorPhase::Covered;
            std::puts("Door swung and the outgoing frame reached full black.");
        }
        else if (next.Get() != nullptr)
        {
            active = Move(next);
            room = destination;
            door = {.Phase = DoorPhase::Revealing};
            std::printf("Arrived in %s at (%.2f, %.2f, %.2f) behind the black frame.\n",
                        room->Name,
                        active->EyeWorld.X,
                        active->EyeWorld.Y,
                        active->EyeWorld.Z);
            std::fflush(stdout);
        }
        else if (door.Phase == DoorPhase::Revealing && opacity == 0)
        {
            const bool hasRejected = door.HasRejectedDestination;
            door = {};
            ClearHeldActions(keyboard, keys);
            titleOrNull = GetRoomPrompt(*room, *active, flashlight);
            const char* title = titleOrNull;
            if (hasRejected == true)
            {
                title = "ANIMA — Can't enter. See Terminal, then press E to retry.";
            }
            anima::SetWalkthroughTitle(native, title);
            std::puts("Door fade cleared; movement restored.");
            if (shouldReplay == true)
            {
                using enum VerificationInput::Phase;
                if (shouldVerifyFlashlight == true && (flashlight != FlashlightState::CarriedOn ||
                                                       active->Flashlight.Matches(flashlight, active->Scene) == false))
                {
                    std::fputs("Flashlight state did not survive the World change.\n", stderr);
                    return false;
                }
                if (hasRejected == true)
                {
                    return check == Check::RejectedDestination && room == &OPENING && script.Current == AtDoor &&
                           active->Scene.Items[active->Panel.Index].MeshToWorld == active->Panel.Closed &&
                           active->Scene.Items[active->Handle.Index].MeshToWorld == active->Handle.Closed &&
                           hasAudio == true && audio.GetPlayedDoorCues() == 1 && audio.HasAudibleAmbience() == true;
                }
                if (shouldReplayRoute == true && room == &CORRIDOR && script.Current == AtDoor && hasAudio == true &&
                    audio.GetPlayedDoorCues() == 1 && audio.HasAudibleAmbience() == true)
                {
                    script.Current = EnteredCorridor;
                }
                else
                {
                    return shouldReplayRoute == true && room == &OPENING && script.Current == AtReturnDoor &&
                           hasAudio == true && audio.GetPlayedDoorCues() == 2 && audio.HasAudibleAmbience() == true;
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
        if (option == "--verify")
        {
            return Run(arguments[1], Check::Startup) ? 0 : 1;
        }
        if (option == "--verify-route" || option == "--verify-rejected-destination")
        {
            return Run(arguments[1], option == "--verify-route" ? Check::Route : Check::RejectedDestination) ? 0 : 1;
        }
        if (option == "--verify-flashlight")
        {
            return Run(arguments[1], Check::Flashlight) ? 0 : 1;
        }
    }
    std::fputs("Usage: anima-walkthrough PROJECT_ROOT "
               "[--verify | --verify-route | --verify-flashlight | --verify-rejected-destination]\n",
               stderr);
    return 2;
}
