#include "server.hpp"
#include "log.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <random>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

namespace tft {

static constexpr const char* kRemoteServerPath = "/data/local/tmp/tftlinux-scrcpy-server.jar";

static int connect_tcp_localhost(int port) {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (::connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
        ::close(fd);
        return -1;
    }
    return fd;
}

bool ScrcpyServerSession::recv_all(int fd, uint8_t* dst, size_t len) {
    size_t got = 0;
    while (got < len) {
        ssize_t n = ::recv(fd, dst + got, len - got, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        got += static_cast<size_t>(n);
    }
    return true;
}

bool ScrcpyServerSession::send_all(int fd, const uint8_t* src, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = ::send(fd, src + sent, len - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

ScrcpyServerSession::ScrcpyServerSession(const AdbClient& adb) : adb_(adb) {}

ScrcpyServerSession::~ScrcpyServerSession() {
    stop();
}

static std::string make_random_scid() {
    std::random_device rd;
    uint32_t v = rd() & 0x7FFFFFFFu;
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%08x", v);
    return buf;
}

bool ScrcpyServerSession::start(const ServerLaunchOptions& opts, std::string* err_out) {
    stop();
    serial_ = opts.serial;
    scid_hex_ = make_random_scid();

    LOGI("server", "Pushing scrcpy-server (%s, v%s) to device %s...",
         opts.server_jar_path.c_str(), opts.server_version.c_str(), serial_.c_str());

    if (!adb_.push(serial_, opts.server_jar_path, kRemoteServerPath)) {
        if (err_out) *err_out = "Failed to push scrcpy-server to Android device";
        return false;
    }

    std::string sock_name = "localabstract:scrcpy_" + scid_hex_;
    local_port_ = adb_.forward_ephemeral(serial_, sock_name);
    if (local_port_ <= 0) {
        if (err_out) *err_out = "Failed to create adb forward tunnel";
        return false;
    }

    // Build exact scrcpy v5.1 server argument list
    std::vector<std::string> cmd = {
        adb_.path(), "-s", serial_, "shell",
        std::string("CLASSPATH=") + kRemoteServerPath,
        "app_process", "/", "com.genymobile.scrcpy.Server",
        opts.server_version,
        "scid=" + scid_hex_,
        "log_level=warn",
        "tunnel_forward=true",
        "video=true",
        "control=true",
        "clipboard_autosync=false",
        "cleanup=true",
        "power_on=true",
    };

    if (opts.video_codec != "h264") {
        cmd.push_back("video_codec=" + opts.video_codec);
    }
    if (opts.video_bitrate > 0) {
        cmd.push_back("video_bit_rate=" + std::to_string(opts.video_bitrate));
    }
    if (opts.max_fps > 0) {
        cmd.push_back("max_fps=" + std::to_string(opts.max_fps));
    }
    if (opts.low_latency_tune) {
        cmd.push_back("video_codec_options=priority:int=0,latency:int=1,max-bframes:int=0");
    }

    if (opts.virtual_display) {
        cmd.push_back("new_display=" + opts.virtual_spec);
        cmd.push_back("vd_name=TFT-Linux");
        cmd.push_back("vd_system_decorations=false");
        cmd.push_back("keep_active=true");
        if (opts.flex_display) {
            cmd.push_back("flex_display=true");
        }
    } else if (opts.max_size > 0) {
        cmd.push_back("max_size=" + std::to_string(opts.max_size));
    }

    if (opts.audio) {
        cmd.push_back("audio=true");
        if (opts.audio_codec != "opus") {
            cmd.push_back("audio_codec=" + opts.audio_codec);
        }
        if (opts.audio_source != "output") {
            cmd.push_back("audio_source=" + opts.audio_source);
        }
        if (opts.audio_dup) {
            cmd.push_back("audio_dup=true");
        }
    } else {
        cmd.push_back("audio=false");
    }

    if (opts.stay_awake) {
        cmd.push_back("stay_awake=true");
    }

    LOGD("server", "Spawning app_process scid=%s port=%d virtual=%s(%s)",
         scid_hex_.c_str(), local_port_,
         opts.virtual_display ? "yes" : "no", opts.virtual_spec.c_str());

    pid_t pid = ::fork();
    if (pid < 0) {
        if (err_out) *err_out = "fork() failed for scrcpy-server";
        adb_.remove_forward(serial_, local_port_);
        local_port_ = -1;
        return false;
    }
    if (pid == 0) {
        std::vector<char*> argv;
        argv.reserve(cmd.size() + 1);
        for (const auto& s : cmd) argv.push_back(const_cast<char*>(s.c_str()));
        argv.push_back(nullptr);
        ::execvp(argv[0], argv.data());
        ::_exit(127);
    }
    server_pid_ = pid;

    // Wait for server socket behind adb forward: read 1 dummy byte to verify server accepted
    int first_fd = -1;
    for (int attempt = 0; attempt < 100; ++attempt) {
        // Check if child exited early (e.g. unsupported option or version mismatch)
        int status = 0;
        pid_t w = ::waitpid(server_pid_, &status, WNOHANG);
        if (w == server_pid_) {
            server_pid_ = -1;
            if (err_out) *err_out = "scrcpy-server exited prematurely on device";
            stop();
            return false;
        }

        int fd = connect_tcp_localhost(local_port_);
        if (fd >= 0) {
            struct timeval tv{};
            tv.tv_sec = 0;
            tv.tv_usec = 250000; // 250ms
            ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

            uint8_t dummy = 0;
            ssize_t r = ::recv(fd, &dummy, 1, 0);
            if (r == 1) {
                // Clear timeout for streaming
                tv.tv_sec = 0;
                tv.tv_usec = 0;
                ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
                first_fd = fd;
                break;
            }
            ::close(fd);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
    }

    if (first_fd < 0) {
        if (err_out) *err_out = "Timed out waiting for scrcpy-server handshake";
        stop();
        return false;
    }
    video_fd_ = first_fd;

    if (opts.audio) {
        audio_fd_ = connect_tcp_localhost(local_port_);
        if (audio_fd_ < 0) {
            if (err_out) *err_out = "Failed to connect audio socket to scrcpy-server";
            stop();
            return false;
        }
    }

    control_fd_ = connect_tcp_localhost(local_port_);
    if (control_fd_ < 0) {
        if (err_out) *err_out = "Failed to connect control socket to scrcpy-server";
        stop();
        return false;
    }

    // Critical for <1ms TFT hotkey latency: disable Nagle's algorithm!
    int one = 1;
    ::setsockopt(control_fd_, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));

    // Tunnel forward is no longer needed once sockets are accepted
    adb_.remove_forward(serial_, local_port_);
    local_port_ = -1;

    // Read 64-byte device name on the first (video) socket
    uint8_t name_buf[proto::kDeviceNameFieldLen] = {};
    if (!recv_all(video_fd_, name_buf, sizeof(name_buf))) {
        if (err_out) *err_out = "Failed to read device metadata from scrcpy-server";
        stop();
        return false;
    }
    name_buf[sizeof(name_buf) - 1] = '\0';
    device_name_ = reinterpret_cast<const char*>(name_buf);

    running_.store(true);
    drain_thread_ = std::thread(&ScrcpyServerSession::drain_device_msgs_loop, this);

    LOGI("server", "Connected to '%s' (scid=%s, mode=%s)",
         device_name_.c_str(), scid_hex_.c_str(),
         opts.virtual_display ? ("virtual " + opts.virtual_spec).c_str() : "mirror");
    return true;
}

void ScrcpyServerSession::stop() {
    running_.store(false);

    auto close_fd = [](int& fd) {
        if (fd >= 0) {
            ::shutdown(fd, SHUT_RDWR);
            ::close(fd);
            fd = -1;
        }
    };

    close_fd(video_fd_);
    close_fd(audio_fd_);
    close_fd(control_fd_);

    if (drain_thread_.joinable()) {
        drain_thread_.join();
    }

    if (local_port_ > 0 && !serial_.empty()) {
        adb_.remove_forward(serial_, local_port_);
        local_port_ = -1;
    }

    if (server_pid_ > 0) {
        ::kill(server_pid_, SIGTERM);
        for (int i = 0; i < 20; ++i) {
            int st = 0;
            if (::waitpid(server_pid_, &st, WNOHANG) == server_pid_) {
                server_pid_ = -1;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        if (server_pid_ > 0) {
            ::kill(server_pid_, SIGKILL);
            int st = 0;
            ::waitpid(server_pid_, &st, 0);
            server_pid_ = -1;
        }
    }
}

void ScrcpyServerSession::drain_device_msgs_loop() {
    std::vector<uint8_t> buf;
    buf.reserve(4096);
    uint8_t tmp[2048];
    while (running_.load() && control_fd_ >= 0) {
        ssize_t n = ::recv(control_fd_, tmp, sizeof(tmp), 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n == 0) break;
        buf.insert(buf.end(), tmp, tmp + n);

        size_t offset = 0;
        while (offset < buf.size()) {
            proto::DeviceMsgType type{};
            ssize_t consumed = proto::parse_device_msg_size(buf.data() + offset, buf.size() - offset, &type);
            if (consumed <= 0) break;
            offset += static_cast<size_t>(consumed);
        }
        if (offset > 0) {
            buf.erase(buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(offset));
        }
        if (buf.size() > 512 * 1024) {
            buf.clear();
        }
    }
}

bool ScrcpyServerSession::send_raw(const uint8_t* data, size_t len) {
    if (!running_.load() || control_fd_ < 0) return false;
    std::lock_guard<std::mutex> lk(send_mu_);
    if (control_fd_ < 0) return false;
    return send_all(control_fd_, data, len);
}

bool ScrcpyServerSession::send_touch(
    proto::MotionAction action,
    uint64_t pointer_id,
    int32_t x,
    int32_t y,
    uint16_t screen_w,
    uint16_t screen_h,
    float pressure,
    uint32_t action_button,
    uint32_t buttons
) {
    auto pkt = proto::serialize_touch(action, pointer_id, x, y, screen_w, screen_h,
                                      pressure, action_button, buttons);
    return send_raw(pkt.data(), pkt.size());
}

bool ScrcpyServerSession::send_keycode(
    proto::KeyAction action,
    uint32_t android_keycode,
    uint32_t repeat,
    uint32_t metastate
) {
    auto pkt = proto::serialize_keycode(action, android_keycode, repeat, metastate);
    return send_raw(pkt.data(), pkt.size());
}

bool ScrcpyServerSession::send_text(const std::string& utf8) {
    auto pkt = proto::serialize_text(utf8);
    return send_raw(pkt.data(), pkt.size());
}

bool ScrcpyServerSession::send_scroll(
    int32_t x, int32_t y, uint16_t screen_w, uint16_t screen_h,
    float hscroll, float vscroll
) {
    auto pkt = proto::serialize_scroll(x, y, screen_w, screen_h, hscroll, vscroll);
    return send_raw(pkt.data(), pkt.size());
}

bool ScrcpyServerSession::send_back_or_screen_on(proto::KeyAction action) {
    auto pkt = proto::serialize_back_or_screen_on(action);
    return send_raw(pkt.data(), pkt.size());
}

bool ScrcpyServerSession::send_set_display_power(bool on) {
    auto pkt = proto::serialize_set_display_power(on);
    return send_raw(pkt.data(), pkt.size());
}

bool ScrcpyServerSession::send_start_app(const std::string& package_name) {
    auto pkt = proto::serialize_start_app(package_name);
    return send_raw(pkt.data(), pkt.size());
}

bool ScrcpyServerSession::send_resize_display(uint16_t width, uint16_t height) {
    auto pkt = proto::serialize_resize_display(width, height);
    return send_raw(pkt.data(), pkt.size());
}

} // namespace tft
