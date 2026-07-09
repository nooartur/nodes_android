#include <jni.h>

#include <sstream>
#include <string>
#include <vector>

#include "android_core.h"

namespace
{
jstring to_jstring(JNIEnv* env, const std::string& value)
{
    return env->NewStringUTF(value.c_str());
}

std::string from_jstring(JNIEnv* env, jstring value)
{
    if (value == nullptr)
    {
        return "";
    }

    const char* chars = env->GetStringUTFChars(value, nullptr);
    if (chars == nullptr)
    {
        return "";
    }

    std::string result = chars;
    env->ReleaseStringUTFChars(value, chars);
    return result;
}

std::string join_lines(const std::vector<std::string>& lines)
{
    std::stringstream ss;

    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        if (i != 0)
        {
            ss << '\n';
        }

        ss << lines[i];
    }

    return ss.str();
}
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_twop2p_nodeandroid_NodeCore_setStoragePath(
    JNIEnv* env,
    jclass,
    jstring path)
{
    return p2p::android::set_storage_path(from_jstring(env, path))
        ? JNI_TRUE
        : JNI_FALSE;
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_twop2p_nodeandroid_NodeCore_snapshotText(
    JNIEnv* env,
    jclass)
{
    const auto snapshot = p2p::android::snapshot();

    std::stringstream ss;
    ss << snapshot.status << "\n\n"
       << "node_id = " << snapshot.node_id << "\n"
       << "log path = " << snapshot.log_path << "\n\n"
       << "Bootstrap:\n"
       << join_lines(snapshot.bootstrap_peers) << "\n\n"
       << "Peers:\n"
       << join_lines(snapshot.peers) << "\n\n"
       << "Events:\n"
       << join_lines(snapshot.events);

    return to_jstring(env, ss.str());
}
