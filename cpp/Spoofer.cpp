#include "Spoofer.hpp"
#include "Fingerprint.hpp"
#include "raii.hpp"
#include "logger.hpp"
#include <cstring>

namespace gameunlocker {
Spoofer::Spoofer(const Context& ctx) : ctx_(ctx) {}

void Spoofer::setStringField(jclass clazz, const char* fieldName, const std::string& value) {
    if (value.empty()) return;
    JNIEnv* env = ctx_.getEnv();
    if (!env) {
        LOGE("Spoofer::setStringField: JNIEnv is null (field=%s)", fieldName);
        return;
    }
    jfieldID field = env->GetStaticFieldID(clazz, fieldName, "Ljava/lang/String;");
    if (!field) {
        env->ExceptionClear();
        return;
    }
    jstring js = env->NewStringUTF(value.c_str());
    if (!js) {
        env->ExceptionClear();
        return;
    }
    env->SetStaticObjectField(clazz, field, js);
    env->DeleteLocalRef(js);
    env->ExceptionClear();
}

void Spoofer::applyDeviceSpoof(const DeviceProfile& profile) {
    JNIEnv* env = ctx_.getEnv();
    if (!env) {
        LOGE("Spoofer::applyDeviceSpoof: JNIEnv is null");
        return;
    }
    jclass buildClass = env->FindClass("android/os/Build");
    if (!buildClass) {
        env->ExceptionClear();
        LOGE("Spoofer: could not find android/os/Build");
        return;
    }
    ScopedLocalRef<jclass> scopedBuild(env, buildClass);
    setStringField(buildClass, "MANUFACTURER", profile.manufacturer);
    setStringField(buildClass, "BRAND",        profile.brand);
    setStringField(buildClass, "MODEL",        profile.model);
    setStringField(buildClass, "DEVICE",       profile.device);
    setStringField(buildClass, "PRODUCT",      profile.product);
    setStringField(buildClass, "FINGERPRINT",  profile.fingerprint);
    setStringField(buildClass, "BOARD",            profile.board);
    setStringField(buildClass, "HARDWARE",         profile.hardware);
    setStringField(buildClass, "SOC_MODEL",        profile.soc_model);
    setStringField(buildClass, "SOC_MANUFACTURER", profile.soc_manufacturer);

    const Fingerprint fp = Fingerprint::parse(profile.fingerprint);
    setStringField(buildClass, "ID",      fp.id);
    setStringField(buildClass, "DISPLAY", fp.id);
    setStringField(buildClass, "TYPE",    fp.type);
    setStringField(buildClass, "TAGS",    fp.tags);

    jclass versionClass = env->FindClass("android/os/Build$VERSION");
    if (!versionClass) {
        env->ExceptionClear();
        LOGW("Spoofer: could not find android/os/Build$VERSION");
    } else {
        ScopedLocalRef<jclass> scopedVersion(env, versionClass);
        const std::string& release = !profile.android_version.empty() ? profile.android_version : fp.release;
        setStringField(versionClass, "RELEASE",             release);
        setStringField(versionClass, "RELEASE_OR_CODENAME", release);
        setStringField(versionClass, "INCREMENTAL",         fp.incremental);
        setStringField(versionClass, "SECURITY_PATCH",      profile.security_patch);
    }
    LOGI("Spoofer: applied spoof — model=%s board=%s patch=%s",
         profile.model.c_str(),
         profile.board.empty()           ? "(none)" : profile.board.c_str(),
         profile.security_patch.empty()  ? "(none)" : profile.security_patch.c_str());
}
} 