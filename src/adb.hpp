#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace tft {

struct CmdResult {
    int exit_code = -1;
    std::string stdout_str;
    std::string stderr_str;
};

struct AdbDevice {
    std::string serial;
    std::string state; // "device", "unauthorized", "offline"
    std::string model;
    bool is_wireless = false;
};

// Safe fork+execvp runner (no shell expansion)
CmdResult run_process(const std::vector<std::string>& args);

// Paths under XDG (~/.local/share/tft-linux, ~/.config/tft-linux)
std::string xdg_data_dir();
std::string xdg_config_dir();
std::string runtime_dir();
// Install-time data dir of this build (e.g. /usr/share or /app/share in the Flatpak)
std::string system_data_dir();

// Discovery
std::string find_adb_executable(const std::string& override_path = {});
std::string find_scrcpy_server(const std::string& override_path = {});
std::string detect_server_version(const std::string& server_path);

class AdbClient {
public:
    explicit AdbClient(std::string adb_path);

    const std::string& path() const { return adb_path_; }

    CmdResult exec(const std::vector<std::string>& args) const;
    CmdResult exec_device(const std::string& serial, const std::vector<std::string>& args) const;

    bool start_server() const;
    std::vector<AdbDevice> list_devices() const;
    std::optional<AdbDevice> pick_device(const std::string& preferred_serial, bool prefer_wireless) const;

    int get_sdk_version(const std::string& serial) const;
    int get_current_user(const std::string& serial) const;
    std::string get_device_model(const std::string& serial) const;
    std::string get_device_wifi_ip(const std::string& serial) const;
    bool is_package_installed(const std::string& serial, const std::string& pkg) const;
    int find_display_id_by_name(const std::string& serial, const std::string& name) const;
    bool launch_app_for_user(const std::string& serial, const std::string& pkg, int user_id, int display_id) const;

    bool push(const std::string& serial, const std::string& local_path, const std::string& remote_path) const;
    int forward_ephemeral(const std::string& serial, const std::string& remote_socket) const;
    bool remove_forward(const std::string& serial, int local_port) const;

    // Wireless helpers
    bool enable_tcpip(const std::string& serial, uint16_t port) const;
    bool connect(const std::string& target, std::string* out_msg = nullptr) const;
    bool pair(const std::string& address, const std::string& code, std::string* out_msg = nullptr) const;

private:
    std::string adb_path_;
};

} // namespace tft
