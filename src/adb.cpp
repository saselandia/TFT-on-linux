#include "adb.hpp"
#include "log.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <poll.h>
#include <regex>
#include <sstream>
#include <sys/wait.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace tft {

static std::string trim(const std::string& s) {
    size_t b = 0;
    while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    size_t e = s.size();
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

static bool is_executable_file(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec) && ::access(p.c_str(), X_OK) == 0;
}

static bool is_readable_file(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec) && ::access(p.c_str(), R_OK) == 0;
}

std::string xdg_data_dir() {
    if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) {
        return (fs::path(xdg) / "tft-linux").string();
    }
    const char* home = std::getenv("HOME");
    return (fs::path(home ? home : "/tmp") / ".local" / "share" / "tft-linux").string();
}

std::string xdg_config_dir() {
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) {
        return (fs::path(xdg) / "tft-linux").string();
    }
    const char* home = std::getenv("HOME");
    return (fs::path(home ? home : "/tmp") / ".config" / "tft-linux").string();
}

#ifndef TFT_DATADIR
#define TFT_DATADIR "/usr/share"
#endif

std::string system_data_dir() {
    return TFT_DATADIR;
}

std::string runtime_dir() {
    return (fs::path(xdg_data_dir()) / "runtime").string();
}

static std::string find_in_path(const std::string& name) {
    const char* path_env = std::getenv("PATH");
    if (!path_env) return {};
    std::stringstream ss(path_env);
    std::string dir;
    while (std::getline(ss, dir, ':')) {
        if (dir.empty()) continue;
        fs::path candidate = fs::path(dir) / name;
        if (is_executable_file(candidate)) {
            return candidate.string();
        }
    }
    return {};
}

std::string find_adb_executable(const std::string& override_path) {
    if (!override_path.empty() && is_executable_file(override_path)) {
        return override_path;
    }
    if (const char* env_adb = std::getenv("ADB"); env_adb && *env_adb && is_executable_file(env_adb)) {
        return env_adb;
    }
    if (std::string in_path = find_in_path("adb"); !in_path.empty()) {
        return in_path;
    }
    std::vector<fs::path> candidates = {
        fs::path(runtime_dir()) / "adb",
        fs::path(runtime_dir()) / "platform-tools" / "adb",
        "/usr/bin/adb",
        "/usr/local/bin/adb",
        "/opt/android-sdk/platform-tools/adb",
    };
    for (const auto& c : candidates) {
        if (is_executable_file(c)) return c.string();
    }
    return {};
}

std::string find_scrcpy_server(const std::string& override_path) {
    if (!override_path.empty() && is_readable_file(override_path)) {
        return override_path;
    }
    if (const char* env_srv = std::getenv("SCRCPY_SERVER_PATH"); env_srv && *env_srv && is_readable_file(env_srv)) {
        return env_srv;
    }
    std::vector<fs::path> candidates = {
        fs::path(runtime_dir()) / "scrcpy-server",
        fs::path(system_data_dir()) / "scrcpy" / "scrcpy-server",
        "/usr/share/scrcpy/scrcpy-server",
        "/usr/local/share/scrcpy/scrcpy-server",
    };
    for (const auto& c : candidates) {
        if (is_readable_file(c)) return c.string();
    }
    return {};
}

std::string detect_server_version(const std::string& server_path) {
    // 1. Check sidecar version file written by `tft-linux setup`
    fs::path ver_file = fs::path(server_path).parent_path() / "scrcpy-server.version";
    if (is_readable_file(ver_file)) {
        std::ifstream f(ver_file);
        std::string v;
        if (std::getline(f, v)) {
            v = trim(v);
            if (!v.empty()) return v;
        }
    }
    // 2. Check filename pattern scrcpy-server-vX.Y(.Z)
    std::string fname = fs::path(server_path).filename().string();
    std::smatch m;
    if (std::regex_search(fname, m, std::regex(R"(v([0-9]+\.[0-9]+(?:\.[0-9]+)?))"))) {
        return m[1].str();
    }
    // 3. If system scrcpy exists next to /usr/share/scrcpy/scrcpy-server, ask `scrcpy --version`
    if (std::string sys_scrcpy = find_in_path("scrcpy"); !sys_scrcpy.empty()) {
        auto r = run_process({sys_scrcpy, "--version"});
        if (r.exit_code == 0) {
            if (std::regex_search(r.stdout_str, m, std::regex(R"(scrcpy\s+([0-9]+\.[0-9]+(?:\.[0-9]+)?))"))) {
                return m[1].str();
            }
        }
    }
    return "5.1";
}

CmdResult run_process(const std::vector<std::string>& args) {
    CmdResult res;
    if (args.empty()) return res;

    int out_pipe[2] = {-1, -1};
    int err_pipe[2] = {-1, -1};
    if (::pipe(out_pipe) != 0) return res;
    if (::pipe(err_pipe) != 0) {
        ::close(out_pipe[0]);
        ::close(out_pipe[1]);
        return res;
    }

    pid_t pid = ::fork();
    if (pid < 0) {
        ::close(out_pipe[0]); ::close(out_pipe[1]);
        ::close(err_pipe[0]); ::close(err_pipe[1]);
        return res;
    }

    if (pid == 0) {
        ::dup2(out_pipe[1], STDOUT_FILENO);
        ::dup2(err_pipe[1], STDERR_FILENO);
        ::close(out_pipe[0]); ::close(out_pipe[1]);
        ::close(err_pipe[0]); ::close(err_pipe[1]);

        std::vector<char*> argv;
        argv.reserve(args.size() + 1);
        for (const auto& a : args) {
            argv.push_back(const_cast<char*>(a.c_str()));
        }
        argv.push_back(nullptr);
        ::execvp(argv[0], argv.data());
        ::_exit(127);
    }

    ::close(out_pipe[1]);
    ::close(err_pipe[1]);

    struct pollfd fds[2];
    fds[0].fd = out_pipe[0]; fds[0].events = POLLIN;
    fds[1].fd = err_pipe[0]; fds[1].events = POLLIN;
    int open_count = 2;
    char buf[4096];

    while (open_count > 0) {
        int pr = ::poll(fds, 2, 1000);
        if (pr < 0) {
            if (errno == EINTR) continue;
            break;
        }
        for (int i = 0; i < 2; ++i) {
            if (fds[i].fd < 0) continue;
            if (fds[i].revents & (POLLIN | POLLHUP | POLLERR)) {
                ssize_t n = ::read(fds[i].fd, buf, sizeof(buf));
                if (n > 0) {
                    if (i == 0) res.stdout_str.append(buf, static_cast<size_t>(n));
                    else res.stderr_str.append(buf, static_cast<size_t>(n));
                } else if (n == 0 || (n < 0 && errno != EINTR)) {
                    ::close(fds[i].fd);
                    fds[i].fd = -1;
                    open_count--;
                }
            }
        }
    }
    if (fds[0].fd >= 0) ::close(fds[0].fd);
    if (fds[1].fd >= 0) ::close(fds[1].fd);

    int status = 0;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    if (WIFEXITED(status)) {
        res.exit_code = WEXITSTATUS(status);
    } else {
        res.exit_code = -1;
    }
    return res;
}

AdbClient::AdbClient(std::string adb_path) : adb_path_(std::move(adb_path)) {}

CmdResult AdbClient::exec(const std::vector<std::string>& args) const {
    std::vector<std::string> full;
    full.reserve(args.size() + 1);
    full.push_back(adb_path_);
    full.insert(full.end(), args.begin(), args.end());
    return run_process(full);
}

CmdResult AdbClient::exec_device(const std::string& serial, const std::vector<std::string>& args) const {
    std::vector<std::string> full;
    full.reserve(args.size() + 3);
    full.push_back(adb_path_);
    full.push_back("-s");
    full.push_back(serial);
    full.insert(full.end(), args.begin(), args.end());
    return run_process(full);
}

bool AdbClient::start_server() const {
    auto r = exec({"start-server"});
    return r.exit_code == 0;
}

std::vector<AdbDevice> AdbClient::list_devices() const {
    std::vector<AdbDevice> out;
    auto r = exec({"devices", "-l"});
    if (r.exit_code != 0) return out;

    std::istringstream iss(r.stdout_str);
    std::string line;
    while (std::getline(iss, line)) {
        line = trim(line);
        if (line.empty() || line.rfind("List of devices", 0) == 0 || line[0] == '*') continue;
        std::istringstream ls(line);
        AdbDevice d;
        if (!(ls >> d.serial >> d.state)) continue;
        d.is_wireless = (d.serial.find(':') != std::string::npos);
        std::string tok;
        while (ls >> tok) {
            if (tok.rfind("model:", 0) == 0) {
                d.model = tok.substr(6);
            }
        }
        out.push_back(std::move(d));
    }
    return out;
}

std::optional<AdbDevice> AdbClient::pick_device(const std::string& preferred_serial, bool prefer_wireless) const {
    auto devs = list_devices();
    std::vector<AdbDevice> ready;
    for (const auto& d : devs) {
        if (d.state == "device") ready.push_back(d);
    }
    if (ready.empty()) return std::nullopt;

    if (!preferred_serial.empty()) {
        for (const auto& d : ready) {
            if (d.serial == preferred_serial) return d;
        }
        return std::nullopt;
    }

    for (const auto& d : ready) {
        if (prefer_wireless && d.is_wireless) return d;
        if (!prefer_wireless && !d.is_wireless) return d;
    }
    return ready.front();
}

int AdbClient::get_sdk_version(const std::string& serial) const {
    auto r = exec_device(serial, {"shell", "getprop", "ro.build.version.sdk"});
    if (r.exit_code != 0) return 0;
    return std::atoi(trim(r.stdout_str).c_str());
}

int AdbClient::get_current_user(const std::string& serial) const {
    auto r = exec_device(serial, {"shell", "am", "get-current-user"});
    if (r.exit_code != 0) return 0;
    std::string s = trim(r.stdout_str);
    return s.empty() ? 0 : std::atoi(s.c_str());
}

int AdbClient::find_display_id_by_name(const std::string& serial, const std::string& name) const {
    auto r = exec_device(serial, {"shell", "dumpsys", "display"});
    if (r.exit_code != 0) return -1;

    std::istringstream iss(r.stdout_str);
    std::string line;
    int last_logical_id = -1;
    std::smatch m;

    // 1. DisplayInfo{"TFT-Linux", displayId 6, ...}
    const std::regex re_info(R"re(DisplayInfo\{"([^"]+)",\s*displayId\s+(\d+))re");
    // 2. DisplayViewport{..., displayId=6, uniqueId='virtual:...,TFT-Linux,...'}
    const std::regex re_vp(R"re(displayId=(\d+),\s*uniqueId='[^']*')re");
    const std::regex re_mid(R"(^\s*mDisplayId=(\d+)\s*$)");

    while (std::getline(iss, line)) {
        if (std::regex_search(line, m, re_info) && m[1].str() == name) {
            int id = std::atoi(m[2].str().c_str());
            if (id > 0) return id;
        }
        if (line.find(name) != std::string::npos) {
            size_t pos = line.find(name);
            size_t vp_start = line.rfind("DisplayViewport{", pos);
            if (vp_start != std::string::npos) {
                std::string sub = line.substr(vp_start, pos - vp_start + name.size() + 16);
                if (std::regex_search(sub, m, re_vp)) {
                    int id = std::atoi(m[1].str().c_str());
                    if (id > 0) return id;
                }
            }
            if (line.find("mPrimaryDisplayDevice=" + name) != std::string::npos && last_logical_id > 0) {
                return last_logical_id;
            }
        }
        if (std::regex_match(line, m, re_mid)) {
            last_logical_id = std::atoi(m[1].str().c_str());
        }
    }
    return -1;
}

bool AdbClient::launch_app_for_user(const std::string& serial, const std::string& pkg,
                                    int user_id, int display_id) const {
    auto res = exec_device(serial, {
        "shell", "cmd", "package", "resolve-activity",
        "--user", std::to_string(user_id), "--brief", pkg
    });
    std::string component;
    if (res.exit_code == 0) {
        std::istringstream iss(res.stdout_str);
        std::string line;
        while (std::getline(iss, line)) {
            line = trim(line);
            if (line.find('/') != std::string::npos) {
                component = line;
            }
        }
    }
    std::vector<std::string> args = {
        "shell", "am", "start",
        "--user", std::to_string(user_id),
    };
    if (display_id >= 0) {
        args.push_back("--display");
        args.push_back(std::to_string(display_id));
        if (display_id > 0) {
            // Force WINDOWING_MODE_FULLSCREEN (1) so Android Desktop Mode never wraps TFT in a freeform window
            args.push_back("--windowingMode");
            args.push_back("1");
        }
    }
    if (!component.empty()) {
        args.push_back("-n");
        args.push_back(component);
    } else {
        args.push_back("-a");
        args.push_back("android.intent.action.MAIN");
        args.push_back("-c");
        args.push_back("android.intent.category.LAUNCHER");
        args.push_back(pkg);
    }
    auto r = exec_device(serial, args);
    return r.exit_code == 0 && r.stdout_str.find("Error:") == std::string::npos;
}

std::string AdbClient::get_device_model(const std::string& serial) const {
    auto r = exec_device(serial, {"shell", "getprop", "ro.product.model"});
    if (r.exit_code != 0) return {};
    return trim(r.stdout_str);
}

std::string AdbClient::get_device_wifi_ip(const std::string& serial) const {
    for (const char* iface : {"wlan0", "wlan1"}) {
        auto r = exec_device(serial, {"shell", "ip", "-f", "inet", "addr", "show", iface});
        if (r.exit_code == 0) {
            std::smatch m;
            if (std::regex_search(r.stdout_str, m, std::regex(R"(inet\s+([0-9]+\.[0-9]+\.[0-9]+\.[0-9]+)/)"))) {
                return m[1].str();
            }
        }
    }
    auto r = exec_device(serial, {"shell", "ip", "route"});
    if (r.exit_code == 0) {
        std::smatch m;
        if (std::regex_search(r.stdout_str, m, std::regex(R"(src\s+([0-9]+\.[0-9]+\.[0-9]+\.[0-9]+))"))) {
            return m[1].str();
        }
    }
    return {};
}

bool AdbClient::is_package_installed(const std::string& serial, const std::string& pkg) const {
    auto r = exec_device(serial, {"shell", "pm", "path", pkg});
    return r.exit_code == 0 && r.stdout_str.find("package:") != std::string::npos;
}

bool AdbClient::push(const std::string& serial, const std::string& local_path, const std::string& remote_path) const {
    auto r = exec_device(serial, {"push", local_path, remote_path});
    if (r.exit_code != 0) {
        LOGE("adb", "push failed: %s %s", trim(r.stdout_str).c_str(), trim(r.stderr_str).c_str());
        return false;
    }
    return true;
}

int AdbClient::forward_ephemeral(const std::string& serial, const std::string& remote_socket) const {
    auto r = exec_device(serial, {"forward", "tcp:0", remote_socket});
    if (r.exit_code != 0) {
        LOGE("adb", "forward failed: %s %s", trim(r.stdout_str).c_str(), trim(r.stderr_str).c_str());
        return -1;
    }
    int port = std::atoi(trim(r.stdout_str).c_str());
    return port > 0 ? port : -1;
}

bool AdbClient::remove_forward(const std::string& serial, int local_port) const {
    if (local_port <= 0) return true;
    auto r = exec_device(serial, {"forward", "--remove", "tcp:" + std::to_string(local_port)});
    return r.exit_code == 0;
}

bool AdbClient::enable_tcpip(const std::string& serial, uint16_t port) const {
    auto r = exec_device(serial, {"tcpip", std::to_string(port)});
    return r.exit_code == 0;
}

bool AdbClient::connect(const std::string& target, std::string* out_msg) const {
    auto r = exec({"connect", target});
    std::string msg = trim(r.stdout_str + " " + r.stderr_str);
    if (out_msg) *out_msg = msg;
    return r.exit_code == 0 && msg.find("connected to") != std::string::npos;
}

bool AdbClient::pair(const std::string& address, const std::string& code, std::string* out_msg) const {
    auto r = exec({"pair", address, code});
    std::string msg = trim(r.stdout_str + " " + r.stderr_str);
    if (out_msg) *out_msg = msg;
    return r.exit_code == 0 && msg.find("Successfully paired") != std::string::npos;
}

} // namespace tft
