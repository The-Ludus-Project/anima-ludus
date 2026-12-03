#include "walkthrough_presenter.hpp"

#include "player_raster.h"
#include "renderer_composite.h"
#include "renderer_flat.h"
#include "renderer_overlay.h"

#include <ludus/foundation/threading/thread.hpp>
#include <ludus/foundation/time/time.hpp>
#include <ludus/graphics/renderer/views.hpp>
#include <ludus/graphics/rhi/lifetime.h>

namespace anima
{
namespace
{
using namespace ludus::foundation;
namespace renderer = ludus::graphics::renderer;
namespace rhi = ludus::graphics::rhi;
namespace shaders = ludus::shaders;
namespace graph = ludus::render_graph_packages::player_raster;
using Status = rhi::RasterStatus;

[[nodiscard]] Status Await(Status status, const auto& poll) noexcept
{
    constexpr uint64 TIMEOUT_TICKS = 30 * time::NANOSECONDS_PER_SECOND;
    const uint64 began = time::NowTicks();
    while (status == Status::Pending && time::NowTicks() - began < TIMEOUT_TICKS)
    {
        threading::YieldThread();
        status = poll();
    }
    return status;
}
} // namespace

bool WalkthroughPresenter::Open(rhi::DeviceHandle device) noexcept
{
    mDevice = device;
    return Await(mCompositeRenderer.Initialize(device,
                                               shaders::renderer_flat::Vertex(),
                                               shaders::renderer_flat::Fragment()),
                 [this] { return mCompositeRenderer.Poll(); }) == Status::Ready &&
           Await(mCompositeRenderer.InitializeViews(shaders::renderer_composite::Vertex(),
                                                    shaders::renderer_composite::Fragment()),
                 [this] { return mCompositeRenderer.PollViews(); }) == Status::Ready &&
           Await(
               mOverlay.Initialize(device, shaders::renderer_overlay::Vertex(), shaders::renderer_overlay::Fragment()),
               [this] { return mOverlay.Poll(); }) == Status::Ready &&
           mFadeQuad.Initialize() == Status::Ready;
}

bool WalkthroughPresenter::Resize(uint32 width, uint32 height) noexcept
{
    if (mWidth == 0)
    {
        const renderer::RenderGraphPlan plan = graph::MakePlan();
        bool hasColor = false;
        for (usize i = 0; i < plan.Resources.GetSize(); ++i)
        {
            if (plan.Resources[i].IsExported != 0 &&
                plan.Resources[i].Kind == ludus::content::render_graph_format::Aspect::Color)
            {
                mColorOutput = static_cast<uint32>(i);
                hasColor = true;
                break;
            }
        }
        if (hasColor == false || Await(mGraph.Initialize(mDevice,
                                                         plan,
                                                         graph::MakePrograms(shaders::renderer_composite::Vertex(),
                                                                             shaders::renderer_composite::Fragment()),
                                                         nullptr,
                                                         width,
                                                         height),
                                       [this] { return mGraph.Poll(); }) != Status::Ready)
        {
            return false;
        }
    }
    else
    {
        const Status resized = mGraph.Resize(width, height);
        if (resized != Status::Ready && resized != Status::Pending)
        {
            return false;
        }
    }
    mWidth = width;
    mHeight = height;
    mNeedsComposite = true;
    return true;
}

bool WalkthroughPresenter::prepareComposite() noexcept
{
    renderer::ViewMapping mapping;
    rhi::TextureHandle output;
    rhi::TextureAspect aspect;
    if (renderer::ResolveViewMapping(
            {static_cast<float32>(mWidth), static_cast<float32>(mHeight), renderer::ScreenFit::Stretch},
            {0, 0, mWidth, mHeight},
            mWidth,
            mHeight,
            mapping) != Status::Ready ||
        mGraph.GetExportAllocation(mColorOutput, output, aspect) != Status::Ready)
    {
        return false;
    }
    renderer::Presentation candidate;
    if (Await(mCompositeRenderer.PrepareSdrPresentation(output,
                                                        mapping,
                                                        renderer::PresentationTransfer::Srgb,
                                                        rhi::RasterTarget::Surface,
                                                        candidate),
              [&] { return mCompositeRenderer.GetStatus(candidate); }) != Status::Ready)
    {
        return false;
    }
    if (mHasComposite == true)
    {
        static_cast<void>(mCompositeRenderer.Release(mComposite));
    }
    mComposite = candidate;
    mHasComposite = true;
    mNeedsComposite = false;
    return true;
}

Status WalkthroughPresenter::Update(BorrowedView<const renderer::RenderGraphMesh> meshes,
                                    BorrowedView<const renderer::RenderGraphItem> items,
                                    const renderer::SceneShaderInputs& inputs,
                                    const renderer::ViewDescription& view,
                                    bool hasChangedContent) noexcept
{
    // A stable content revision lets the graph reuse its scene for camera-only updates.
    if (hasChangedContent == true || mContentRevision == 0)
    {
        ++mContentRevision;
    }
    renderer::RenderGraphReport report;
    const Status status = Await(mGraph.Update(meshes,
                                              items,
                                              {&view, 1},
                                              ++mRevision,
                                              renderer::RenderGraphCoveragePolicy::RejectIncomplete,
                                              report,
                                              &inputs,
                                              mContentRevision),
                                [this] { return mGraph.Poll(); });
    if (status != Status::Ready)
    {
        return status;
    }
    return mNeedsComposite == false || prepareComposite() == true ? Status::Ready : Status::Failed;
}

bool WalkthroughPresenter::prepareFade(float32 opacity) noexcept
{
    if (opacity == mFadeOpacity)
    {
        return true;
    }
    if (mHasFade == true)
    {
        if (mOverlay.Release(mFade) != Status::Ready)
        {
            return false;
        }
        mHasFade = false;
    }
    if (opacity > 0)
    {
        mFadeQuad.Clear();
        if (mFadeQuad.Quad({0, 0, 1, 1}, {}, {0, 0, 0, opacity}, 1, 1) != Status::Ready ||
            Await(mOverlay.Prepare(mFadeQuad, {}, mFade), [this] { return mOverlay.GetStatus(mFade); }) !=
                Status::Ready)
        {
            return false;
        }
        mHasFade = true;
    }
    mFadeOpacity = opacity;
    return true;
}

bool WalkthroughPresenter::ReadCentreBrightness(float32& outBrightness) noexcept
{
    constexpr uint32 SAMPLE_WIDTH = 16;
    constexpr usize TEXEL_BYTES = 4;
    constexpr usize ROW_BYTES = SAMPLE_WIDTH * TEXEL_BYTES;
    constexpr float32 COLOR_CHANNELS = 3;
    rhi::TextureHandle texture;
    rhi::TextureAspect aspect;
    if (mWidth < SAMPLE_WIDTH || mHeight < SAMPLE_WIDTH ||
        mGraph.GetExportAllocation(mColorOutput, texture, aspect) != Status::Ready ||
        aspect != rhi::TextureAspect::Color)
    {
        return false;
    }
    const rhi::TextureRegion region{.X = (mWidth - SAMPLE_WIDTH) / 2,
                                    .Y = (mHeight - SAMPLE_WIDTH) / 2,
                                    .Width = SAMPLE_WIDTH,
                                    .Height = SAMPLE_WIDTH};
    rhi::ReadbackTicket ticket;
    const Status requested = rhi::RequestTextureReadback(mDevice, texture, region, ROW_BYTES, ticket);
    if (requested != Status::Pending)
    {
        return false;
    }
    const Status available = Await(requested, [&] {
        static_cast<void>(rhi::PollLifetime(mDevice));
        return rhi::GetStatus(mDevice, ticket);
    });
    uint8 pixels[ROW_BYTES * SAMPLE_WIDTH];
    const bool hasRead =
        available == Status::Ready && rhi::CopyReadback(mDevice, ticket, pixels, sizeof(pixels)) == Status::Ready;
    static_cast<void>(rhi::Release(mDevice, ticket));
    if (hasRead == false)
    {
        return false;
    }
    uint32 sum = 0;
    for (usize i = 0; i < sizeof(pixels); i += TEXEL_BYTES)
    {
        sum += static_cast<uint32>(pixels[i]) + pixels[i + 1] + pixels[i + 2];
    }
    outBrightness = static_cast<float32>(sum) / (SAMPLE_WIDTH * SAMPLE_WIDTH * COLOR_CHANNELS);
    return true;
}

Status WalkthroughPresenter::Present(rhi::SurfaceHandle surface, float32 opacity) noexcept
{
    if (prepareFade(opacity) == false)
    {
        return Status::Failed;
    }
    const rhi::DeviceStatus acquired = rhi::BeginFrame(mDevice, surface);
    if (acquired != rhi::DeviceStatus::Ready)
    {
        return acquired == rhi::DeviceStatus::Skipped ? Status::NotReady : Status::Failed;
    }

    const bool hasGraph = mGraph.Encode(surface) == Status::Ready;
    bool hasColor = hasGraph == true && mCompositeRenderer.DrawPresentation(mComposite) == Status::Ready;
    if (hasColor == true && mHasFade == true)
    {
        // The World graph's depth is offscreen. Initialize surface depth for the overlay's read-only pass.
        rhi::RasterPassDescription pass;
        pass.ColorLoad = rhi::RasterLoad::Load;
        pass.DepthStore = rhi::RasterStore::Store;
        hasColor = rhi::BeginRasterPass(mDevice, pass) == Status::Ready && mOverlay.Draw(mFade, pass) == Status::Ready;
    }
    rhi::SubmissionToken submitted;
    const Status ended = rhi::EndFrame(mDevice, submitted);
    if (ended != Status::Ready || mGraph.HasUnconfirmedEncoding() == false)
    {
        return Status::Failed;
    }
    const Status confirmed = Await(mGraph.ConfirmSubmission(submitted), [&] {
        static_cast<void>(rhi::PollLifetime(mDevice));
        return rhi::GetStatus(mDevice, submitted);
    });
    return hasColor == true && confirmed == Status::Ready ? Status::Ready : Status::Failed;
}
} // namespace anima
