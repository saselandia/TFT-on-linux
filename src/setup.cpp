#include "setup.hpp"

#include "adb.hpp"
#include "log.hpp"
#include "profile.hpp"
#include "protocol.hpp"

extern "C" {
#include <libavutil/hwcontext.h>
}

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

namespace fs = std::filesystem;

namespace tft {

namespace {

constexpr const char* kScrcpyReleaseTag = "v5.1";
constexpr const char* kScrcpyVersion    = "5.1";
constexpr const char* kReleaseBaseUrl   = "https://github.com/Genymobile/scrcpy/releases/download/v5.1/";

bool download_file(const std::string& url, const fs::path& dest) {
    LOGI("setup", "Downloading %s ...", url.c_str());
    auto r = run_process({
        "curl", "-fSL", "--retry", "3", "--connect-timeout", "15",
        "-o", dest.string(), url
    });
    if (r.exit_code != 0) {
        LOGE("setup", "Download failed (%s): %s", url.c_str(), r.stderr_str.c_str());
        return false;
    }
    return true;
}

bool verify_sha256_against_sums(const fs::path& file_path, const std::string& expected_name,
                                const fs::path& sums_file) {
    std::ifstream f(sums_file);
    if (!f) return false;
    std::string expected_hash;
    std::string line;
    while (std::getline(f, line)) {
        std::istringstream ls(line);
        std::string hash, name;
        if (ls >> hash >> name) {
            if (name == expected_name || name == ("*" + expected_name)) {
                expected_hash = hash;
                break;
            }
        }
    }
    if (expected_hash.empty()) {
        LOGE("setup", "Could not find checksum for %s in SHA256SUMS.txt", expected_name.c_str());
        return false;
    }
    auto r = run_process({"sha256sum", file_path.string()});
    if (r.exit_code != 0) {
        LOGE("setup", "sha256sum failed: %s", r.stderr_str.c_str());
        return false;
    }
    std::istringstream out(r.stdout_str);
    std::string actual_hash;
    out >> actual_hash;
    if (actual_hash != expected_hash) {
        LOGE("setup", "SHA-256 mismatch for %s!\n  Expected: %s\n  Actual:   %s",
             expected_name.c_str(), expected_hash.c_str(), actual_hash.c_str());
        return false;
    }
    LOGI("setup", "SHA-256 verified OK: %s", expected_name.c_str());
    return true;
}

void print_check(const char* status, const char* color, const char* label, const std::string& detail) {
    bool tty = isatty(STDOUT_FILENO) != 0;
    if (tty) {
        std::printf("  %s[%s]\033[0m %-22s %s\n", color, status, label, detail.c_str());
    } else {
        std::printf("  [%s] %-22s %s\n", status, label, detail.c_str());
    }
}

} // namespace

int run_setup(const AppConfig& cfg) {
    std::error_code ec;
    fs::path rt(runtime_dir());
    fs::create_directories(rt, ec);
    if (ec) {
        LOGE("setup", "Cannot create runtime dir %s: %s", rt.c_str(), ec.message().c_str());
        return 1;
    }

    bool need_adb = cfg.setup_include_adb || find_adb_executable(cfg.adb_path).empty();
    fs::path server_dst = rt / "scrcpy-server";
    fs::path adb_dst = rt / "adb";
    fs::path ver_dst = rt / "scrcpy-server.version";

    if (!cfg.setup_force && fs::is_regular_file(server_dst, ec) && (!need_adb || fs::is_regular_file(adb_dst, ec))) {
        LOGI("setup", "Runtime already installed in %s (use --force to re-download).", rt.c_str());
        return 0;
    }

    fs::path tmp_dir = rt / ".tmp-download";
    fs::remove_all(tmp_dir, ec);
    fs::create_directories(tmp_dir, ec);

    fs::path sums_path = tmp_dir / "SHA256SUMS.txt";
    if (!download_file(std::string(kReleaseBaseUrl) + "SHA256SUMS.txt", sums_path)) {
        fs::remove_all(tmp_dir, ec);
        return 1;
    }

    if (need_adb) {
        std::string bundle_name = std::string("scrcpy-linux-x86_64-") + kScrcpyReleaseTag + ".tar.gz";
        fs::path bundle_path = tmp_dir / bundle_name;
        if (!download_file(std::string(kReleaseBaseUrl) + bundle_name, bundle_path)) {
            fs::remove_all(tmp_dir, ec);
            return 1;
        }
        if (!verify_sha256_against_sums(bundle_path, bundle_name, sums_path)) {
            fs::remove_all(tmp_dir, ec);
            return 1;
        }

        LOGI("setup", "Extracting official adb and scrcpy-server from %s...", bundle_name.c_str());
        auto tar_r = run_process({"tar", "-xzf", bundle_path.string(), "-C", tmp_dir.string()});
        if (tar_r.exit_code != 0) {
            LOGE("setup", "tar extraction failed: %s", tar_r.stderr_str.c_str());
            fs::remove_all(tmp_dir, ec);
            return 1;
        }

        fs::path extracted_dir = tmp_dir / (std::string("scrcpy-linux-x86_64-") + kScrcpyReleaseTag);
        fs::path extracted_srv = extracted_dir / "scrcpy-server";
        fs::path extracted_adb = extracted_dir / "adb";
        if (!fs::is_regular_file(extracted_srv, ec) || !fs::is_regular_file(extracted_adb, ec)) {
            LOGE("setup", "Expected adb and scrcpy-server inside extracted bundle");
            fs::remove_all(tmp_dir, ec);
            return 1;
        }
        fs::copy_file(extracted_srv, server_dst, fs::copy_options::overwrite_existing, ec);
        fs::copy_file(extracted_adb, adb_dst, fs::copy_options::overwrite_existing, ec);
        fs::permissions(adb_dst,
                        fs::perms::owner_read | fs::perms::owner_write | fs::perms::owner_exec |
                        fs::perms::group_read | fs::perms::group_exec |
                        fs::perms::others_read | fs::perms::others_exec, ec);
        LOGI("setup", "Installed official adb -> %s", adb_dst.c_str());
        LOGI("setup", "Installed scrcpy-server v%s -> %s", kScrcpyVersion, server_dst.c_str());
    } else {
        std::string srv_name = std::string("scrcpy-server-") + kScrcpyReleaseTag;
        fs::path srv_tmp = tmp_dir / srv_name;
        if (!download_file(std::string(kReleaseBaseUrl) + srv_name, srv_tmp)) {
            fs::remove_all(tmp_dir, ec);
            return 1;
        }
        if (!verify_sha256_against_sums(srv_tmp, srv_name, sums_path)) {
            fs::remove_all(tmp_dir, ec);
            return 1;
        }
        fs::copy_file(srv_tmp, server_dst, fs::copy_options::overwrite_existing, ec);
        LOGI("setup", "Installed scrcpy-server v%s -> %s", kScrcpyVersion, server_dst.c_str());
    }

    {
        std::ofstream vf(ver_dst, std::ios::trunc);
        vf << kScrcpyVersion << "\n";
    }
    fs::remove_all(tmp_dir, ec);

    std::printf("\nSetup complete! Next steps:\n");
    std::printf("  1. Connect your Android phone via USB (USB Debugging ON, File Transfer mode).\n");
    std::printf("  2. Run: tft-linux doctor\n");
    std::printf("  3. Run: tft-linux play   (or 'tft-linux demo' to test offline right now!)\n");
    return 0;
}

int run_doctor(const AppConfig& cfg) {
    std::printf("TFTLinux Doctor — Environment & Device Check\n");
    std::printf("============================================\n");

    // 1. Display / Wayland / Hyprland
    const char* wl = std::getenv("WAYLAND_DISPLAY");
    const char* desk = std::getenv("XDG_CURRENT_DESKTOP");
    if (wl && *wl) {
        print_check("OK", "\033[32m", "Wayland Session",
                    std::string(wl) + " (Desktop: " + (desk ? desk : "unknown") + ")");
    } else {
        print_check("WARN", "\033[33m", "Wayland Session", "Not detected (will use X11/default SDL video driver)");
    }

    // 2. PipeWire Audio
    const char* xdg_rt = std::getenv("XDG_RUNTIME_DIR");
    std::error_code ec;
    if (xdg_rt && fs::exists(fs::path(xdg_rt) / "pipewire-0", ec)) {
        print_check("OK", "\033[32m", "PipeWire Audio", "Detected (will auto-select SDL_AUDIODRIVER=pipewire)");
    } else {
        print_check("INFO", "\033[36m", "PipeWire Audio", "Socket not found (will use default SDL audio driver)");
    }

    // 3. FFmpeg Hardware Decoders
    std::string hw_list;
    for (AVHWDeviceType t = av_hwdevice_iterate_types(AV_HWDEVICE_TYPE_NONE);
         t != AV_HWDEVICE_TYPE_NONE;
         t = av_hwdevice_iterate_types(t)) {
        if (!hw_list.empty()) hw_list += ", ";
        hw_list += av_hwdevice_get_type_name(t);
    }
    print_check(hw_list.empty() ? "WARN" : "OK", hw_list.empty() ? "\033[33m" : "\033[32m",
                "FFmpeg HWDec", hw_list.empty() ? "Software only" : hw_list);

    // 4. ADB executable
    std::string adb_bin = find_adb_executable(cfg.adb_path);
    if (!adb_bin.empty()) {
        auto vr = run_process({adb_bin, "--version"});
        std::string first_line = vr.stdout_str.substr(0, vr.stdout_str.find('\n'));
        print_check("OK", "\033[32m", "ADB Binary", adb_bin + " (" + first_line + ")");
    } else {
        print_check("MISS", "\033[31m", "ADB Binary",
                    "Not found! Run 'tft-linux setup --with-adb' or 'sudo emerge dev-util/android-tools'");
    }

    // 5. scrcpy-server jar
    std::string srv = find_scrcpy_server(cfg.server_path);
    if (!srv.empty()) {
        print_check("OK", "\033[32m", "scrcpy-server", srv + " (v" + detect_server_version(srv) + ")");
    } else {
        print_check("MISS", "\033[31m", "scrcpy-server", "Not found! Run 'tft-linux setup'");
    }

    // 6. udev rules check
    bool has_udev = fs::exists("/etc/udev/rules.d/51-android.rules", ec) ||
                    fs::exists("/etc/udev/rules.d/51-android-tft.rules", ec) ||
                    fs::exists("/usr/lib/udev/rules.d/51-android.rules", ec) ||
                    fs::exists("/lib/udev/rules.d/51-android.rules", ec);
    if (has_udev) {
        print_check("OK", "\033[32m", "Android udev rules", "Installed");
    } else if (const char* fp = std::getenv("FLATPAK_ID"); fp && *fp) {
        // The sandbox can't see the host's /etc, so we can't tell; explain how to install them
        print_check("INFO", "\033[36m", "Android udev rules",
                    std::string("If the phone isn't listed, run on the host: flatpak run --command=cat ") + fp +
                    " " + system_data_dir() + "/tft-linux/51-android-tft.rules"
                    " | sudo tee /etc/udev/rules.d/51-android-tft.rules && sudo udevadm control --reload-rules");
    } else {
        print_check("INFO", "\033[36m", "Android udev rules",
                    "Optional: copy packaging/51-android-tft.rules to /etc/udev/rules.d/ if phone isn't listed");
    }

    // 7. Connected Android Devices
    if (!adb_bin.empty()) {
        AdbClient adb(adb_bin);
        adb.start_server();
        auto devs = adb.list_devices();
        if (devs.empty()) {
            print_check("WAIT", "\033[33m", "Android Devices",
                        "None connected. Plug in USB with Debugging enabled, or run 'tft-linux wireless'");
        } else {
            for (const auto& d : devs) {
                std::string info = d.serial + " [" + d.state + "] " + d.model +
                                   (d.is_wireless ? " (Wi-Fi)" : " (USB)");
                if (d.state == "device") {
                    int sdk = adb.get_sdk_version(d.serial);
                    bool has_tft = adb.is_package_installed(d.serial, "com.riotgames.league.teamfighttactics");
                    bool has_pbe = adb.is_package_installed(d.serial, "com.riotgames.league.teamfighttactics.pbe");
                    info += " | SDK " + std::to_string(sdk);
                    info += (sdk >= 29 ? " (Virtual Display OK)" : " (Mirror only)");
                    info += (sdk >= 30 ? " (Audio OK)" : " (No Audio)");
                    info += has_tft ? " | TFT: installed" : " | TFT: NOT installed";
                    if (has_pbe) info += " (+PBE)";
                    print_check("OK", "\033[32m", "Device", info);
                } else {
                    print_check("WARN", "\033[33m", "Device",
                                info + " — unlock phone & accept USB Debugging prompt");
                }
            }
        }
    }

    // 8. Profiles
    auto profs = list_available_profiles();
    std::string p_str;
    for (size_t i = 0; i < profs.size(); ++i) {
        if (i) p_str += ", ";
        p_str += profs[i];
    }
    print_check("OK", "\033[32m", "Profiles", p_str + " (user dir: " + user_profiles_dir() + ")");
    return 0;
}

int run_wireless(const AppConfig& cfg) {
    std::string adb_bin = find_adb_executable(cfg.adb_path);
    if (adb_bin.empty()) {
        LOGE("wireless", "ADB not found. Run 'tft-linux setup --with-adb' first.");
        return 1;
    }

    AdbClient adb(adb_bin);
    adb.start_server();

    // Android 11+ wireless debugging pairing flow
    if (!cfg.pair_address.empty()) {
        if (cfg.pair_code.empty()) {
            LOGE("wireless", "Please pass --code <6-digit-code> alongside --pair IP:PORT");
            return 1;
        }
        std::string msg;
        if (adb.pair(cfg.pair_address, cfg.pair_code, &msg)) {
            LOGI("wireless", "%s", msg.c_str());
            std::printf("Now connect using the Wireless Debugging IP:port shown on phone:\n");
            std::printf("  %s connect <IP>:<CONNECT_PORT>\n", adb_bin.c_str());
            std::printf("  tft-linux play --wireless\n");
            return 0;
        }
        LOGE("wireless", "Pairing failed: %s", msg.c_str());
        return 1;
    }

    // Standard USB -> TCP/IP wireless setup
    auto dev = adb.pick_device(cfg.serial, false);
    if (!dev || dev->is_wireless) {
        LOGE("wireless", "Connect your Android phone over USB first (authorized), then re-run 'tft-linux wireless'.");
        LOGI("wireless", "Or for Android 11+ cableless pairing: tft-linux wireless --pair <IP>:<PAIR_PORT> --code <CODE>");
        return 1;
    }

    LOGI("wireless", "Switching USB device %s to TCP/IP on port %u...", dev->serial.c_str(), cfg.wireless_port);
    if (!adb.enable_tcpip(dev->serial, cfg.wireless_port)) {
        LOGE("wireless", "Failed to enable adb tcpip on %s", dev->serial.c_str());
        return 1;
    }

    std::string ip = adb.get_device_wifi_ip(dev->serial);
    if (ip.empty()) {
        LOGW("wireless", "Could not auto-detect phone Wi-Fi IP. Check Settings -> About -> IP address.");
        std::printf("Then run:\n  %s connect <PHONE_IP>:%u\n  tft-linux play --wireless\n",
                    adb_bin.c_str(), cfg.wireless_port);
        return 0;
    }

    std::string target = ip + ":" + std::to_string(cfg.wireless_port);
    std::string msg;
    if (adb.connect(target, &msg)) {
        LOGI("wireless", "Connected wirelessly to %s! You can unplug USB now.", target.c_str());
        std::printf("\nLaunch wirelessly with:\n  tft-linux play --wireless --codec h265 --bitrate 10M\n");
        return 0;
    }
    LOGE("wireless", "Connect to %s failed: %s", target.c_str(), msg.c_str());
    return 1;
}

int run_profiles_cmd(const AppConfig&) {
    std::printf("User calibration directory: %s\n\n", user_profiles_dir().c_str());
    std::printf("Available profiles:\n");
    for (const auto& name : list_available_profiles()) {
        std::string resolved = resolve_profile_path(name);
        std::printf("  - %-22s (%s)\n", name.c_str(),
                    resolved.empty() ? "built-in preset" : resolved.c_str());
    }
    std::printf("\nTip: Press F9 in-game (or in 'tft-linux demo') to visually calibrate and save.\n");
    return 0;
}

} // namespace tft
