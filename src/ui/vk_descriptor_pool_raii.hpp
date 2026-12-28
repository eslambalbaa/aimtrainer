#pragma once

#include <volk.h>

#include <utility>

namespace aim::ui {

class ScopedDescriptorPool {
public:
    ScopedDescriptorPool() = default;
    ScopedDescriptorPool(VkDevice device, VkDescriptorPool pool) noexcept
        : device_(device), pool_(pool) {}

    ~ScopedDescriptorPool() { reset(); }

    ScopedDescriptorPool(const ScopedDescriptorPool&) = delete;
    ScopedDescriptorPool& operator=(const ScopedDescriptorPool&) = delete;

    ScopedDescriptorPool(ScopedDescriptorPool&& other) noexcept
        : device_(std::exchange(other.device_, VK_NULL_HANDLE)),
          pool_(std::exchange(other.pool_, VK_NULL_HANDLE)) {}

    ScopedDescriptorPool& operator=(ScopedDescriptorPool&& other) noexcept {
        if (this != &other) {
            reset();
            device_ = std::exchange(other.device_, VK_NULL_HANDLE);
            pool_ = std::exchange(other.pool_, VK_NULL_HANDLE);
        }
        return *this;
    }

    void reset() noexcept {
        if (device_ != VK_NULL_HANDLE && pool_ != VK_NULL_HANDLE) {
            vkDestroyDescriptorPool(device_, pool_, nullptr);
        }
        device_ = VK_NULL_HANDLE;
        pool_ = VK_NULL_HANDLE;
    }

    [[nodiscard]] VkDescriptorPool handle() const noexcept { return pool_; }
    [[nodiscard]] bool valid() const noexcept { return pool_ != VK_NULL_HANDLE; }

private:
    VkDevice device_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
};

} // namespace aim::ui
