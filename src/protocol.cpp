#include "protocol.hpp"

#include <algorithm>
#include <cstring>

namespace tft::proto {

void write_u16be(uint8_t* dst, uint16_t v) {
    dst[0] = static_cast<uint8_t>(v >> 8);
    dst[1] = static_cast<uint8_t>(v & 0xFF);
}

void write_u32be(uint8_t* dst, uint32_t v) {
    dst[0] = static_cast<uint8_t>((v >> 24) & 0xFF);
    dst[1] = static_cast<uint8_t>((v >> 16) & 0xFF);
    dst[2] = static_cast<uint8_t>((v >> 8) & 0xFF);
    dst[3] = static_cast<uint8_t>(v & 0xFF);
}

void write_u64be(uint8_t* dst, uint64_t v) {
    write_u32be(dst, static_cast<uint32_t>(v >> 32));
    write_u32be(dst + 4, static_cast<uint32_t>(v & 0xFFFFFFFFu));
}

uint16_t read_u16be(const uint8_t* src) {
    return static_cast<uint16_t>((static_cast<uint16_t>(src[0]) << 8) | src[1]);
}

uint32_t read_u32be(const uint8_t* src) {
    return (static_cast<uint32_t>(src[0]) << 24) |
           (static_cast<uint32_t>(src[1]) << 16) |
           (static_cast<uint32_t>(src[2]) << 8)  |
           static_cast<uint32_t>(src[3]);
}

uint64_t read_u64be(const uint8_t* src) {
    return (static_cast<uint64_t>(read_u32be(src)) << 32) | read_u32be(src + 4);
}

uint16_t float_to_u16fp(float f) {
    f = std::clamp(f, 0.0f, 1.0f);
    uint32_t u = static_cast<uint32_t>(f * 65536.0f);
    if (u > 0xFFFFu) u = 0xFFFFu;
    return static_cast<uint16_t>(u);
}

int16_t float_to_i16fp(float f) {
    f = std::clamp(f, -1.0f, 1.0f);
    int32_t i = static_cast<int32_t>(f * 32768.0f);
    if (i > 0x7FFF) i = 0x7FFF;
    if (i < -0x8000) i = -0x8000;
    return static_cast<int16_t>(i);
}

PacketHeader parse_packet_header(const uint8_t hdr[kPacketHeaderSize]) {
    PacketHeader out{};
    if ((hdr[0] & 0x80u) != 0) {
        out.is_session = true;
        out.client_resized = (hdr[3] & 0x01u) != 0;
        out.width = read_u32be(hdr + 4);
        out.height = read_u32be(hdr + 8);
    } else {
        out.is_session = false;
        uint64_t pts_flags = read_u64be(hdr);
        out.is_config = (pts_flags & kPacketFlagConfig) != 0;
        out.is_keyframe = (pts_flags & kPacketFlagKeyFrame) != 0;
        out.pts = static_cast<int64_t>(pts_flags & kPacketPtsMask);
        out.size = read_u32be(hdr + 8);
    }
    return out;
}

std::array<uint8_t, 32> serialize_touch(
    MotionAction action,
    uint64_t pointer_id,
    int32_t x,
    int32_t y,
    uint16_t screen_w,
    uint16_t screen_h,
    float pressure,
    uint32_t action_button,
    uint32_t buttons
) {
    std::array<uint8_t, 32> buf{};
    buf[0] = static_cast<uint8_t>(ControlMsgType::InjectTouchEvent);
    buf[1] = static_cast<uint8_t>(action);
    write_u64be(&buf[2], pointer_id);
    write_u32be(&buf[10], static_cast<uint32_t>(x));
    write_u32be(&buf[14], static_cast<uint32_t>(y));
    write_u16be(&buf[18], screen_w);
    write_u16be(&buf[20], screen_h);
    write_u16be(&buf[22], float_to_u16fp(pressure));
    write_u32be(&buf[24], action_button);
    write_u32be(&buf[28], buttons);
    return buf;
}

std::array<uint8_t, 14> serialize_keycode(
    KeyAction action,
    uint32_t android_keycode,
    uint32_t repeat,
    uint32_t metastate
) {
    std::array<uint8_t, 14> buf{};
    buf[0] = static_cast<uint8_t>(ControlMsgType::InjectKeycode);
    buf[1] = static_cast<uint8_t>(action);
    write_u32be(&buf[2], android_keycode);
    write_u32be(&buf[6], repeat);
    write_u32be(&buf[10], metastate);
    return buf;
}

static size_t utf8_truncate_len(const std::string& s, size_t max_len) {
    if (s.size() <= max_len) return s.size();
    size_t len = max_len;
    while (len > 0 && (static_cast<uint8_t>(s[len]) & 0xC0u) == 0x80u) {
        --len;
    }
    return len;
}

std::vector<uint8_t> serialize_text(const std::string& utf8) {
    constexpr size_t kMaxTextLen = 300;
    size_t len = utf8_truncate_len(utf8, kMaxTextLen);
    std::vector<uint8_t> buf(1 + 4 + len);
    buf[0] = static_cast<uint8_t>(ControlMsgType::InjectText);
    write_u32be(&buf[1], static_cast<uint32_t>(len));
    if (len > 0) {
        std::memcpy(&buf[5], utf8.data(), len);
    }
    return buf;
}

std::array<uint8_t, 21> serialize_scroll(
    int32_t x,
    int32_t y,
    uint16_t screen_w,
    uint16_t screen_h,
    float hscroll,
    float vscroll,
    uint32_t buttons
) {
    std::array<uint8_t, 21> buf{};
    buf[0] = static_cast<uint8_t>(ControlMsgType::InjectScrollEvent);
    write_u32be(&buf[1], static_cast<uint32_t>(x));
    write_u32be(&buf[5], static_cast<uint32_t>(y));
    write_u16be(&buf[9], screen_w);
    write_u16be(&buf[11], screen_h);
    write_u16be(&buf[13], static_cast<uint16_t>(float_to_i16fp(hscroll / 16.0f)));
    write_u16be(&buf[15], static_cast<uint16_t>(float_to_i16fp(vscroll / 16.0f)));
    write_u32be(&buf[17], buttons);
    return buf;
}

std::array<uint8_t, 2> serialize_back_or_screen_on(KeyAction action) {
    return {
        static_cast<uint8_t>(ControlMsgType::BackOrScreenOn),
        static_cast<uint8_t>(action),
    };
}

std::array<uint8_t, 2> serialize_set_display_power(bool on) {
    return {
        static_cast<uint8_t>(ControlMsgType::SetDisplayPower),
        static_cast<uint8_t>(on ? 1 : 0),
    };
}

std::vector<uint8_t> serialize_start_app(const std::string& app_name) {
    size_t len = utf8_truncate_len(app_name, 255);
    std::vector<uint8_t> buf(1 + 1 + len);
    buf[0] = static_cast<uint8_t>(ControlMsgType::StartApp);
    buf[1] = static_cast<uint8_t>(len);
    if (len > 0) {
        std::memcpy(&buf[2], app_name.data(), len);
    }
    return buf;
}

std::array<uint8_t, 5> serialize_resize_display(uint16_t width, uint16_t height) {
    std::array<uint8_t, 5> buf{};
    buf[0] = static_cast<uint8_t>(ControlMsgType::ResizeDisplay);
    write_u16be(&buf[1], width);
    write_u16be(&buf[3], height);
    return buf;
}

ssize_t parse_device_msg_size(const uint8_t* buf, size_t len, DeviceMsgType* out_type) {
    if (len == 0) return 0;
    uint8_t type = buf[0];
    if (out_type) *out_type = static_cast<DeviceMsgType>(type);
    switch (static_cast<DeviceMsgType>(type)) {
        case DeviceMsgType::Clipboard: {
            if (len < 5) return 0;
            uint32_t clen = read_u32be(buf + 1);
            if (clen > len - 5) return 0;
            return static_cast<ssize_t>(5 + clen);
        }
        case DeviceMsgType::AckClipboard: {
            if (len < 9) return 0;
            return 9;
        }
        case DeviceMsgType::UhidOutput: {
            if (len < 5) return 0;
            uint16_t ulen = read_u16be(buf + 3);
            if (ulen > len - 5) return 0;
            return static_cast<ssize_t>(5 + ulen);
        }
        default:
            return -1;
    }
}

const char* codec_id_name(uint32_t codec_id) {
    switch (codec_id) {
        case kCodecH264: return "H.264";
        case kCodecH265: return "H.265";
        case kCodecAV1:  return "AV1";
        case kCodecVP8:  return "VP8";
        case kCodecVP9:  return "VP9";
        case kCodecOpus: return "Opus";
        case kCodecAAC:  return "AAC";
        case kCodecFLAC: return "FLAC";
        case kCodecRaw:  return "PCM";
        default:         return "Unknown";
    }
}

} // namespace tft::proto
