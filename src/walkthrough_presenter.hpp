#pragma once

#include <ludus/graphics/renderer/overlays.hpp>
#include <ludus/graphics/renderer/render_graph.hpp>

namespace anima
{
/// Owns the raster graph and the game-owned screen overlay in one surface submission.
class WalkthroughPresenter final
{
public:
    [[nodiscard]] bool Open(ludus::graphics::rhi::DeviceHandle device) noexcept;
    [[nodiscard]] bool Resize(ludus::foundation::uint32 width, ludus::foundation::uint32 height) noexcept;
    [[nodiscard]] ludus::graphics::rhi::RasterStatus
    Update(ludus::foundation::BorrowedView<const ludus::graphics::renderer::RenderGraphMesh> meshes,
           ludus::foundation::BorrowedView<const ludus::graphics::renderer::RenderGraphItem> items,
           const ludus::graphics::renderer::SceneShaderInputs& inputs,
           const ludus::graphics::renderer::ViewDescription& view,
           bool hasChangedContent) noexcept;
    [[nodiscard]] ludus::graphics::rhi::RasterStatus Present(ludus::graphics::rhi::SurfaceHandle surface,
                                                             ludus::foundation::float32 opacity) noexcept;
    [[nodiscard]] bool ReadCentreBrightness(ludus::foundation::float32& outBrightness) noexcept;

private:
    [[nodiscard]] bool prepareComposite() noexcept;
    [[nodiscard]] bool prepareFade(ludus::foundation::float32 opacity) noexcept;

    ludus::graphics::rhi::DeviceHandle mDevice;
    ludus::graphics::renderer::Renderer mCompositeRenderer;
    ludus::graphics::renderer::RenderGraph mGraph;
    ludus::graphics::renderer::Presentation mComposite;
    ludus::graphics::renderer::OverlayRenderer mOverlay;
    ludus::graphics::renderer::OverlayList mFadeQuad;
    ludus::graphics::renderer::PreparedOverlay mFade;
    ludus::foundation::uint32 mWidth = 0;
    ludus::foundation::uint32 mHeight = 0;
    ludus::foundation::uint32 mColorOutput = 0;
    ludus::foundation::uint64 mRevision = 0;
    ludus::foundation::uint64 mContentRevision = 0;
    ludus::foundation::float32 mFadeOpacity = 0;
    bool mHasComposite = false;
    bool mNeedsComposite = true;
    bool mHasFade = false;
};
} // namespace anima
