#pragma once
#include "IHook.hpp"
#include "HookRegistry.hpp"
#include <string>

namespace gameunlocker {

class GpuHook : public IHook {
public:
    GpuHook() = default;
    ~GpuHook() override = default;
    const char* getName() const override {
        return "GPU Spoof (GLES/Vulkan)";
    }

    bool isSupported(const Context& /*ctx*/) const override { return enabled_; }

    bool onEnable(const Context& ctx) override;

    static void setConfig(bool enabled, const std::string& vendor, const std::string& renderer);

private:
    static bool enabled_;
};
} 