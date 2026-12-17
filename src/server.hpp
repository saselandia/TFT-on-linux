#pragma once

#include "adb.hpp"
#include "cli.hpp"
#include "protocol.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <sys/types.h>
#include <thread>
#include <vector>

namespace tft {

// Abstract interface so TFT input engine & gesture runner work identically
// against a real scrcpy control socket, the offline demo arena, or unit tests.
class ControlSink {
public:
    virtual ~ControlSink() = default;
    virtual bool send_touch(
        proto::MotionAction action,
        uint64_t pointer_id,
        int32_t x,
        int32_t y,
        uint16_t screen_w,
        uint16_t screen_h,
        float pressure,
        uint32_t action_button = proto::kButtonNone,
        uint32_t buttons = proto::kButtonNone
    ) = 0;

    virtual bool send_keycode(
        proto::KeyAction action,
        uint32_t android_keycode,
        uint32_t repeat = 0,
        uint32_t metastate = 0
    ) = 0;

    virtual bool send_text(const std::string& utf8) = 0;

    virtual bool send_scroll(
        int32_t x, int32_t y, uint16_t screen_w, uint16_t screen_h,
        float hscroll, float vscroll
    ) = 0;

    virtual bool send_back_or_screen_on(proto::KeyAction action) = 0;
    virtual bool send_set_display_power(bool on) = 0;
    virtual bool send_start_app(const std::string& package_name) = 0;
    virtual bool send_resize_display(uint16_t width, uint16_t height) = 0;
};

struct ServerLaunchOptions {
    std::string serial;
    std::string server_jar_path;
    std::string server_version;
    bool virtual_display = true;
    std::string virtual_spec = "1920x1080/240";
    bool flex_display = false;
    std::string video_codec = "h264";
    uint32_t video_bitrate = 12'000'000;
    uint16_t max_size = 1920;
    uint16_t max_fps = 60;
    bool low_latency_tune = true;
    bool audio = true;
    std::string audio_codec = "opus";
    std::string audio_source = "output";
    bool audio_dup = false;
    bool stay_awake = true;
    bool screen_off = true;
};

class ScrcpyServerSession : public ControlSink {
public:
    explicit ScrcpyServerSession(const AdbClient& adb);
    ~ScrcpyServerSession() override;

    ScrcpyServerSession(const ScrcpyServerSession&) = delete;
    ScrcpyServerSession& operator=(const ScrcpyServerSession&) = delete;

    // Pushes server jar, establishes tunnel, starts app_process, connects sockets & reads device name.
    bool start(const ServerLaunchOptions& opts, std::string* err_out = nullptr);
    void stop();

    bool is_running() const { return running_.load(); }
    const std::string& device_name() const { return device_name_; }
    int video_fd() const { return video_fd_; }
    int audio_fd() const { return audio_fd_; }
    int control_fd() const { return control_fd_; }

    // ControlSink implementation (thread-safe via send_mu_)
    bool send_touch(
        proto::MotionAction action,
        uint64_t pointer_id,
        int32_t x,
        int32_t y,
        uint16_t screen_w,
        uint16_t screen_h,
        float pressure,
        uint32_t action_button = proto::kButtonNone,
        uint32_t buttons = proto::kButtonNone
    ) override;

    bool send_keycode(
        proto::KeyAction action,
        uint32_t android_keycode,
        uint32_t repeat = 0,
        uint32_t metastate = 0
    ) override;

    bool send_text(const std::string& utf8) override;
    bool send_scroll(int32_t x, int32_t y, uint16_t screen_w, uint16_t screen_h,
                     float hscroll, float vscroll) override;
    bool send_back_or_screen_on(proto::KeyAction action) override;
    bool send_set_display_power(bool on) override;
    bool send_start_app(const std::string& package_name) override;
    bool send_resize_display(uint16_t width, uint16_t height) override;

    // Socket helpers shared with video/audio demuxers
    static bool recv_all(int fd, uint8_t* dst, size_t len);
    static bool send_all(int fd, const uint8_t* src, size_t len);

private:
    bool send_raw(const uint8_t* data, size_t len);
    void drain_device_msgs_loop();

    const AdbClient& adb_;
    std::string serial_;
    std::string scid_hex_;
    int local_port_ = -1;
    pid_t server_pid_ = -1;

    int video_fd_ = -1;
    int audio_fd_ = -1;
    int control_fd_ = -1;
    std::string device_name_;

    std::atomic<bool> running_{false};
    std::mutex send_mu_;
    std::thread drain_thread_;
};

} // namespace tft
