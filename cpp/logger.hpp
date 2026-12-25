#pragma once
#include <android/log.h>
#include <unistd.h>

// Android lets an app read every line that was logged under its own uid. Zygote is
// still root when the module starts, so stop logging once the process is the game.
#define GU_LOG(priority, ...) \
    ((void)(getuid() == 0 && __android_log_print(priority, "GameUnlocker", __VA_ARGS__)))

#define LOGI(...) GU_LOG(ANDROID_LOG_INFO, __VA_ARGS__)
#define LOGW(...) GU_LOG(ANDROID_LOG_WARN, __VA_ARGS__)
#define LOGE(...) GU_LOG(ANDROID_LOG_ERROR, __VA_ARGS__)
