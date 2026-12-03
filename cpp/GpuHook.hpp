#pragma once
#include "IHook.hpp"
#include "HookRegistry.hpp"
#include "SysPropHook.hpp"

namespace gameunlocker {

class GpuHook : public IHook {
public:
    GpuHook() = default;
    ~GpuHook() override = default;
    const char* getName() const override {
        return "GPU Spoof (GLES/Vulkan)";
    }

    bool isSupported(const Context& /*ctx*/) const override {
        auto p = SysPropHook::getProfile();
        return p.has_value() && (!p->gl_vendor.empty() || !p->gl_renderer.empty());
    }

    bool onEnable(const Context& ctx) override;
};
} 