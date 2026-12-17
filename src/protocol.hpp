#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace tft::proto {

// Exact scrcpy v5.1 wire protocol constants (verified against Genymobile/scrcpy v5.1)
constexpr const char* kDefaultServerVersion = "5.1";
constexpr size_t kDeviceNameFieldLen = 64;
constexpr size_t kPacketHeaderSize = 12;
constexpr uint32_t kMaxPacketSize = 64u * 1024u * 1024u;

constexpr uint64_t kPacketFlagConfig   = uint64_t{1} << 62;
constexpr uint64_t kPacketFlagKeyFrame = uint64_t{1} << 61;
constexpr uint64_t kPacketPtsMask      = kPacketFlagKeyFrame - 1;

// Codec IDs (big-endian ASCII)
constexpr uint32_t kCodecH264 = 0x68323634u; // "h264"
constexpr uint32_t kCodecH265 = 0x68323635u; // "h265"
constexpr uint32_t kCodecAV1  = 0x00617631u; // "av1"
constexpr uint32_t kCodecVP8  = 0x00767038u; // "vp8"
constexpr uint32_t kCodecVP9  = 0x00767039u; // "vp9"
constexpr uint32_t kCodecOpus = 0x6f707573u; // "opus"
constexpr uint32_t kCodecAAC  = 0x00616163u; // "aac"
constexpr uint32_t kCodecFLAC = 0x666c6163u; // "flac"
constexpr uint32_t kCodecRaw  = 0x00726177u; // "raw"

// Pointer IDs: keep left-mouse, right-click Tactician steering, and hotkey gestures
// on distinct pointer IDs so concurrent interactions never cancel each other!
constexpr uint64_t kPointerIdMouse        = static_cast<uint64_t>(-1);
constexpr uint64_t kPointerIdGenericFinger = static_cast<uint64_t>(-2);
constexpr uint64_t kPointerIdTftTap       = 0x7F7F0001ULL;
constexpr uint64_t kPointerIdTftDrag      = 0x7F7F0002ULL;
constexpr uint64_t kPointerIdTftRightClick = 0x7F7F0003ULL;

enum class ControlMsgType : uint8_t {
    InjectKeycode         = 0,
    InjectText            = 1,
    InjectTouchEvent      = 2,
    InjectScrollEvent     = 3,
    BackOrScreenOn        = 4,
    ExpandNotification    = 5,
    ExpandSettings        = 6,
    CollapsePanels        = 7,
    GetClipboard          = 8,
    SetClipboard          = 9,
    SetDisplayPower       = 10,
    RotateDevice          = 11,
    UhidCreate            = 12,
    UhidInput             = 13,
    UhidDestroy           = 14,
    OpenHardKbdSettings   = 15,
    StartApp              = 16,
    ResetVideo            = 17,
    CameraSetTorch        = 18,
    CameraZoomIn          = 19,
    CameraZoomOut         = 20,
    ResizeDisplay         = 21,
    ScanFile              = 22,
};

enum class MotionAction : uint8_t {
    Down   = 0,
    Up     = 1,
    Move   = 2,
    Cancel = 3,
};

enum class KeyAction : uint8_t {
    Down = 0,
    Up   = 1,
};

enum MotionButton : uint32_t {
    kButtonNone      = 0,
    kButtonPrimary   = 1u << 0,
    kButtonSecondary = 1u << 1,
    kButtonTertiary  = 1u << 2,
};

enum class DeviceMsgType : uint8_t {
    Clipboard    = 0,
    AckClipboard = 1,
    UhidOutput   = 2,
};

struct PacketHeader {
    bool is_session = false;
    // Session fields (valid when is_session == true)
    uint32_t width = 0;
    uint32_t height = 0;
    bool client_resized = false;
    // Media fields (valid when is_session == false)
    bool is_config = false;
    bool is_keyframe = false;
    int64_t pts = 0;
    uint32_t size = 0;
};

// Big-endian wire helpers
void write_u16be(uint8_t* dst, uint16_t v);
void write_u32be(uint8_t* dst, uint32_t v);
void write_u64be(uint8_t* dst, uint64_t v);
uint16_t read_u16be(const uint8_t* src);
uint32_t read_u32be(const uint8_t* src);
uint64_t read_u64be(const uint8_t* src);
uint16_t float_to_u16fp(float f);
int16_t float_to_i16fp(float f);

// Packet header parser (12 bytes)
PacketHeader parse_packet_header(const uint8_t hdr[kPacketHeaderSize]);

// Control message serializers
std::array<uint8_t, 32> serialize_touch(
    MotionAction action,
    uint64_t pointer_id,
    int32_t x,
    int32_t y,
    uint16_t screen_w,
    uint16_t screen_h,
    float pressure,
    uint32_t action_button = kButtonNone,
    uint32_t buttons = kButtonNone
);

std::array<uint8_t, 14> serialize_keycode(
    KeyAction action,
    uint32_t android_keycode,
    uint32_t repeat = 0,
    uint32_t metastate = 0
);

std::vector<uint8_t> serialize_text(const std::string& utf8);

std::array<uint8_t, 21> serialize_scroll(
    int32_t x,
    int32_t y,
    uint16_t screen_w,
    uint16_t screen_h,
    float hscroll,
    float vscroll,
    uint32_t buttons = kButtonNone
);

std::array<uint8_t, 2> serialize_back_or_screen_on(KeyAction action);
std::array<uint8_t, 2> serialize_set_display_power(bool on);
std::vector<uint8_t> serialize_start_app(const std::string& app_name);
std::array<uint8_t, 5> serialize_resize_display(uint16_t width, uint16_t height);

// Device-to-client message parser: returns bytes consumed (0 if incomplete, -1 on error)
ssize_t parse_device_msg_size(const uint8_t* buf, size_t len, DeviceMsgType* out_type = nullptr);

// Human-readable codec label
const char* codec_id_name(uint32_t codec_id);

} // namespace tft::proto
