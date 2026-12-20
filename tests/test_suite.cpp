#include "cli.hpp"
#include "demo_scene.hpp"
#include "gesture_runner.hpp"
#include "profile.hpp"
#include "meta/augments.hpp"
#include "meta/comps.hpp"
#include "meta/set_data.hpp"
#include "protocol.hpp"
#include "vision/fuzzy.hpp"
#include "vision/gray_image.hpp"
#include "vision/ocr.hpp"
#include "vision/shop_reader.hpp"
#include "overlay/meta_overlay.hpp"
#include "vision/game_phase.hpp"

#include <cairo/cairo.h>
#include <filesystem>
#include "server.hpp"
#include "tft_input.hpp"

#include <cmath>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

using namespace tft;

namespace {

int g_failures = 0;

#define EXPECT_TRUE(cond) do { \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond); \
        g_failures++; \
    } \
} while (0)

#define EXPECT_EQ(a, b) do { \
    auto _va = (a); auto _vb = (b); \
    if (!(_va == _vb)) { \
        std::fprintf(stderr, "FAIL [%s:%d]: %s != %s\n", __FILE__, __LINE__, #a, #b); \
        g_failures++; \
    } \
} while (0)

#define EXPECT_NEAR(a, b, eps) do { \
    double _da = static_cast<double>(a), _db = static_cast<double>(b); \
    if (std::fabs(_da - _db) > (eps)) { \
        std::fprintf(stderr, "FAIL [%s:%d]: |%.6f - %.6f| > %.6f\n", __FILE__, __LINE__, _da, _db, (eps)); \
        g_failures++; \
    } \
} while (0)

struct RecordedTouch {
    proto::MotionAction action;
    uint64_t pointer_id;
    int32_t x;
    int32_t y;
    uint16_t w;
    uint16_t h;
    float pressure;
};

class MockControlSink : public ControlSink {
public:
    std::vector<RecordedTouch> touches;
    std::vector<std::pair<proto::KeyAction, uint32_t>> keycodes;
    std::vector<std::string> texts;
    int back_events = 0;
    int power_events = 0;

    bool send_touch(proto::MotionAction action, uint64_t pointer_id,
                    int32_t x, int32_t y, uint16_t screen_w, uint16_t screen_h,
                    float pressure, uint32_t, uint32_t) override {
        touches.push_back({action, pointer_id, x, y, screen_w, screen_h, pressure});
        return true;
    }
    bool send_keycode(proto::KeyAction action, uint32_t android_keycode, uint32_t, uint32_t) override {
        keycodes.push_back({action, android_keycode});
        return true;
    }
    bool send_text(const std::string& utf8) override {
        texts.push_back(utf8);
        return true;
    }
    bool send_scroll(int32_t, int32_t, uint16_t, uint16_t, float, float) override { return true; }
    bool send_back_or_screen_on(proto::KeyAction) override { back_events++; return true; }
    bool send_set_display_power(bool) override { power_events++; return true; }
    bool send_start_app(const std::string&) override { return true; }
    bool send_resize_display(uint16_t, uint16_t) override { return true; }
};

void test_protocol_wire_format() {
    // 1. Touch packet byte-exact verification against Genymobile/scrcpy v5.1
    auto t = proto::serialize_touch(proto::MotionAction::Down, proto::kPointerIdTftTap,
                                    960, 540, 1920, 1080, 1.0f,
                                    proto::kButtonPrimary, proto::kButtonPrimary);
    EXPECT_EQ(t.size(), 32u);
    EXPECT_EQ(t[0], static_cast<uint8_t>(proto::ControlMsgType::InjectTouchEvent));
    EXPECT_EQ(t[1], static_cast<uint8_t>(proto::MotionAction::Down));
    EXPECT_EQ(proto::read_u64be(&t[2]), proto::kPointerIdTftTap);
    EXPECT_EQ(proto::read_u32be(&t[10]), 960u);
    EXPECT_EQ(proto::read_u32be(&t[14]), 540u);
    EXPECT_EQ(proto::read_u16be(&t[18]), 1920u);
    EXPECT_EQ(proto::read_u16be(&t[20]), 1080u);
    EXPECT_EQ(proto::read_u16be(&t[22]), 0xFFFFu);
    EXPECT_EQ(proto::read_u32be(&t[24]), proto::kButtonPrimary);
    EXPECT_EQ(proto::read_u32be(&t[28]), proto::kButtonPrimary);

    // 2. StartApp & ResizeDisplay
    auto app = proto::serialize_start_app("com.riotgames.league.teamfighttactics");
    EXPECT_EQ(app[0], static_cast<uint8_t>(proto::ControlMsgType::StartApp));
    EXPECT_EQ(app[1], 37u);
    EXPECT_EQ(app.size(), 39u);

    auto rsz = proto::serialize_resize_display(2560, 1440);
    EXPECT_EQ(rsz[0], static_cast<uint8_t>(proto::ControlMsgType::ResizeDisplay));
    EXPECT_EQ(proto::read_u16be(&rsz[1]), 2560u);
    EXPECT_EQ(proto::read_u16be(&rsz[3]), 1440u);

    // 3. Session packet header vs media packet header
    uint8_t sess_hdr[12] = {};
    sess_hdr[0] = 0x80;
    sess_hdr[3] = 0x01; // client_resized
    proto::write_u32be(&sess_hdr[4], 2560);
    proto::write_u32be(&sess_hdr[8], 1440);
    auto sh = proto::parse_packet_header(sess_hdr);
    EXPECT_TRUE(sh.is_session);
    EXPECT_TRUE(sh.client_resized);
    EXPECT_EQ(sh.width, 2560u);
    EXPECT_EQ(sh.height, 1440u);

    uint8_t media_hdr[12] = {};
    uint64_t pts_flags = proto::kPacketFlagKeyFrame | 1234567ULL;
    proto::write_u64be(&media_hdr[0], pts_flags);
    proto::write_u32be(&media_hdr[8], 8192);
    auto mh = proto::parse_packet_header(media_hdr);
    EXPECT_TRUE(!mh.is_session);
    EXPECT_TRUE(!mh.is_config);
    EXPECT_TRUE(mh.is_keyframe);
    EXPECT_EQ(mh.pts, 1234567);
    EXPECT_EQ(mh.size, 8192u);

    // 4. Device message parser
    uint8_t clip_msg[9] = {0, 0, 0, 0, 4, 't', 'e', 's', 't'};
    proto::DeviceMsgType dtype{};
    EXPECT_EQ(proto::parse_device_msg_size(clip_msg, 4, &dtype), 0); // incomplete header
    EXPECT_EQ(proto::parse_device_msg_size(clip_msg, 7, &dtype), 0); // incomplete body
    EXPECT_EQ(proto::parse_device_msg_size(clip_msg, 9, &dtype), 9);
    EXPECT_EQ(dtype, proto::DeviceMsgType::Clipboard);
}

void test_cli_parser() {
    bool ok = false;
    EXPECT_EQ(parse_bitrate_string("12M", &ok), 12'000'000u);
    EXPECT_TRUE(ok);
    EXPECT_EQ(parse_bitrate_string("8500K", &ok), 8'500'000u);
    EXPECT_TRUE(ok);
    EXPECT_EQ(parse_bitrate_string("bad", &ok), 0u);
    EXPECT_TRUE(!ok);

    const char* argv[] = {
        "tft-linux", "play", "--1440p", "--pbe", "--codec", "h265",
        "--bitrate", "16M", "--fps", "120", "--hwdec", "cuda", "--audio-dup", "--screen-on"
    };
    auto r = parse_cli(static_cast<int>(sizeof(argv) / sizeof(argv[0])), const_cast<char**>(argv));
    EXPECT_TRUE(r.ok);
    EXPECT_EQ(r.config.command, Command::Play);
    EXPECT_TRUE(r.config.virtual_display);
    EXPECT_EQ(r.config.virtual_spec, std::string("2560x1440/320"));
    EXPECT_EQ(r.config.package_name, std::string("com.riotgames.league.teamfighttactics.pbe"));
    EXPECT_EQ(r.config.video_codec, std::string("h265"));
    EXPECT_EQ(r.config.video_bitrate, 16'000'000u);
    EXPECT_EQ(r.config.max_fps, 120u);
    EXPECT_EQ(r.config.hwdec, std::string("cuda"));
    EXPECT_TRUE(r.config.audio_dup);
    EXPECT_TRUE(!r.config.screen_off);
    {
        const char* argv_dpi[] = {"tft-linux", "play", "--dpi", "240", "--1440p"};
        auto r = parse_cli(5, const_cast<char**>(argv_dpi));
        EXPECT_TRUE(r.ok);
        EXPECT_EQ(r.config.virtual_spec, std::string("2560x1440/240"));
    }
    {
        const char* argv_c[] = {"tft-linux", "play", "--compact", "--fullscreen"};
        auto r = parse_cli(4, const_cast<char**>(argv_c));
        EXPECT_TRUE(r.ok);
        EXPECT_EQ(r.config.virtual_spec, std::string("1280x724/160"));
        EXPECT_EQ(r.config.profile_name, std::string("tft-mobile-compact"));
    }
}

void test_viewport_and_profile_json() {
    ViewportTransform vp;
    // 2560x1440 monitor displaying 1920x1080 -> exact 16:9 fill
    vp.recompute(2560, 1440, 1920, 1080);
    EXPECT_EQ(vp.dst_x, 0);
    EXPECT_EQ(vp.dst_y, 0);
    EXPECT_EQ(vp.dst_w, 2560);
    EXPECT_EQ(vp.dst_h, 1440);

    // 2560x1440 monitor displaying 2400x1080 (20:9 phone) -> top/bottom letterbox
    vp.recompute(2560, 1440, 2400, 1080);
    EXPECT_EQ(vp.dst_x, 0);
    EXPECT_EQ(vp.dst_w, 2560);
    EXPECT_EQ(vp.dst_h, 1152);
    EXPECT_EQ(vp.dst_y, 144);

    double nx = 0, ny = 0;
    EXPECT_TRUE(vp.window_to_norm(1280.0, 720.0, nx, ny));
    EXPECT_NEAR(nx, 0.5, 1e-4);
    EXPECT_NEAR(ny, 0.5, 1e-4);

    int32_t fx = 0, fy = 0;
    vp.norm_to_frame(0.5, 0.5, fx, fy);
    EXPECT_EQ(fx, 1200);
    EXPECT_EQ(fy, 540);

    // Profile JSON round-trip
    TftProfile orig = make_builtin_profile("tft-16x9-virtual");
    orig.points["reroll"].x = 0.1111;
    orig.points["reroll"].y = 0.8888;
    orig.bench_y_threshold = 0.6950;
    orig.right_click_moves_tactician = false;

    std::string json = serialize_profile_json(orig);
    TftProfile parsed;
    std::string err;
    EXPECT_TRUE(parse_profile_json(json, parsed, &err));
    EXPECT_EQ(parsed.name, orig.name);
    EXPECT_NEAR(parsed.points["reroll"].x, 0.1111, 1e-4);
    EXPECT_NEAR(parsed.points["reroll"].y, 0.8888, 1e-4);
    EXPECT_NEAR(parsed.bench_y_threshold, 0.6950, 1e-4);
    EXPECT_EQ(parsed.right_click_moves_tactician, false);
    EXPECT_EQ(parsed.scouts.size(), 8u);

    TftProfile bad;
    EXPECT_TRUE(!parse_profile_json("{ invalid json", bad, &err));
}

void test_tft_input_and_gestures() {
    MockControlSink sink;
    GestureRunner gestures(sink, false); // synchronous deterministic test mode
    TftProfile profile = make_builtin_profile("tft-16x9-virtual");
    TftInputEngine input(sink, gestures, profile);

    ViewportTransform vp;
    vp.recompute(1920, 1080, 1920, 1080);

    // 1. Reroll [D] -> exact DOWN + UP tap at reroll coords
    input.on_key(SDLK_d, 0, true, false, vp);
    EXPECT_EQ(sink.touches.size(), 2u);
    EXPECT_EQ(sink.touches[0].action, proto::MotionAction::Down);
    EXPECT_EQ(sink.touches[1].action, proto::MotionAction::Up);
    int32_t exp_x = 0, exp_y = 0;
    vp.norm_to_frame(profile.points["reroll"].x, profile.points["reroll"].y, exp_x, exp_y);
    EXPECT_EQ(sink.touches[0].x, exp_x);
    EXPECT_EQ(sink.touches[0].y, exp_y);

    // 2. Hover unit + [E] Sell -> smooth drag from cursor to sell_zone
    sink.touches.clear();
    input.on_mouse_motion(960.0, 540.0, vp);
    input.on_key(SDLK_e, 0, true, false, vp);
    // 1 DOWN + sell_drag_steps MOVEs + 1 UP
    EXPECT_EQ(sink.touches.size(), static_cast<size_t>(profile.sell_drag_steps + 2));
    EXPECT_EQ(sink.touches.front().action, proto::MotionAction::Down);
    EXPECT_EQ(sink.touches.front().pointer_id, proto::kPointerIdTftDrag);
    EXPECT_EQ(sink.touches.front().x, 960);
    EXPECT_EQ(sink.touches.front().y, 540);
    EXPECT_EQ(sink.touches.back().action, proto::MotionAction::Up);
    int32_t sell_x = 0, sell_y = 0;
    vp.norm_to_frame(profile.points["sell_zone"].x, profile.points["sell_zone"].y, sell_x, sell_y);
    EXPECT_EQ(sink.touches.back().x, sell_x);
    EXPECT_EQ(sink.touches.back().y, sell_y);

    // 3. Smart [W] Deploy (from Bench -> Board) & Bench (from Board -> Bench)
    sink.touches.clear();
    input.on_mouse_motion(960.0, 950.0, vp); // y=0.88 >= bench_y_threshold(0.80) -> Deploy to board
    input.on_key(SDLK_w, 0, true, false, vp);
    int32_t board_x = 0, board_y = 0;
    vp.norm_to_frame(profile.points["board_drop"].x, profile.points["board_drop"].y, board_x, board_y);
    EXPECT_EQ(sink.touches.back().x, board_x);
    EXPECT_EQ(sink.touches.back().y, board_y);

    sink.touches.clear();
    input.on_mouse_motion(960.0, 400.0, vp); // y=0.37 < 0.67 -> Return to bench
    input.on_key(SDLK_w, 0, true, false, vp);
    int32_t bench_x = 0, bench_y = 0;
    vp.norm_to_frame(profile.points["bench_drop"].x, profile.points["bench_drop"].y, bench_x, bench_y);
    EXPECT_EQ(sink.touches.back().x, bench_x);
    EXPECT_EQ(sink.touches.back().y, bench_y);

    // 4. Right-Click moves Tactician (does NOT send Android BACK), Alt+Right-Click DOES send BACK
    sink.touches.clear();
    input.on_mouse_button(SDL_BUTTON_RIGHT, true, 0, 600.0, 400.0, vp);
    input.on_mouse_button(SDL_BUTTON_RIGHT, false, 0, 600.0, 400.0, vp);
    EXPECT_EQ(sink.back_events, 0);
    EXPECT_EQ(sink.touches.size(), 2u);
    EXPECT_EQ(sink.touches[0].pointer_id, proto::kPointerIdTftRightClick);

    input.on_mouse_button(SDL_BUTTON_RIGHT, true, KMOD_ALT, 600.0, 400.0, vp);
    EXPECT_EQ(sink.back_events, 1);

    // 5. Scouting cycler Q / R and H Home
    EXPECT_EQ(input.scout_index(), 0);
    input.on_key(SDLK_r, 0, true, false, vp);
    EXPECT_EQ(input.scout_index(), 1);
    input.on_key(SDLK_q, 0, true, false, vp);
    EXPECT_EQ(input.scout_index(), 0);
    input.on_key(SDLK_q, 0, true, false, vp); // wrap backward 0 -> 7
    EXPECT_EQ(input.scout_index(), 7);
    input.on_key(SDLK_h, 0, true, false, vp); // reset home
    EXPECT_EQ(input.scout_index(), 0);

    // 6. Typing mode [F12] suppresses game taps and forwards text
    sink.touches.clear();
    input.on_key(SDLK_F12, 0, true, false, vp);
    EXPECT_EQ(input.mode(), InputMode::Typing);
    input.on_key(SDLK_d, 0, true, false, vp);
    EXPECT_EQ(sink.touches.size(), 0u);
    input.on_text_input("gg wp");
    EXPECT_EQ(sink.texts.size(), 1u);
    EXPECT_EQ(sink.texts[0], std::string("gg wp"));
    input.on_key(SDLK_F12, 0, true, false, vp);
    EXPECT_EQ(input.mode(), InputMode::Game);

    // 7. Calibration mode [F9] snap-to-cursor
    input.on_key(SDLK_F9, 0, true, false, vp);
    EXPECT_EQ(input.mode(), InputMode::Calibrating);
    input.on_mouse_motion(384.0, 864.0, vp); // nx=0.2, ny=0.8
    input.on_key(SDLK_d, 0, true, false, vp);
    EXPECT_NEAR(profile.points["reroll"].x, 0.2, 1e-3);
    EXPECT_NEAR(profile.points["reroll"].y, 0.8, 1e-3);
    EXPECT_TRUE(input.profile_dirty());
}

void test_demo_arena_integration() {
    TftProfile profile = make_builtin_profile("tft-16x9-virtual");
    DemoTftArena arena(profile, 1920, 1080);
    GestureRunner gestures(arena, false);
    TftInputEngine input(arena, gestures, profile);
    ViewportTransform vp;
    vp.recompute(1920, 1080, 1920, 1080);

    int initial_gold = arena.gold();
    int initial_units = arena.units_count();

    // Reroll costs 2g
    input.on_key(SDLK_d, 0, true, false, vp);
    EXPECT_EQ(arena.gold(), initial_gold - 2);

    // Buy XP costs 4g
    input.on_key(SDLK_f, 0, true, false, vp);
    EXPECT_EQ(arena.gold(), initial_gold - 6);

    // Hover Vi at (0.44, 0.44) and press E to sell (+3g, units - 1)
    input.on_mouse_motion(0.44 * 1920.0, 0.44 * 1080.0, vp);
    input.on_key(SDLK_e, 0, true, false, vp);
    EXPECT_EQ(arena.units_count(), initial_units - 1);
    EXPECT_EQ(arena.gold(), initial_gold - 6 + 3);

    // Scout opponent 2 via R and return via H
    input.on_key(SDLK_r, 0, true, false, vp);
    EXPECT_EQ(arena.active_board(), 1);
    input.on_key(SDLK_h, 0, true, false, vp);
    EXPECT_EQ(arena.active_board(), 0);
}

void test_fuzzy_matcher() {
    EXPECT_EQ(normalize_for_match("Nunu y Willump"), std::string("nunuywillump"));
    EXPECT_EQ(normalize_for_match("Kai'Sa"), std::string("kaisa"));
    EXPECT_EQ(normalize_for_match("Bastión ÁNIMA Ñ"), std::string("bastionaniman"));
    EXPECT_EQ(levenshtein("jhin", "jinx"), static_cast<size_t>(2));

    NameMatcher m;
    m.add(0, "Jhin");
    m.add(1, "Miss Fortune");
    m.add(2, "Zed");
    m.add(3, "Nunu y Willump");
    m.add(3, "Nunu & Willump");
    m.add(4, "Kai'Sa");
    EXPECT_EQ(m.match("@ Jhin 5").index, 0);            // stray coin glyph + cost digit
    EXPECT_EQ(m.match("Miss Forlune").index, 1);        // one OCR error
    EXPECT_EQ(m.match("Zed").index, 2);
    EXPECT_EQ(m.match("Zcd").index, -1);                // short names need exact hits
    EXPECT_EQ(m.match("Nunu y Wil1ump").index, 3);
    EXPECT_EQ(m.match("KaiSa").index, 4);
    EXPECT_EQ(m.match("~~ ..").index, -1);
    EXPECT_EQ(m.match("").index, -1);
}

void test_profile_regions() {
    TftProfile p = make_builtin_profile("tft-16x9-virtual");
    NormRect def = shop_name_rect(p, 0);
    EXPECT_TRUE(def.valid());
    const auto* s1 = p.find_point("shop_1");
    EXPECT_TRUE(def.x < s1->x && def.x + def.w > s1->x); // tap point inside the card
    EXPECT_TRUE(def.y > s1->y); // name strip below card centre
    // Derived defaults (profile without explicit regions) still follow shop_N
    TftProfile bare = make_builtin_profile("tft-16x9-virtual");
    bare.regions.clear();
    NormRect derived = shop_name_rect(bare, 2);
    EXPECT_NEAR(derived.x + derived.w * 0.5, bare.find_point("shop_3")->x, 1e-6);

    p.regions["shop_name_2"] = NormRect{0.30, 0.93, 0.10, 0.03};
    std::string js = serialize_profile_json(p);
    TftProfile back;
    EXPECT_TRUE(parse_profile_json(js, back));
    NormRect r = shop_name_rect(back, 1);
    EXPECT_NEAR(r.x, 0.30, 1e-4);
    EXPECT_NEAR(r.y, 0.93, 1e-4);
    EXPECT_NEAR(r.w, 0.10, 1e-4);
    EXPECT_NEAR(r.h, 0.03, 1e-4);
}

void test_set_data_and_comps() {
    const std::string raw = R"({
      "items": [
        {"apiName":"TFT_Item_InfinityEdge","name":"Filo infinito","composition":["TFT_Item_BFSword","TFT_Item_BFSword"],"icon":"assets/x/ie.tex"},
        {"apiName":"TFT_Item_Dup","name":"Filo infinito","composition":["a","b"],"icon":"assets/x/ie2.tex"},
        {"apiName":"TFT_Item_Placeholder","name":"tft_item_name_Foo","composition":["a","b"]},
        {"apiName":"TFT_Item_BFSword","name":"Espada","composition":[]}
      ],
      "setData": [
        {"mutator":"TFTSet17","number":17,"champions":[
          {"apiName":"TFT17_Jhin","name":"Jhin","cost":5,"traits":["Estrella oscura"],"tileIcon":"ASSETS/Characters/TFT17_Jhin/HUD/TFT17_Jhin_Square.tex"},
          {"apiName":"TFT17_MissFortune","name":"Miss Fortune","cost":3,"traits":["Conducto"]},
          {"apiName":"TFT17_MissFortune_Alt","name":"Miss Fortune","cost":3,"traits":["Conducto"]},
          {"apiName":"TFT17_Summon","name":"Invocación","cost":null,"traits":["X"]},
          {"apiName":"TFT17_Dummy","name":"Maniquí","cost":1,"traits":[]}
        ],"traits":[{"apiName":"TFT17_DarkStar","name":"Estrella oscura","icon":"a.tex","effects":[{"minUnits":2},{"minUnits":4},{"minUnits":25000}]}]},
        {"mutator":"TFTSet18","number":18,"champions":[
          {"apiName":"TFT10_Ahri","name":"Ahri","cost":4,"traits":["K/DA"]}
        ],"traits":[]}
      ]})";
    const std::string raw_en = R"({"items":[],"setData":[{"mutator":"TFTSet17","number":17,
      "champions":[{"apiName":"TFT17_Jhin","name":"Jhin"}],"traits":[{"apiName":"TFT17_DarkStar","name":"Dark Star"}]}]})";

    SetData set;
    std::string err;
    EXPECT_TRUE(build_set_from_cdragon(raw, &raw_en, "", "es_es", set, &err));
    EXPECT_EQ(set.set_mutator, std::string("TFTSet17")); // TFTSet18 is a Set 10 revival
    EXPECT_EQ(set.champions.size(), static_cast<size_t>(2));
    EXPECT_EQ(set.items.size(), static_cast<size_t>(1));
    int jhin = set.find_champion("jhin");
    EXPECT_TRUE(jhin >= 0);
    if (jhin >= 0) {
        EXPECT_EQ(set.champions[jhin].icon_url,
                  std::string("https://raw.communitydragon.org/latest/game/assets/characters/tft17_jhin/hud/tft17_jhin_square.png"));
    }
    int mf = set.find_champion("Miss Fortune");
    EXPECT_TRUE(mf >= 0);
    if (mf >= 0) EXPECT_EQ(set.champions[mf].api, std::string("TFT17_MissFortune"));
    EXPECT_EQ(set.find_trait("Dark Star"), set.find_trait("estrella OSCURA"));
    EXPECT_EQ(set.traits[0].breakpoints, (std::vector<int>{2, 4}));

    SetData round;
    EXPECT_TRUE(parse_set_json(serialize_set_json(set), round));
    EXPECT_EQ(round.champions.size(), set.champions.size());
    EXPECT_EQ(round.find_champion("TFT17_Jhin"), jhin);
    // Completed items keep their two components (hover tooltip), also after a set.json round trip
    EXPECT_EQ(set.components.size(), static_cast<size_t>(1));
    EXPECT_EQ(set.items[0].components, (std::vector<int>{0, 0}));
    EXPECT_EQ(round.components.size(), static_cast<size_t>(1));
    EXPECT_EQ(round.items[0].components, (std::vector<int>{0, 0}));
    if (!round.components.empty()) EXPECT_EQ(round.components[0].name, std::string("Espada"));

    std::vector<Comp> comps;
    EXPECT_TRUE(parse_comps_json(R"({"comps":[{"name":"Test","tier":"A","units":[
        {"name":"Jhin","carry":true,"items":["Filo infinito","Inventado"]},"Miss Fortune","Nadie"],
        "traits":[{"name":"Dark Star","count":4}]}]})", comps));
    resolve_comps(comps, set);
    EXPECT_EQ(comps.size(), static_cast<size_t>(1));
    if (!comps.empty()) {
        const Comp& c = comps[0];
        EXPECT_TRUE(c.wants(jhin) && c.is_carry(jhin));
        EXPECT_TRUE(c.wants(mf) && !c.is_carry(mf));
        EXPECT_EQ(c.units[2].champion, -1);
        EXPECT_EQ(c.units[0].item_ids, (std::vector<int>{0, -1}));
        EXPECT_TRUE(c.traits[0].trait >= 0);
    }
}


// Comp suggestions: owned units (carries double) decide, the shop and tier only break ties
void test_comp_suggestions() {
    auto unit = [](const char* n, int c, bool carry = false) {
        CompUnit u;
        u.name = n;
        u.champion = c;
        u.carry = carry;
        return u;
    };
    std::vector<Comp> comps(3);
    comps[0].name = "S sin nada"; comps[0].tier = "S";
    comps[0].units = {unit("A", 0, true), unit("B", 1)};
    comps[1].name = "B con carry"; comps[1].tier = "B";
    comps[1].units = {unit("C", 2, true), unit("D", 3), unit("E", 4)};
    comps[2].name = "A con dos"; comps[2].tier = "A";
    comps[2].units = {unit("D", 3), unit("E", 4), unit("F", 5)};
    std::array<ShopSlotReading, kShopSlots> shop{};
    std::map<int, int> owned;
    auto r = rank_comps(comps, owned, shop);
    EXPECT_EQ(r.size(), static_cast<size_t>(3));
    EXPECT_EQ(r[0].index, 0); // nothing bought: tier order
    owned[2] = 1;
    owned[3] = 1;
    shop[0].champion = 4;
    r = rank_comps(comps, owned, shop);
    EXPECT_EQ(r[0].index, 1); // carry C + D owned, E in shop
    EXPECT_EQ(r[0].have, 2);
    EXPECT_EQ(r[0].total, 3);
    EXPECT_TRUE(r[0].carry_owned);
    EXPECT_EQ(r[0].in_shop, 1);
    EXPECT_EQ(r[1].index, 2);
}

// End-to-end: demo arena renders real names on shop cards -> crop -> Tesseract -> fuzzy match
void test_shop_ocr_on_demo_frame() {
    OcrEngine ocr;
    std::string err;
    if (!ocr.init("spa+eng", {}, &err)) {
        std::printf("SKIP shop OCR test: %s\n", err.c_str());
        return;
    }
    const std::vector<std::pair<std::string, int>> pool = {
        {"Jhin", 5}, {"Miss Fortune", 3}, {"Nunu y Willump", 4}, {"Kai'Sa", 3}, {"Aurelion Sol", 4},
        {"Cho'Gath", 1}, {"Twisted Fate", 1}, {"Bel'Veth", 2}, {"LeBlanc", 4}, {"Rek'Sai", 1},
        {"Lissandra", 1}, {"Mordekaiser", 2}, {"Tahm Kench", 4}};
    SetData set;
    for (const auto& [name, cost] : pool) {
        SetChampion c;
        c.api = "T_" + name;
        c.name = name;
        c.name_en = name;
        c.cost = cost;
        set.champions.push_back(c);
    }
    NameMatcher matcher = build_champion_matcher(set);
    TftProfile profile = make_builtin_profile("tft-16x9-virtual");
    DemoTftArena arena(profile, 1920, 1080);
    arena.set_champion_pool(pool);

    int ok = 0, total = 0;
    for (int roll = 0; roll < 3; ++roll) {
        DecodedFrame frame;
        arena.render_frame(frame, 0.016);
        auto names = arena.shop_names();
        for (int i = 0; i < kShopSlots && i < static_cast<int>(names.size()); ++i) {
            ShopSlotReading r = read_shop_slot(ocr, matcher, extract_gray(frame, shop_name_rect(profile, i)));
            ++total;
            if (r.champion >= 0 && set.champions[r.champion].name == names[i]) ++ok;
            else std::fprintf(stderr, "  OCR miss slot %d: '%s' read as '%s'\n", i + 1, names[i].c_str(), r.raw.c_str());
        }
        GestureRunner g(arena, false);
        TftInputEngine in(arena, g, profile);
        ViewportTransform vp;
        vp.recompute(1920, 1080, 1920, 1080);
        in.on_key(SDLK_d, 0, true, false, vp);
    }
    std::printf("Shop OCR on demo frames: %d/%d slots recognized\n", ok, total);
    EXPECT_TRUE(ok * 10 >= total * 9); // >= 90%
}

// Phase 2: HUD counters, learned names, purchases / copies
void test_vision_phase2() {
    int a, b;
    EXPECT_EQ(parse_counter("3-7", a, b), 2);
    EXPECT_EQ(a, 3);
    EXPECT_EQ(b, 7);
    EXPECT_EQ(parse_counter(" 87\n", a, b), 1);
    EXPECT_EQ(a, 87);
    EXPECT_EQ(parse_counter("12/20", a, b), 2);
    EXPECT_EQ(b, 20);
    EXPECT_EQ(parse_counter("--", a, b), 0);

    EXPECT_TRUE(plausible_champion_name("Yunara", 92));
    EXPECT_TRUE(plausible_champion_name("K'Sante", 91));
    EXPECT_TRUE(plausible_champion_name("Miss Fortune", 96));
    EXPECT_TRUE(!plausible_champion_name("Yunara", 70));  // low confidence
    EXPECT_TRUE(!plausible_champion_name("Los", 49));
    EXPECT_TRUE(!plausible_champion_name("W»", 84));
    EXPECT_TRUE(!plausible_champion_name("a Tola e", 95)); // lowercase start
    EXPECT_TRUE(!plausible_champion_name("A. 10", 95));    // digits

    GrayImage dark;
    dark.w = 40;
    dark.h = 10;
    dark.px.assign(400, 9);
    EXPECT_TRUE(is_blank_banner(dark));
    for (size_t i = 0; i < dark.px.size(); i += 3) dark.px[i] = 220; // text strokes
    EXPECT_TRUE(!is_blank_banner(dark));

    // Purchases: champion -> empty banner counts once; reroll (champion -> champion) does not
    std::array<ShopSlotReading, kShopSlots> before{}, after{};
    before[0].champion = 4;
    before[1].champion = 7;
    after = before;
    after[1].champion = 9;   // rerolled / changed
    after[0].blank = true;   // bought
    after[0].champion = -1;
    std::map<int, int> owned;
    auto bought = track_purchases(before, after, owned);
    EXPECT_EQ(bought.size(), static_cast<size_t>(1));
    EXPECT_EQ(owned[4], 1);
    EXPECT_EQ(owned.count(7), static_cast<size_t>(0));

    HudStats s1, s2;
    s1.stage = 4;
    s1.round = 2;
    s2.stage = 1;
    s2.round = 1;
    EXPECT_TRUE(looks_like_new_game(s1, s2));
    EXPECT_TRUE(!looks_like_new_game(s2, s1));

    // Card trait lines
    EXPECT_EQ(clean_trait_line("Pentakill = -", 55), std::string("Pentakill"));
    EXPECT_EQ(clean_trait_line("lonic Spark aN", 81), std::string("Ionic Spark"));
    EXPECT_EQ(clean_trait_line("Pop playero", 96), std::string("Pop playero"));
    EXPECT_EQ(clean_trait_line("e “NV", 17), std::string());
    EXPECT_EQ(clean_trait_line("o", 60), std::string());
    EXPECT_EQ(clean_trait_line("Ionic Spark»", 80), std::string("Ionic Spark"));
    EXPECT_EQ(clean_trait_line("Pop player.", 80), std::string("Pop player"));
    EXPECT_EQ(clean_trait_line("Pentaleill ‘", 60), std::string("Pentaleill"));
    EXPECT_EQ(clean_trait_line("KIDA + Y", 53), std::string("K/DA"));
    EXPECT_EQ(clean_trait_line("Clásica", 90), std::string("Clásica"));
    {
        TraitRegistry r2;
        r2.seed("True Damage");
        r2.seed("Pop playero");
        auto l = r2.canon_list({"True Dimage", "Guardaespaldas", "True Damage", "Pop playcro"});
        EXPECT_EQ(l.size(), static_cast<size_t>(3));
        EXPECT_EQ(l[0], std::string("True Damage"));
        EXPECT_EQ(l[2], std::string("Pop playero"));
    }

    TraitRegistry reg;
    int p1 = reg.canon("Pentakili");
    int p2 = reg.canon("Pentakill");
    int p3 = reg.canon("Pentakill");
    EXPECT_EQ(p1, p2);
    EXPECT_EQ(p2, p3);
    EXPECT_EQ(reg.name(p1), std::string("Pentakill"));
    int ar1 = reg.canon("Arcanologo");
    int ar2 = reg.canon("Arcanólogo");
    EXPECT_EQ(ar1, ar2);
    EXPECT_EQ(reg.name(ar1), std::string("Arcanólogo")); // accents win ties
    EXPECT_TRUE(reg.canon("Rock") != p1);

    // Synergies and sells from owned copies
    SetData syn;
    auto add_champ = [&](const char* n, int cost, std::vector<std::string> tr) {
        SetChampion c;
        c.name = n;
        c.cost = cost;
        c.traits = std::move(tr);
        syn.champions.push_back(c);
    };
    add_champ("Olaf", 1, {"Pentakill", "Rock", "Coloso"});
    add_champ("Karthus", 2, {"Pentakill", "Arcanólogo"});
    add_champ("Zoe", 1, {"Pop playero", "Arcanologo"});
    std::map<int, int> own = {{0, 3}, {1, 1}, {2, 1}};
    auto syns = estimate_synergies(syn, own, reg);
    EXPECT_TRUE(!syns.empty());
    EXPECT_EQ(syns[0].units, 2); // Pentakill or Arcanólogo: unique champions, not copies
    int pk = 0;
    for (const auto& s : syns) if (s.name == "Pentakill") pk = s.units;
    EXPECT_EQ(pk, 2);
    EXPECT_EQ(sell_value(1, 1), 1);
    EXPECT_EQ(sell_value(1, 2), 3);
    EXPECT_EQ(sell_value(3, 2), 8);
    EXPECT_EQ(infer_sold_unit(syn, own, 2).first, 1);   // only Karthus sells for 2
    EXPECT_EQ(infer_sold_unit(syn, own, 1).first, -1);  // Olaf or Zoe: ambiguous
    auto olaf2 = infer_sold_unit(syn, own, 3);           // Olaf 2★
    EXPECT_EQ(olaf2.first, 0);
    EXPECT_EQ(olaf2.second, 3);

    // Learned names persist and become matchable champions
    namespace fs = std::filesystem;
    fs::path tmp = fs::temp_directory_path() / ("tft-learned-" + std::to_string(::getpid()) + ".json");
    EXPECT_TRUE(save_learned_champion("Yunara", 1, tmp.string()));
    EXPECT_TRUE(save_learned_champion("Karthus", 2, tmp.string()));
    EXPECT_TRUE(save_learned_champion("Yunara", 1, tmp.string())); // no duplicate
    SetData set;
    SetChampion zoe;
    zoe.name = "Zoe";
    set.champions.push_back(zoe);
    EXPECT_EQ(append_learned_champions(set, tmp.string()), static_cast<size_t>(2));
    EXPECT_EQ(set.champions.size(), static_cast<size_t>(3));
    EXPECT_EQ(set.champions[2].cost, 2);
    EXPECT_EQ(build_champion_matcher(set).match("Karthus").index, 2);
    fs::remove(tmp);

    // Digits OCR on rendered counters (light text on dark/gold backgrounds like TFT's HUD)
    OcrEngine digits;
    if (!digits.init("eng", {}, nullptr)) {
        std::printf("SKIP digits OCR test (no tesseract eng)\n");
        return;
    }
    digits.set_whitelist("0123456789/-");
    struct Case { const char* id; const char* txt; double bg_r, bg_g, bg_b; };
    const Case cases[] = {{"gold", "87", 0.62, 0.45, 0.16}, {"round", "3-7", 0.08, 0.10, 0.16},
                          {"xp", "12/20", 0.25, 0.20, 0.30}, {"level", "5", 0.10, 0.14, 0.18}};
    HudStats st;
    for (const auto& c : cases) {
        cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 120, 40);
        cairo_t* cr = cairo_create(s);
        cairo_set_source_rgb(cr, c.bg_r, c.bg_g, c.bg_b);
        cairo_paint(cr);
        cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 26);
        cairo_set_source_rgb(cr, 0.96, 0.93, 0.86);
        cairo_move_to(cr, 12, 30);
        cairo_show_text(cr, c.txt);
        cairo_destroy(cr);
        fs::path png = fs::temp_directory_path() / ("tft-digit-" + std::to_string(::getpid()) + ".png");
        cairo_surface_write_to_png(s, png.c_str());
        cairo_surface_destroy(s);
        DecodedFrame f;
        EXPECT_TRUE(load_png_as_frame(png.string(), f));
        fs::remove(png);
        std::string raw;
        bool ok = read_stat_region(digits, c.id, extract_gray(f, NormRect{0, 0, 1, 1}), st, &raw);
        if (!ok) std::fprintf(stderr, "  digits OCR '%s' read as '%s'\n", c.txt, raw.c_str());
        EXPECT_TRUE(ok);
    }
    EXPECT_EQ(st.gold, 87);
    EXPECT_EQ(st.stage, 3);
    EXPECT_EQ(st.round, 7);
    EXPECT_EQ(st.xp, 12);
    EXPECT_EQ(st.xp_max, 20);
    EXPECT_EQ(st.level, 5);
}

// Phase 3: round -> phase, blue orb detection on a synthetic board
void test_phase3() {
    EXPECT_TRUE(phase_from_round(1, 1) == GamePhase::Carousel);
    EXPECT_TRUE(phase_from_round(1, 3) == GamePhase::PvE);
    EXPECT_TRUE(phase_from_round(2, 1) == GamePhase::Augment);
    EXPECT_TRUE(phase_from_round(3, 2) == GamePhase::Augment);
    EXPECT_TRUE(phase_from_round(4, 2) == GamePhase::Augment);
    EXPECT_TRUE(phase_from_round(3, 4) == GamePhase::Carousel);
    EXPECT_TRUE(phase_from_round(4, 7) == GamePhase::PvE);
    EXPECT_TRUE(phase_from_round(3, 3) == GamePhase::PvP);
    EXPECT_TRUE(phase_from_round(-1, -1) == GamePhase::Unknown);

    auto draw_board = [](bool glyph) {
        cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 960, 543);
        cairo_t* cr = cairo_create(s);
        cairo_set_source_rgb(cr, 0.18, 0.20, 0.30); // board
        cairo_paint(cr);
        cairo_set_source_rgb(cr, 0.10, 0.30, 0.85); // orb disk
        cairo_arc(cr, 400, 280, 17, 0, 2 * M_PI);
        cairo_fill(cr);
        if (glyph) {
            cairo_set_source_rgb(cr, 0.45, 0.95, 1.0); // cyan "?"
            cairo_rectangle(cr, 393, 270, 12, 16);
            cairo_fill(cr);
        }
        cairo_destroy(cr);
        namespace fs = std::filesystem;
        fs::path png = fs::temp_directory_path() / ("tft-orb-" + std::to_string(::getpid()) + ".png");
        cairo_surface_write_to_png(s, png.c_str());
        cairo_surface_destroy(s);
        DecodedFrame f;
        load_png_as_frame(png.string(), f);
        fs::remove(png);
        return detect_orbs(downsample_rgb(f, 480));
    };
    auto hits = draw_board(true);
    EXPECT_EQ(hits.size(), static_cast<size_t>(1));
    if (!hits.empty()) {
        EXPECT_TRUE(std::abs(hits[0].x - 400.0 / 960) < 0.02);
        EXPECT_TRUE(std::abs(hits[0].y - 280.0 / 543) < 0.03);
    }
    EXPECT_EQ(draw_board(false).size(), static_cast<size_t>(0)); // blue blob without "?" is not an orb
}

// Augment tiers: synthetic choice screen with three card titles (one wraps on two lines)
void test_augment_tiers() {
    std::vector<AugmentTier> tiers;
    std::string err;
    EXPECT_TRUE(parse_augments_json(R"({"augments":[
        {"en":"Portable Forge","es":"Forja Portátil","tier":"S"},
        {"en":"Kingslayer","es":"Matarreyes","tier":"A"},
        {"en":"Late Game Specialist","es":"Especialista en el juego tardío","tier":"A"},
        {"en":"Cheat Code","tier":"C"}]})", tiers, &err));
    EXPECT_EQ(tiers.size(), static_cast<size_t>(4));
    NameMatcher m = build_augment_matcher(tiers);
    EXPECT_EQ(m.match("Forja Portatil").index, 0);
    EXPECT_EQ(m.match("Cheat Code").index, 3);

    OcrEngine ocr;
    if (!ocr.init("spa+eng", {}, nullptr)) {
        std::printf("SKIP augment OCR test\n");
        return;
    }
    cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1600, 900);
    cairo_t* cr = cairo_create(s);
    cairo_set_source_rgb(cr, 0.07, 0.09, 0.14);
    cairo_paint(cr);
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 30);
    cairo_set_source_rgb(cr, 0.95, 0.92, 0.85);
    cairo_move_to(cr, 250, 400);
    cairo_show_text(cr, "Forja Portátil");
    cairo_move_to(cr, 700, 400);
    cairo_show_text(cr, "Matarreyes");
    cairo_move_to(cr, 1100, 400);
    cairo_show_text(cr, "Especialista en el");
    cairo_move_to(cr, 1100, 440);
    cairo_show_text(cr, "juego tardío");
    cairo_set_font_size(cr, 20);
    cairo_move_to(cr, 250, 470);
    cairo_show_text(cr, "Obtienes un yunque de objetos");
    cairo_destroy(cr);
    namespace fs = std::filesystem;
    fs::path png = fs::temp_directory_path() / ("tft-aug-" + std::to_string(::getpid()) + ".png");
    cairo_surface_write_to_png(s, png.c_str());
    cairo_surface_destroy(s);
    DecodedFrame f;
    EXPECT_TRUE(load_png_as_frame(png.string(), f));
    fs::remove(png);
    auto hits = find_augments(ocr, m, tiers, extract_gray(f, kAugmentBand), kAugmentBand);
    std::string found;
    for (const auto& h : hits) found += h.name + "=" + h.tier + " ";
    std::printf("Augments on synthetic screen: %s\n", found.c_str());
    EXPECT_EQ(hits.size(), static_cast<size_t>(3));
    bool forge = false, long_name = false;
    for (const auto& h : hits) {
        if (h.name == "Forja Portátil" && h.tier == "S") forge = true;
        if (h.name == "Especialista en el juego tardío") long_name = true;
        EXPECT_TRUE(h.x > 0.1 && h.x < 0.9 && h.y > 0.3 && h.y < 0.6);
    }
    EXPECT_TRUE(forge);
    EXPECT_TRUE(long_name);
}

} // namespace

int main() {
    test_protocol_wire_format();
    test_cli_parser();
    test_viewport_and_profile_json();
    test_tft_input_and_gestures();
    test_demo_arena_integration();
    test_fuzzy_matcher();
    test_profile_regions();
    test_set_data_and_comps();
    test_shop_ocr_on_demo_frame();
    test_vision_phase2();
    test_phase3();
    test_augment_tiers();
    test_comp_suggestions();

    if (g_failures == 0) {
        std::printf("ALL TFTLINUX TESTS PASSED!\n");
        return 0;
    }
    std::fprintf(stderr, "%d test assertions failed.\n", g_failures);
    return 1;
}
