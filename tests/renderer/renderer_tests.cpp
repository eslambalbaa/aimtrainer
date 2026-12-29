#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "core/i_renderer.hpp"

#include "gpu_types.hpp"

#include <doctest/doctest.h>
#include <vkforge/vkforge.hpp>

#include <array>
#include <filesystem>

using namespace aim;
using namespace aim::renderer;

TEST_CASE("GPU std140 UBO and push constant layout guarantees") {
    CHECK(sizeof(GpuPointLight) == 32u);
    CHECK(sizeof(GpuFrameUniforms) == 400u);
    CHECK(sizeof(GpuMaterialUniforms) == 48u);
    CHECK(sizeof(DrawPushConstants) == 96u);
    CHECK(sizeof(DrawPushConstants) <= 128u);
}

TEST_CASE("Present mode selection fallback order") {
    const std::array<VkPresentModeKHR, 3> all_modes{
        VK_PRESENT_MODE_FIFO_KHR,
        VK_PRESENT_MODE_MAILBOX_KHR,
        VK_PRESENT_MODE_IMMEDIATE_KHR,
    };
    CHECK(select_present_mode(PresentMode::Immediate, all_modes) == VK_PRESENT_MODE_IMMEDIATE_KHR);
    CHECK(select_present_mode(PresentMode::Mailbox, all_modes) == VK_PRESENT_MODE_MAILBOX_KHR);
    CHECK(select_present_mode(PresentMode::Fifo, all_modes) == VK_PRESENT_MODE_FIFO_KHR);

    const std::array<VkPresentModeKHR, 2> no_immediate{
        VK_PRESENT_MODE_FIFO_KHR,
        VK_PRESENT_MODE_MAILBOX_KHR,
    };
    CHECK(select_present_mode(PresentMode::Immediate, no_immediate) == VK_PRESENT_MODE_MAILBOX_KHR);

    const std::array<VkPresentModeKHR, 1> fifo_only{VK_PRESENT_MODE_FIFO_KHR};
    CHECK(select_present_mode(PresentMode::Immediate, fifo_only) == VK_PRESENT_MODE_FIFO_KHR);
    CHECK(select_present_mode(PresentMode::Mailbox, fifo_only) == VK_PRESENT_MODE_FIFO_KHR);

    CHECK(to_core_present_mode(VK_PRESENT_MODE_IMMEDIATE_KHR) == PresentMode::Immediate);
    CHECK(to_core_present_mode(VK_PRESENT_MODE_MAILBOX_KHR) == PresentMode::Mailbox);
    CHECK(to_core_present_mode(VK_PRESENT_MODE_FIFO_KHR) == PresentMode::Fifo);
}

TEST_CASE("MSAA sample count clamping and sRGB format detection") {
    const VkSampleCountFlags mask_4x =
        VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_2_BIT | VK_SAMPLE_COUNT_4_BIT;
    CHECK(clamp_msaa_samples(8, mask_4x) == VK_SAMPLE_COUNT_4_BIT);
    CHECK(clamp_msaa_samples(4, mask_4x) == VK_SAMPLE_COUNT_4_BIT);
    CHECK(clamp_msaa_samples(2, mask_4x) == VK_SAMPLE_COUNT_2_BIT);
    CHECK(clamp_msaa_samples(1, mask_4x) == VK_SAMPLE_COUNT_1_BIT);

    CHECK(is_srgb_format(VK_FORMAT_B8G8R8A8_SRGB));
    CHECK(is_srgb_format(VK_FORMAT_R8G8B8A8_SRGB));
    CHECK(!is_srgb_format(VK_FORMAT_B8G8R8A8_UNORM));
}

TEST_CASE("Compiled Vulkan 1.3 SPIR-V shader loading and magic verification") {
    const std::filesystem::path shader_dir(AIMTRAINER_SHADER_DIR);
    auto vert = load_spirv_words(shader_dir / "pbr.vert.spv");
    REQUIRE(vert.ok());
    CHECK(vert.value().size() > 16u);
    CHECK(vert.value()[0] == kSpirvMagic);

    auto frag = load_spirv_words(shader_dir / "pbr.frag.spv");
    REQUIRE(frag.ok());
    CHECK(frag.value().size() > 16u);
    CHECK(frag.value()[0] == kSpirvMagic);

    auto missing = load_spirv_words(shader_dir / "does_not_exist.spv");
    CHECK(!missing.ok());
    CHECK(missing.error().code == ErrorCode::NotFound);

    auto renderer = create_renderer();
    REQUIRE(renderer != nullptr);
    CHECK(renderer->swapchain_generation() == 0u);
    renderer->shutdown();
}

TEST_CASE("Standalone vkforge renderer contract without platform/game coupling") {
    auto standalone = vkforge::create_renderer();
    REQUIRE(standalone != nullptr);
    CHECK(standalone->swapchain_generation() == 0u);

    // Rejects incomplete surface provider cleanly without crashing.
    vkforge::SurfaceProvider empty_provider{};
    const vkforge::Status st = standalone->initialize(empty_provider, vkforge::RendererConfig{});
    CHECK(!st.ok());
    CHECK(st.code() == vkforge::ErrorCode::InvalidArgument);
    standalone->shutdown();
}
