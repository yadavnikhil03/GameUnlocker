#pragma once
#include "IHook.hpp"
#include "HookRegistry.hpp"
#include <string>

namespace gameunlocker {

class CpuInfoHook : public IHook {
public:
    CpuInfoHook() = default;
    ~CpuInfoHook() override = default;

    const char* getName() const override {
        return "Per-Process /proc/cpuinfo Spoof";
    }

    bool isSupported(const Context& /*ctx*/) const override {
        return enabled_;
    }

    bool onEnable(const Context& ctx) override;

    static void setConfig(bool enabled, const std::string& hardware);

private:
    static bool enabled_;
    static std::string hardware_;
};

} // namespace gameunlocker
