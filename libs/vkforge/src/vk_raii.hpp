#pragma once

#include <vk_mem_alloc.h>
#include <volk.h>

#include <cstdint>
#include <utility>

namespace vkforge::detail {

class GpuBuffer {
public:
    GpuBuffer() = default;
    GpuBuffer(VmaAllocator allocator, VkBuffer buffer, VmaAllocation allocation, VkDeviceSize size,
              void* mapped = nullptr) noexcept
        : allocator_(allocator), buffer_(buffer), allocation_(allocation), size_(size),
          mapped_(mapped) {}

    ~GpuBuffer() { reset(); }

    GpuBuffer(const GpuBuffer&) = delete;
    GpuBuffer& operator=(const GpuBuffer&) = delete;

    GpuBuffer(GpuBuffer&& other) noexcept { move_from(other); }
    GpuBuffer& operator=(GpuBuffer&& other) noexcept {
        if (this != &other) {
            reset();
            move_from(other);
        }
        return *this;
    }

    void reset() noexcept {
        if (allocator_ != VK_NULL_HANDLE && buffer_ != VK_NULL_HANDLE) {
            vmaDestroyBuffer(allocator_, buffer_, allocation_);
        }
        allocator_ = VK_NULL_HANDLE;
        buffer_ = VK_NULL_HANDLE;
        allocation_ = VK_NULL_HANDLE;
        size_ = 0;
        mapped_ = nullptr;
    }

    [[nodiscard]] VkBuffer handle() const noexcept { return buffer_; }
    [[nodiscard]] VmaAllocation allocation() const noexcept { return allocation_; }
    [[nodiscard]] VkDeviceSize size() const noexcept { return size_; }
    [[nodiscard]] void* mapped() const noexcept { return mapped_; }
    [[nodiscard]] bool valid() const noexcept { return buffer_ != VK_NULL_HANDLE; }

private:
    void move_from(GpuBuffer& other) noexcept {
        allocator_ = std::exchange(other.allocator_, VK_NULL_HANDLE);
        buffer_ = std::exchange(other.buffer_, VK_NULL_HANDLE);
        allocation_ = std::exchange(other.allocation_, VK_NULL_HANDLE);
        size_ = std::exchange(other.size_, 0);
        mapped_ = std::exchange(other.mapped_, nullptr);
    }

    VmaAllocator allocator_ = VK_NULL_HANDLE;
    VkBuffer buffer_ = VK_NULL_HANDLE;
    VmaAllocation allocation_ = VK_NULL_HANDLE;
    VkDeviceSize size_ = 0;
    void* mapped_ = nullptr;
};

class GpuImage {
public:
    GpuImage() = default;
    GpuImage(VkDevice device, VmaAllocator allocator, VkImage image, VmaAllocation allocation,
             VkImageView view, VkFormat format, VkExtent2D extent,
             std::uint32_t mip_levels = 1) noexcept
        : device_(device), allocator_(allocator), image_(image), allocation_(allocation),
          view_(view), format_(format), extent_(extent), mip_levels_(mip_levels) {}

    ~GpuImage() { reset(); }

    GpuImage(const GpuImage&) = delete;
    GpuImage& operator=(const GpuImage&) = delete;

    GpuImage(GpuImage&& other) noexcept { move_from(other); }
    GpuImage& operator=(GpuImage&& other) noexcept {
        if (this != &other) {
            reset();
            move_from(other);
        }
        return *this;
    }

    void reset() noexcept {
        if (device_ != VK_NULL_HANDLE && view_ != VK_NULL_HANDLE) {
            vkDestroyImageView(device_, view_, nullptr);
        }
        if (allocator_ != VK_NULL_HANDLE && image_ != VK_NULL_HANDLE) {
            vmaDestroyImage(allocator_, image_, allocation_);
        }
        device_ = VK_NULL_HANDLE;
        allocator_ = VK_NULL_HANDLE;
        image_ = VK_NULL_HANDLE;
        allocation_ = VK_NULL_HANDLE;
        view_ = VK_NULL_HANDLE;
        format_ = VK_FORMAT_UNDEFINED;
        extent_ = {0, 0};
        mip_levels_ = 1;
    }

    [[nodiscard]] VkImage handle() const noexcept { return image_; }
    [[nodiscard]] VkImageView view() const noexcept { return view_; }
    [[nodiscard]] VkFormat format() const noexcept { return format_; }
    [[nodiscard]] VkExtent2D extent() const noexcept { return extent_; }
    [[nodiscard]] std::uint32_t mip_levels() const noexcept { return mip_levels_; }
    [[nodiscard]] bool valid() const noexcept { return image_ != VK_NULL_HANDLE; }

private:
    void move_from(GpuImage& other) noexcept {
        device_ = std::exchange(other.device_, VK_NULL_HANDLE);
        allocator_ = std::exchange(other.allocator_, VK_NULL_HANDLE);
        image_ = std::exchange(other.image_, VK_NULL_HANDLE);
        allocation_ = std::exchange(other.allocation_, VK_NULL_HANDLE);
        view_ = std::exchange(other.view_, VK_NULL_HANDLE);
        format_ = std::exchange(other.format_, VK_FORMAT_UNDEFINED);
        extent_ = std::exchange(other.extent_, VkExtent2D{0, 0});
        mip_levels_ = std::exchange(other.mip_levels_, 1u);
    }

    VkDevice device_ = VK_NULL_HANDLE;
    VmaAllocator allocator_ = VK_NULL_HANDLE;
    VkImage image_ = VK_NULL_HANDLE;
    VmaAllocation allocation_ = VK_NULL_HANDLE;
    VkImageView view_ = VK_NULL_HANDLE;
    VkFormat format_ = VK_FORMAT_UNDEFINED;
    VkExtent2D extent_{0, 0};
    std::uint32_t mip_levels_ = 1;
};

class ScopedShaderModule {
public:
    ScopedShaderModule() = default;
    ScopedShaderModule(VkDevice device, VkShaderModule mod) noexcept
        : device_(device), module_(mod) {}
    ~ScopedShaderModule() { reset(); }

    ScopedShaderModule(const ScopedShaderModule&) = delete;
    ScopedShaderModule& operator=(const ScopedShaderModule&) = delete;

    ScopedShaderModule(ScopedShaderModule&& other) noexcept
        : device_(std::exchange(other.device_, VK_NULL_HANDLE)),
          module_(std::exchange(other.module_, VK_NULL_HANDLE)) {}
    ScopedShaderModule& operator=(ScopedShaderModule&& other) noexcept {
        if (this != &other) {
            reset();
            device_ = std::exchange(other.device_, VK_NULL_HANDLE);
            module_ = std::exchange(other.module_, VK_NULL_HANDLE);
        }
        return *this;
    }

    void reset() noexcept {
        if (device_ != VK_NULL_HANDLE && module_ != VK_NULL_HANDLE) {
            vkDestroyShaderModule(device_, module_, nullptr);
        }
        device_ = VK_NULL_HANDLE;
        module_ = VK_NULL_HANDLE;
    }

    [[nodiscard]] VkShaderModule handle() const noexcept { return module_; }

private:
    VkDevice device_ = VK_NULL_HANDLE;
    VkShaderModule module_ = VK_NULL_HANDLE;
};

} // namespace vkforge::detail
