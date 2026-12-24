#include <jni.h>
#include <unistd.h>
#include <fcntl.h>
#include <sched.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <android/log.h>
#include <string>
#include <vector>
#include <fstream>
#include <sstream>
#include <cstring>
#include <cerrno>

#include "zygisk.hpp"

using zygisk::Api;
using zygisk::AppSpecializeArgs;

#define LOGD(...) __android_log_print(ANDROID_LOG_DEBUG, "AutoUnLoop", __VA_ARGS__)

static std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

static std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out;
    std::stringstream ss(s);
    std::string item;
    while (std::getline(ss, item, sep)) {
        item = trim(item);
        if (!item.empty()) out.push_back(item);
    }
    return out;
}

struct Config {
    bool enable = false;
    std::vector<std::string> packages;
    std::string loopdev = "/dev/block/loop4";
};

static Config parse_config(const std::string& text) {
    Config cfg;
    std::stringstream ss(text);
    std::string line;
    while (std::getline(ss, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        auto pos = line.find('=');
        if (pos == std::string::npos) continue;
        std::string k = trim(line.substr(0, pos));
        std::string v = trim(line.substr(pos + 1));
        if (k == "enable") cfg.enable = (v == "1");
        else if (k == "packages") cfg.packages = split(v, ',');
        else if (k == "loopdev") cfg.loopdev = v;
    }
    return cfg;
}

static std::string find_mount_point(const std::string& dev) {
    std::ifstream f("/proc/self/mounts");
    if (!f) return "";
    std::string line;
    while (std::getline(f, line)) {
        std::istringstream iss(line);
        std::string src, mp;
        iss >> src >> mp;
        if (src == dev) return mp;
    }
    return "";
}

static const char* CONFIG_PATH = "/data/adb/modules/autounloop_perapp/config.conf";

static std::string read_config_via_companion(Api* api) {
    int fd = api->connectCompanion();
    if (fd < 0) return "";
    std::string out;
    char buf[1024];
    ssize_t n;
    while ((n = read(fd, buf, sizeof(buf))) > 0) out.append(buf, n);
    close(fd);
    return out;
}

class AutoUnLoopModule : public zygisk::ModuleBase {
public:
    void onLoad(Api* api, JNIEnv* env) override {
        this->api = api;
        this->env = env;
    }

    void preAppSpecialize(AppSpecializeArgs* args) override {
        if (!args || !args->nice_name) return;
        const char* pkg = env->GetStringUTFChars(args->nice_name, nullptr);
        if (!pkg) return;
        std::string pkg_str(pkg);
        env->ReleaseStringUTFChars(args->nice_name, pkg);

        std::string cfg_text = read_config_via_companion(api);
        Config cfg = parse_config(cfg_text);
        if (!cfg.enable) return;

        bool target = false;
        for (auto& p : cfg.packages) {
            if (p == pkg_str) { target = true; break; }
        }
        if (!target) return;

        if (unshare(CLONE_NEWNS) != 0) {
            LOGD("unshare failed for %s: %s", pkg_str.c_str(), strerror(errno));
            return;
        }
        mount(nullptr, "/", nullptr, MS_REC | MS_PRIVATE, nullptr);

        std::string mp = find_mount_point(cfg.loopdev);
        if (!mp.empty()) {
            if (umount2(mp.c_str(), MNT_DETACH) == 0)
                LOGD("umounted %s (%s) for %s", mp.c_str(), cfg.loopdev.c_str(), pkg_str.c_str());
            else
                LOGD("umount %s failed: %s", mp.c_str(), strerror(errno));
        } else {
            LOGD("no mount point for %s for %s", cfg.loopdev.c_str(), pkg_str.c_str());
        }
    }

private:
    Api* api = nullptr;
    JNIEnv* env = nullptr;
};

REGISTER_ZYGISK_MODULE(AutoUnLoopModule)

static void companion_entry(int fd) {
    std::ifstream f(CONFIG_PATH);
    std::string content;
    if (f) {
        std::stringstream ss;
        ss << f.rdbuf();
        content = ss.str();
    }
    write(fd, content.data(), content.size());
    close(fd);
}

REGISTER_ZYGISK_COMPANION(companion_entry)
