#include <jni.h>
#include <unistd.h>
#include <fcntl.h>
#include <sched.h>
#include <sys/mount.h>
#include <android/log.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <vector>

#include "zygisk.hpp"

using zygisk::Api;
using zygisk::AppSpecializeArgs;

#define LOGD(...) __android_log_print(ANDROID_LOG_DEBUG, "AutoUnLoop", __VA_ARGS__)

static const char* CONFIG_PATH = "/data/adb/modules/autounloop_perapp/config.conf";

static std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

static std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= s.size()) {
        size_t pos = s.find(sep, start);
        std::string item = (pos == std::string::npos) ? s.substr(start) : s.substr(start, pos - start);
        item = trim(item);
        if (!item.empty()) out.push_back(item);
        if (pos == std::string::npos) break;
        start = pos + 1;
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
    size_t start = 0;
    while (start < text.size()) {
        size_t pos = text.find('\n', start);
        std::string line = (pos == std::string::npos) ? text.substr(start) : text.substr(start, pos - start);
        line = trim(line);
        start = (pos == std::string::npos) ? text.size() : pos + 1;
        if (line.empty() || line[0] == '#') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = trim(line.substr(0, eq));
        std::string v = trim(line.substr(eq + 1));
        if (k == "enable") cfg.enable = (v == "1");
        else if (k == "packages") cfg.packages = split(v, ',');
        else if (k == "loopdev") cfg.loopdev = v;
    }
    return cfg;
}

static std::string find_mount_point(const std::string& dev) {
    FILE* f = fopen("/proc/self/mounts", "r");
    if (!f) return "";
    char line[1024];
    std::string result;
    while (fgets(line, sizeof(line), f)) {
        char src[512], mp[512];
        if (sscanf(line, "%511s %511s", src, mp) == 2) {
            if (dev == src) {
                result = mp;
                break;
            }
        }
    }
    fclose(f);
    return result;
}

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
            LOGD("unshare failed for %s", pkg_str.c_str());
            return;
        }
        mount(nullptr, "/", nullptr, MS_REC | MS_PRIVATE, nullptr);

        std::string mp = find_mount_point(cfg.loopdev);
        if (!mp.empty()) {
            if (umount2(mp.c_str(), MNT_DETACH) == 0)
                LOGD("umounted %s for %s", mp.c_str(), pkg_str.c_str());
            else
                LOGD("umount %s failed", mp.c_str());
        } else {
            LOGD("no mount point for %s", cfg.loopdev.c_str());
        }
    }

private:
    Api* api = nullptr;
    JNIEnv* env = nullptr;
};

REGISTER_ZYGISK_MODULE(AutoUnLoopModule)

static void companion_entry(int fd) {
    FILE* f = fopen(CONFIG_PATH, "r");
    if (f) {
        char buf[1024];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
            write(fd, buf, n);
        }
        fclose(f);
    }
    close(fd);
}

REGISTER_ZYGISK_COMPANION(companion_entry)
