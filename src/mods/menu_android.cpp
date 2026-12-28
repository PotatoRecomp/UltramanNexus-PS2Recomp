#if defined(__ANDROID__)

#include <jni.h>

#include "mods/mods.h"

namespace {

std::string FromBytes(JNIEnv* env, jbyteArray bytes) {
    std::string out(static_cast<size_t>(env->GetArrayLength(bytes)), '\0');
    env->GetByteArrayRegion(bytes, 0, static_cast<jsize>(out.size()), reinterpret_cast<jbyte*>(out.data()));
    return out;
}

jbyteArray ToBytes(JNIEnv* env, const std::string& text) {
    const auto size = static_cast<jsize>(text.size());
    jbyteArray out = env->NewByteArray(size);
    if (out) env->SetByteArrayRegion(out, 0, size, reinterpret_cast<const jbyte*>(text.data()));
    return out;
}

bool Find(const std::string& id, mods::ModInfo& out) {
    for (const mods::ModInfo& mod : mods::List()) {
        if (mod.id == id) {
            out = mod;
            return true;
        }
    }
    return false;
}

}

extern "C" {

JNIEXPORT jbyteArray JNICALL Java_com_ps2recomp_android_GameMenuExtensions_nativeListMods(JNIEnv* env, jclass) {
    std::string out;
    for (const mods::ModInfo& mod : mods::List()) {
        std::string info = mod.author;
        if (!mod.version.empty()) info += (info.empty() ? "v" : " • v") + mod.version;
        if (!mod.format.empty()) info += (info.empty() ? "3D " : " • 3D ") + mod.format;
        if (mod.check == mods::Check::Ok) info += info.empty() ? "Verified" : " • verified";
        if (mod.check == mods::Check::Changed) info += (info.empty() ? "" : " • ") + ("not verified: " + mod.check_problem);
        if (mod.failed) info += (info.empty() ? "" : " • ") + mod.status;
        std::string target = mod.character;
        for (const mods::Character& c : mods::Characters()) {
            if (mod.character == c.id) target = c.name;
        }
        for (const std::string& field : {mod.id, mod.name, info, target, std::string(mod.enabled ? "1" : "0")}) {
            for (const char c : field) out += static_cast<unsigned char>(c) < 32 ? ' ' : c;
            out += '\x1f';
        }
        out += '\x1e';
    }
    return ToBytes(env, out);
}

JNIEXPORT jobjectArray JNICALL Java_com_ps2recomp_android_GameMenuExtensions_nativeCharacterNames(JNIEnv* env, jclass) {
    const auto& list = mods::Characters();
    jobjectArray out = env->NewObjectArray(static_cast<jsize>(list.size()), env->FindClass("java/lang/String"), nullptr);
    for (size_t i = 0; out && i < list.size(); ++i) {
        jstring name = env->NewStringUTF(list[i].name);
        env->SetObjectArrayElement(out, static_cast<jsize>(i), name);
        env->DeleteLocalRef(name);
    }
    return out;
}

JNIEXPORT void JNICALL Java_com_ps2recomp_android_GameMenuExtensions_nativeSetMod(
    JNIEnv* env, jclass, jbyteArray id, jboolean enabled, jint character) {
    mods::ModInfo mod;
    if (!Find(FromBytes(env, id), mod)) return;
    mod.enabled = enabled == JNI_TRUE;
    const auto& list = mods::Characters();
    if (character >= 0 && static_cast<size_t>(character) < list.size()) mod.character = list[character].id;
    mods::Change(mod);
}

JNIEXPORT void JNICALL Java_com_ps2recomp_android_GameMenuExtensions_nativeReloadMods(JNIEnv*, jclass) {
    mods::Init();
}

JNIEXPORT void JNICALL Java_com_ps2recomp_android_GameMenuExtensions_nativeRemoveMod(JNIEnv* env, jclass, jbyteArray id) {
    mods::Remove(FromBytes(env, id));
}

JNIEXPORT jbyteArray JNICALL Java_com_ps2recomp_android_GameMenuExtensions_nativeInstallMod(JNIEnv* env, jclass, jbyteArray path) {
    std::string message;
    try {
        mods::Install(FromBytes(env, path), message);
    } catch (const std::exception& e) {
        message = e.what();
    }
    return ToBytes(env, message);
}

}

#endif
