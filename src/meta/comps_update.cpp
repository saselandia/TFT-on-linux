#include "meta/comps_update.hpp"

#include "adb.hpp"
#include "log.hpp"
#include "meta/comps.hpp"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace tft {

namespace {

std::string file_name_of(const std::string& url) {
    std::string name = url.substr(url.find_last_of('/') + 1);
    if (auto q = name.find('?'); q != std::string::npos) name = name.substr(0, q);
    if (name.empty() || name.find("..") != std::string::npos || name.size() < 6 ||
        name.substr(name.size() - 5) != ".json") {
        return {};
    }
    return name;
}

} // namespace

std::string user_comps_dir() {
    const char* xdg = std::getenv("XDG_DATA_HOME");
    const char* home = std::getenv("HOME");
    fs::path base = (xdg && *xdg) ? fs::path(xdg) : fs::path(home ? home : ".") / ".local" / "share";
    return (base / "tft-linux" / "comps").string();
}

bool update_comps_from_url(const std::string& url, std::string* msg) {
    std::string name = file_name_of(url);
    if (name.empty() || url.rfind("https://", 0) != 0) {
        if (msg) *msg = "URL no válida (debe ser https://.../archivo.json): " + url;
        return false;
    }
    std::error_code ec;
    fs::create_directories(user_comps_dir(), ec);
    fs::path dest = fs::path(user_comps_dir()) / name;
    fs::path tmp = dest;
    tmp += ".part";
    auto r = run_process({"curl", "-fsSL", "--retry", "2", "--connect-timeout", "10", "--max-time", "30",
                          "-o", tmp.string(), url});
    if (r.exit_code != 0) {
        fs::remove(tmp, ec);
        if (msg) *msg = "No se pudo descargar " + url;
        return false;
    }
    std::ifstream in(tmp);
    std::stringstream ss;
    ss << in.rdbuf();
    std::vector<Comp> comps;
    std::string err;
    if (!parse_comps_json(ss.str(), comps, &err) || comps.empty()) {
        fs::remove(tmp, ec);
        if (msg) *msg = "El archivo descargado no es un JSON de comps válido: " + err;
        return false;
    }
    fs::rename(tmp, dest, ec);
    if (ec) {
        if (msg) *msg = "No se pudo guardar " + dest.string();
        return false;
    }
    if (msg) *msg = std::to_string(comps.size()) + " comps actualizadas en " + dest.string();
    return true;
}

bool comps_update_due(const std::string& url, double max_age_hours) {
    std::string name = file_name_of(url);
    if (name.empty()) return false;
    std::error_code ec;
    fs::path dest = fs::path(user_comps_dir()) / name;
    auto t = fs::last_write_time(dest, ec);
    if (ec) return true;
    auto age = fs::file_time_type::clock::now() - t;
    return std::chrono::duration<double, std::ratio<3600>>(age).count() > max_age_hours;
}

void maybe_update_comps_in_background(const std::string& url) {
    if (std::getenv("TFT_LINUX_NO_META_UPDATE") || !comps_update_due(url)) return;
    std::thread([url] {
        std::string msg;
        bool ok = update_comps_from_url(url, &msg);
        if (ok) LOGI("meta", "%s (se aplican en el próximo arranque)", msg.c_str());
        else LOGD("meta", "%s", msg.c_str());
    }).detach();
}

} // namespace tft
