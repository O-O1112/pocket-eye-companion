#ifndef PASSPORT_EYE_DISPLAY_H
#define PASSPORT_EYE_DISPLAY_H

#include "display/lcd_display.h"
#include "application.h"
#include "lvgl_theme.h"

#include <esp_log.h>
#include <esp_timer.h>
#include <lvgl.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>

enum class PassportEyeStyle : uint8_t {
    kCyberCyan = 0,   // Pure black + glowing cyan-blue gradient capsule eyes (Ref 1)
    kCloudViolet = 1, // Full-bleed violet gradient + fluffy cloud + white capsule eyes (Ref 2)
    kLightClean = 2,  // Light daylight backdrop + deep cyan-blue capsule eyes
    kMono = 3,        // Minimal black, white, and cool gray monochrome theme
};

enum class WeatherKind : uint8_t {
    kSunny = 0,
    kPartlyCloudy,
    kCloudy,
    kRainy,
    kStorm,
    kSnow,
};

class PassportEyeDisplay : public SpiLcdDisplay {
private:
    struct EyePose {
        float lx = -38.0f, ly = 0.0f, lw = 42.0f, lh = 74.0f, lrad = 21.0f;
        float rx =  38.0f, ry = 0.0f, rw = 42.0f, rh = 74.0f, rrad = 21.0f;
        float top_lid_l = 0.0f;
        float top_lid_r = 0.0f;
        float bot_smile_l = 0.0f;
        float bot_smile_r = 0.0f;
        float cloud_offset = 0.0f;
    };

    PassportEyeStyle style_ = PassportEyeStyle::kCyberCyan;
    std::string emotion_ = "neutral";

    // Stage 1: Animated Eyes 2.0
    lv_obj_t* eye_stage_ = nullptr;
    lv_obj_t* cloud_wrap_ = nullptr;
    lv_obj_t* cloud_lobes_[5] = {};
    lv_obj_t* left_eye_ = nullptr;
    lv_obj_t* right_eye_ = nullptr;
    lv_obj_t* left_top_lid_ = nullptr;
    lv_obj_t* right_top_lid_ = nullptr;
    lv_obj_t* left_bot_mask_ = nullptr;
    lv_obj_t* right_bot_mask_ = nullptr;

    // Stage 2: Timer / Pomodoro circular arc countdown
    lv_obj_t* timer_stage_ = nullptr;
    lv_obj_t* timer_arc_ = nullptr;
    lv_obj_t* timer_mode_label_ = nullptr;
    lv_obj_t* timer_time_label_ = nullptr;
    lv_obj_t* timer_sub_label_ = nullptr;
    bool timer_visible_ = false;
    bool timer_urgent_ = false;
    uint32_t timer_accent_hex_ = 0x35F2FF;

    // Stage 3: Animated Weather Card
    lv_obj_t* weather_stage_ = nullptr;
    lv_obj_t* w_icon_box_ = nullptr;
    lv_obj_t* w_sun_glow_ = nullptr;
    lv_obj_t* w_sun_core_ = nullptr;
    lv_obj_t* w_cloud_a_ = nullptr;
    lv_obj_t* w_cloud_b_ = nullptr;
    lv_obj_t* w_drops_[3] = {};
    lv_obj_t* w_bolt_ = nullptr;
    lv_obj_t* w_temp_label_ = nullptr;
    lv_obj_t* w_deg_dot_ = nullptr;
    lv_obj_t* w_unit_label_ = nullptr;
    lv_obj_t* w_city_label_ = nullptr;
    lv_obj_t* w_range_pill_ = nullptr;
    lv_obj_t* w_range_label_ = nullptr;
    bool weather_visible_ = false;
    int64_t weather_until_ms_ = 0;
    WeatherKind weather_kind_ = WeatherKind::kCloudy;

    // Stage 4: Bilingual Translation Big-Text Card
    lv_obj_t* trans_stage_ = nullptr;
    lv_obj_t* trans_lang_pill_ = nullptr;
    lv_obj_t* trans_lang_label_ = nullptr;
    lv_obj_t* trans_main_label_ = nullptr;
    lv_obj_t* trans_div_ = nullptr;
    lv_obj_t* trans_zh_label_ = nullptr;
    lv_obj_t* trans_sub_label_ = nullptr;
    bool trans_visible_ = false;
    int64_t trans_until_ms_ = 0;

    // Stage 5: Full-bleed Matte Minimalist Desk Clock (240x320 overlay, giant rounded-bar digits)
    lv_obj_t* clock_stage_ = nullptr;
    lv_obj_t* clock_date_label_ = nullptr;
    lv_obj_t* clock_bat_label_ = nullptr;
    lv_obj_t* clock_segs_[4][7] = {};
    lv_obj_t* clock_sec_track_ = nullptr;
    lv_obj_t* clock_sec_fill_ = nullptr;
    lv_obj_t* clock_footer_left_ = nullptr;
    lv_obj_t* clock_sec_label_ = nullptr;
    bool clock_visible_ = false;
    int64_t last_clock_update_ms_ = 0;
    int clock_bat_pct_ = -1;
    bool clock_wifi_ok_ = false;
    bool has_cached_weather_ = false;
    int cached_weather_temp_c_ = 0;
    std::string cached_weather_cond_;

    // Fullscreen white flashlight overlay
    lv_obj_t* flashlight_overlay_ = nullptr;
    bool flashlight_on_ = false;

    lv_timer_t* anim_timer_ = nullptr;

    EyePose cur_;
    EyePose target_;

    // Procedural animation timers (ms)
    int64_t next_blink_ms_ = 0;
    int64_t blink_end_ms_ = 0;
    int64_t next_glance_ms_ = 0;
    float glance_x_ = 0.0f;
    float glance_y_ = 0.0f;
    uint32_t rng_state_ = 0x13579BDFu;
    float phase_ = 0.0f;

    // Boot animation (Option C: bouncing orb -> energetic split -> blink & glow ring)
    lv_obj_t* boot_ring_ = nullptr;
    std::atomic<bool> boot_active_{false};
    std::atomic<bool> boot_skip_requested_{false};
    int64_t boot_start_ms_ = 0;
    static constexpr float kBootDurationSec = 2.30f;

    // Emotion demo playback
    bool demo_active_ = false;
    int demo_step_ = 0;
    int64_t demo_next_ms_ = 0;
    PassportEyeStyle demo_saved_style_ = PassportEyeStyle::kCyberCyan;

    uint32_t NextRand() {
        rng_state_ = rng_state_ * 1664525u + 1013904223u;
        return rng_state_;
    }

    int64_t NowMs() const {
        return esp_timer_get_time() / 1000;
    }

    lv_color_t BackdropColor() const {
        if (style_ == PassportEyeStyle::kLightClean) {
            return lv_color_hex(0xF2F5FA);
        }
        if (style_ == PassportEyeStyle::kCloudViolet) {
            return lv_color_hex(0x6D7BFF);
        }
        if (style_ == PassportEyeStyle::kMono) {
            return lv_color_hex(0x0D0D0F);
        }
        return lv_color_hex(0x000000);
    }

    lv_color_t MaskColor() const {
        if (style_ == PassportEyeStyle::kCloudViolet) {
            return lv_color_hex(0x7B88FF);
        }
        return BackdropColor();
    }

    lv_color_t PrimaryTextColor() const {
        return (style_ == PassportEyeStyle::kLightClean)
                   ? lv_color_hex(0x162033)
                   : lv_color_hex(0xFFFFFF);
    }

    lv_color_t SecondaryTextColor() const {
        if (style_ == PassportEyeStyle::kLightClean) {
            return lv_color_hex(0x4F6280);
        }
        if (style_ == PassportEyeStyle::kCloudViolet) {
            return lv_color_hex(0xE8EBFF);
        }
        if (style_ == PassportEyeStyle::kMono) {
            return lv_color_hex(0x9A9AA3);
        }
        return lv_color_hex(0x9BB0C9);
    }

    static bool IsPureAscii(const std::string& s) {
        for (unsigned char ch : s) {
            if (ch == '\n' || ch == '\r' || ch == '\t') {
                continue;
            }
            if (ch < 0x20 || ch > 0x7E) {
                return false;
            }
        }
        return true;
    }

    static WeatherKind ParseWeatherKind(const std::string& raw, std::string* label_out) {
        std::string s = raw;
        for (char& ch : s) {
            if (ch >= 'A' && ch <= 'Z') {
                ch = static_cast<char>(ch - 'A' + 'a');
            }
        }
        if (s.find("storm") != std::string::npos || s.find("thunder") != std::string::npos ||
            raw.find("雷") != std::string::npos) {
            if (label_out) *label_out = "雷雨";
            return WeatherKind::kStorm;
        }
        if (s.find("snow") != std::string::npos || s.find("sleet") != std::string::npos ||
            raw.find("雪") != std::string::npos) {
            if (label_out) *label_out = "降雪";
            return WeatherKind::kSnow;
        }
        if (s.find("rain") != std::string::npos || s.find("shower") != std::string::npos ||
            s.find("drizzle") != std::string::npos || raw.find("雨") != std::string::npos) {
            if (label_out) *label_out = "有雨";
            return WeatherKind::kRainy;
        }
        if (s.find("partly") != std::string::npos || raw.find("晴時多雲") != std::string::npos ||
            raw.find("多雲時晴") != std::string::npos) {
            if (label_out) *label_out = "晴時多雲";
            return WeatherKind::kPartlyCloudy;
        }
        if (s.find("sun") != std::string::npos || s.find("clear") != std::string::npos ||
            raw.find("晴") != std::string::npos) {
            if (label_out) *label_out = "晴朗";
            return WeatherKind::kSunny;
        }
        if (label_out) *label_out = "多雲";
        return WeatherKind::kCloudy;
    }

    void ApplyContainerBackdropUnlocked() {
        if (!container_) {
            return;
        }
        if (style_ == PassportEyeStyle::kCloudViolet) {
            lv_obj_set_style_bg_color(container_, lv_color_hex(0x7280FF), 0);
            lv_obj_set_style_bg_grad_color(container_, lv_color_hex(0x4E5EF2), 0);
            lv_obj_set_style_bg_grad_dir(container_, LV_GRAD_DIR_VER, 0);
            if (top_bar_) {
                lv_obj_set_style_bg_opa(top_bar_, LV_OPA_TRANSP, 0);
            }
            if (status_bar_) {
                lv_obj_set_style_bg_opa(status_bar_, LV_OPA_TRANSP, 0);
            }
            if (bottom_bar_) {
                lv_obj_set_style_bg_opa(bottom_bar_, LV_OPA_TRANSP, 0);
            }
        } else {
            lv_color_t c = BackdropColor();
            lv_obj_set_style_bg_color(container_, c, 0);
            lv_obj_set_style_bg_grad_color(container_, c, 0);
            lv_obj_set_style_bg_grad_dir(container_, LV_GRAD_DIR_NONE, 0);
            if (top_bar_) {
                lv_obj_set_style_bg_color(top_bar_, c, 0);
                lv_obj_set_style_bg_opa(top_bar_, LV_OPA_50, 0);
            }
            if (status_bar_) {
                lv_obj_set_style_bg_opa(status_bar_, LV_OPA_TRANSP, 0);
            }
            if (bottom_bar_) {
                lv_obj_set_style_bg_color(bottom_bar_, c, 0);
                lv_obj_set_style_bg_opa(bottom_bar_, LV_OPA_50, 0);
            }
        }
    }

    void RefreshActiveStageUnlocked() {
        if (!eye_stage_ || !timer_stage_ || !weather_stage_) {
            return;
        }
        if (trans_visible_ && trans_stage_) {
            lv_obj_add_flag(eye_stage_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(timer_stage_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(weather_stage_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(trans_stage_, LV_OBJ_FLAG_HIDDEN);
            if (bottom_bar_) {
                lv_obj_add_flag(bottom_bar_, LV_OBJ_FLAG_HIDDEN);
            }
        } else {
            if (trans_stage_) lv_obj_add_flag(trans_stage_, LV_OBJ_FLAG_HIDDEN);
            if (weather_visible_) {
                lv_obj_add_flag(eye_stage_, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(timer_stage_, LV_OBJ_FLAG_HIDDEN);
                    lv_obj_clear_flag(weather_stage_, LV_OBJ_FLAG_HIDDEN);
            } else if (timer_visible_) {
                lv_obj_add_flag(eye_stage_, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(weather_stage_, LV_OBJ_FLAG_HIDDEN);
                    lv_obj_clear_flag(timer_stage_, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(timer_stage_, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(weather_stage_, LV_OBJ_FLAG_HIDDEN);
                lv_obj_clear_flag(eye_stage_, LV_OBJ_FLAG_HIDDEN);
            }
            if (bottom_bar_ && chat_message_label_ && !hide_subtitle_) {
                const char* msg = lv_label_get_text(chat_message_label_);
                if (msg && msg[0] != '\0') {
                    lv_obj_clear_flag(bottom_bar_, LV_OBJ_FLAG_HIDDEN);
                }
            }
        }
        if (clock_stage_) {
            bool show_clock = clock_visible_ && !trans_visible_ && !weather_visible_ && !timer_visible_ && !flashlight_on_;
            if (show_clock) {
                lv_obj_clear_flag(clock_stage_, LV_OBJ_FLAG_HIDDEN);
                lv_obj_move_foreground(clock_stage_);
                if (flashlight_overlay_) lv_obj_move_foreground(flashlight_overlay_);
            } else {
                lv_obj_add_flag(clock_stage_, LV_OBJ_FLAG_HIDDEN);
            }
        }
        if (emoji_box_) {
            lv_obj_invalidate(emoji_box_);
        }
    }

    void ApplyTextContrastForStyleUnlocked() {
        lv_color_t main_c = PrimaryTextColor();
        lv_color_t sub_c = SecondaryTextColor();

        if (timer_time_label_) {
            lv_obj_set_style_text_color(timer_time_label_, main_c, 0);
        }
        if (timer_sub_label_) {
            lv_obj_set_style_text_color(timer_sub_label_, sub_c, 0);
        }
        if (timer_arc_) {
            lv_color_t track = (style_ == PassportEyeStyle::kLightClean)
                                   ? lv_color_hex(0xD3DFEE)
                                   : (style_ == PassportEyeStyle::kCloudViolet
                                          ? lv_color_hex(0x5260DD)
                                          : (style_ == PassportEyeStyle::kMono
                                                 ? lv_color_hex(0x26262B)
                                                 : lv_color_hex(0x1B2636)));
            lv_obj_set_style_arc_color(timer_arc_, track, LV_PART_MAIN);
        }

        if (w_temp_label_) {
            lv_obj_set_style_text_color(w_temp_label_, main_c, 0);
        }
        if (w_deg_dot_) {
            lv_obj_set_style_border_color(w_deg_dot_, main_c, 0);
        }
        if (w_unit_label_) {
            lv_obj_set_style_text_color(w_unit_label_, sub_c, 0);
        }
        if (w_city_label_) {
            lv_obj_set_style_text_color(w_city_label_, main_c, 0);
        }
        if (w_range_label_) {
            lv_obj_set_style_text_color(w_range_label_, main_c, 0);
        }
        lv_color_t pill_bg = (style_ == PassportEyeStyle::kLightClean)
                                 ? lv_color_hex(0xDDE7F4)
                                 : (style_ == PassportEyeStyle::kCloudViolet
                                        ? lv_color_hex(0x5564E0)
                                        : (style_ == PassportEyeStyle::kMono
                                               ? lv_color_hex(0x222228)
                                               : lv_color_hex(0x162232)));
        if (w_range_pill_) {
            lv_obj_set_style_bg_color(w_range_pill_, pill_bg, 0);
        }
        if (trans_lang_pill_) {
            lv_obj_set_style_bg_color(trans_lang_pill_, pill_bg, 0);
        }
        if (trans_lang_label_) {
            lv_color_t accent = (style_ == PassportEyeStyle::kLightClean)
                                    ? lv_color_hex(0x0066CC)
                                    : (style_ == PassportEyeStyle::kCloudViolet
                                           ? lv_color_hex(0xFFFFFF)
                                           : (style_ == PassportEyeStyle::kMono
                                                  ? lv_color_hex(0xD8D8E0)
                                                  : lv_color_hex(0x35F2FF)));
            lv_obj_set_style_text_color(trans_lang_label_, accent, 0);
        }
        if (trans_main_label_) {
            lv_obj_set_style_text_color(trans_main_label_, main_c, 0);
        }
        if (trans_div_) {
            lv_color_t div_c = (style_ == PassportEyeStyle::kLightClean)
                                   ? lv_color_hex(0xB8CBE3)
                                   : (style_ == PassportEyeStyle::kCloudViolet
                                          ? lv_color_hex(0x9FA9FF)
                                          : (style_ == PassportEyeStyle::kMono
                                                 ? lv_color_hex(0x3A3A44)
                                                 : lv_color_hex(0x28405C)));
            lv_obj_set_style_bg_color(trans_div_, div_c, 0);
        }
        if (trans_zh_label_) {
            lv_obj_set_style_text_color(trans_zh_label_, main_c, 0);
        }
        ApplyClockThemeUnlocked();
        if (trans_sub_label_) {
            lv_obj_set_style_text_color(trans_sub_label_, sub_c, 0);
        }
    }

    void ApplyPaletteForEmotion() {
        if (!left_eye_ || !right_eye_) {
            return;
        }
        lv_color_t top_col;
        lv_color_t bot_col;
        lv_color_t glow_col;

        if (style_ == PassportEyeStyle::kCloudViolet) {
            top_col = lv_color_hex(0xFFFFFF);
            bot_col = lv_color_hex(0xE8EEFF);
            glow_col = lv_color_hex(0xFFFFFF);
            if (emotion_ == "angry") {
                top_col = lv_color_hex(0xFFE0E0);
                bot_col = lv_color_hex(0xFF9999);
            } else if (emotion_ == "loving" || emotion_ == "kissy") {
                top_col = lv_color_hex(0xFFF0F8);
                bot_col = lv_color_hex(0xFFC2E2);
            }
        } else if (style_ == PassportEyeStyle::kLightClean) {
            top_col = lv_color_hex(0x00A4F5);
            bot_col = lv_color_hex(0x0058CC);
            glow_col = lv_color_hex(0x33AAFF);
            if (emotion_ == "angry") {
                top_col = lv_color_hex(0xFF4433);
                bot_col = lv_color_hex(0xCC1122);
                glow_col = lv_color_hex(0xFF5533);
            } else if (emotion_ == "loving" || emotion_ == "kissy") {
                top_col = lv_color_hex(0xFF55AA);
                bot_col = lv_color_hex(0xDD2277);
                glow_col = lv_color_hex(0xFF77BB);
            }
        } else if (style_ == PassportEyeStyle::kMono) {
            top_col = lv_color_hex(0xF2F2F4);
            bot_col = lv_color_hex(0xB8B8C0);
            glow_col = lv_color_hex(0xD0D0D8);
            if (emotion_ == "angry") {
                top_col = lv_color_hex(0xFFFFFF);
                bot_col = lv_color_hex(0x8E8E96);
            } else if (emotion_ == "sad" || emotion_ == "crying") {
                top_col = lv_color_hex(0xC6C6CC);
                bot_col = lv_color_hex(0x6E6E75);
            }
        } else {
            top_col = lv_color_hex(0x38F4FF);
            bot_col = lv_color_hex(0x0084FF);
            glow_col = lv_color_hex(0x00D8FF);
            if (emotion_ == "angry") {
                top_col = lv_color_hex(0xFF6B3D);
                bot_col = lv_color_hex(0xE61E32);
                glow_col = lv_color_hex(0xFF4522);
            } else if (emotion_ == "sad" || emotion_ == "crying") {
                top_col = lv_color_hex(0x66B8FF);
                bot_col = lv_color_hex(0x2855CC);
                glow_col = lv_color_hex(0x3B7DFF);
            } else if (emotion_ == "loving" || emotion_ == "kissy") {
                top_col = lv_color_hex(0xFF88CC);
                bot_col = lv_color_hex(0xEE3388);
                glow_col = lv_color_hex(0xFF66B2);
            } else if (emotion_ == "happy" || emotion_ == "laughing" || emotion_ == "funny") {
                top_col = lv_color_hex(0x55FFEA);
                bot_col = lv_color_hex(0x00B8FF);
                glow_col = lv_color_hex(0x33FFEE);
            }
        }

        auto style_eye = [&](lv_obj_t* eye) {
            lv_obj_set_style_bg_color(eye, top_col, 0);
            lv_obj_set_style_bg_grad_color(eye, bot_col, 0);
            lv_obj_set_style_bg_grad_dir(eye, LV_GRAD_DIR_VER, 0);
            lv_obj_set_style_shadow_color(eye, glow_col, 0);
            lv_obj_set_style_shadow_width(
                eye, style_ == PassportEyeStyle::kMono ? 8 : (style_ == PassportEyeStyle::kCloudViolet ? 10 : 14), 0);
            lv_obj_set_style_shadow_opa(
                eye, style_ == PassportEyeStyle::kMono ? LV_OPA_20 : (style_ == PassportEyeStyle::kLightClean ? LV_OPA_30 : LV_OPA_50), 0);
        };
        style_eye(left_eye_);
        style_eye(right_eye_);

        lv_color_t mask_c = MaskColor();
        lv_obj_set_style_bg_color(left_top_lid_, mask_c, 0);
        lv_obj_set_style_bg_color(right_top_lid_, mask_c, 0);
        lv_obj_set_style_bg_color(left_bot_mask_, mask_c, 0);
        lv_obj_set_style_bg_color(right_bot_mask_, mask_c, 0);
    }

    void ApplyVisualsUnlocked() {
        if (!eye_stage_ || !cloud_wrap_) {
            return;
        }
        ApplyContainerBackdropUnlocked();
        if (style_ == PassportEyeStyle::kCloudViolet) {
            lv_obj_clear_flag(cloud_wrap_, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(cloud_wrap_, LV_OBJ_FLAG_HIDDEN);
        }
        if (emoji_label_) {
            lv_obj_add_flag(emoji_label_, LV_OBJ_FLAG_HIDDEN);
        }
        if (emoji_image_) {
            lv_obj_add_flag(emoji_image_, LV_OBJ_FLAG_HIDDEN);
        }
        ApplyPaletteForEmotion();
        ApplyTextContrastForStyleUnlocked();
        if (clock_visible_) UpdateClockUiUnlocked(NowMs());
        RefreshActiveStageUnlocked();
    }

    void SyncThemeAndVisuals() {
        // Never hold DisplayLockGuard while calling LcdDisplay::SetTheme (non-recursive lock).
        std::string theme_name = (style_ == PassportEyeStyle::kLightClean) ? "light" : "dark";
        auto theme = LvglThemeManager::GetInstance().GetTheme(theme_name);
        if (theme != nullptr) {
            LcdDisplay::SetTheme(theme);
        }
        DisplayLockGuard lock(this);
        ApplyVisualsUnlocked();
    }

    EyePose ComputeTargetPose(int64_t now_ms) {
        EyePose p;
        if (style_ == PassportEyeStyle::kCloudViolet) {
            p.lx = -27.0f; p.rx = 27.0f;
            p.lw = 30.0f;  p.rw = 30.0f;
            p.lh = 64.0f;  p.rh = 64.0f;
            p.lrad = 15.0f; p.rrad = 15.0f;
        } else {
            p.lx = -40.0f; p.rx = 40.0f;
            p.lw = 44.0f;  p.rw = 44.0f;
            p.lh = 76.0f;  p.rh = 76.0f;
            p.lrad = 22.0f; p.rrad = 22.0f;
        }

        if (emotion_ == "happy" || emotion_ == "laughing" || emotion_ == "funny") {
            p.lw *= 1.12f; p.rw *= 1.12f;
            p.lh *= 0.88f; p.rh *= 0.88f;
            p.ly -= 4.0f;  p.ry -= 4.0f;
            p.bot_smile_l = 0.62f;
            p.bot_smile_r = 0.62f;
        } else if (emotion_ == "angry") {
            p.lh *= 0.78f; p.rh *= 0.78f;
            p.ly += 4.0f;  p.ry += 4.0f;
            p.top_lid_l = 0.42f;
            p.top_lid_r = 0.42f;
            p.lrad *= 0.65f; p.rrad *= 0.65f;
        } else if (emotion_ == "sad" || emotion_ == "crying") {
            p.lw *= 0.86f; p.rw *= 0.86f;
            p.lh *= 0.70f; p.rh *= 0.70f;
            p.ly += 10.0f; p.ry += 10.0f;
            p.top_lid_l = 0.25f;
            p.top_lid_r = 0.25f;
        } else if (emotion_ == "surprised" || emotion_ == "shocked") {
            p.lw *= 1.24f; p.rw *= 1.24f;
            p.lh *= 1.18f; p.rh *= 1.18f;
            p.lrad = std::min(p.lw, p.lh) * 0.5f;
            p.rrad = std::min(p.rw, p.rh) * 0.5f;
        } else if (emotion_ == "thinking" || emotion_ == "confused") {
            p.lw *= 1.12f; p.lh *= 1.08f;
            p.rw *= 0.84f; p.rh *= 0.68f;
            p.ly -= 6.0f;  p.ry += 6.0f;
            p.lx += 6.0f;  p.rx += 6.0f;
        } else if (emotion_ == "loving" || emotion_ == "kissy" || emotion_ == "winking") {
            p.lw *= 1.08f; p.lh *= 0.94f;
            p.bot_smile_l = 0.45f;
            p.rh = 12.0f;  p.rrad = 6.0f;
            p.ry += 4.0f;
        } else if (emotion_ == "sleepy" || emotion_ == "relaxed") {
            p.lh = 14.0f; p.rh = 14.0f;
            p.lrad = 7.0f; p.rrad = 7.0f;
            p.ly += 6.0f; p.ry += 6.0f;
        } else if (emotion_ == "cool") {
            p.lh *= 0.58f; p.rh *= 0.58f;
            p.lrad *= 0.6f; p.rrad *= 0.6f;
            p.top_lid_l = 0.30f;
            p.top_lid_r = 0.30f;
        }

        auto state = Application::GetInstance().GetDeviceState();
        if (state == kDeviceStateSpeaking) {
            float beat = std::sin(phase_ * 3.8f);
            float sway = std::sin(phase_ * 1.9f);
            p.ly += beat * 5.0f - sway * 3.5f;
            p.ry += beat * 5.0f + sway * 3.5f;
            p.lh += beat * 4.0f;
            p.rh -= beat * 3.0f;
            p.lx += sway * 3.0f;
            p.rx += sway * 3.0f;
        } else if (state == kDeviceStateListening) {
            float pulse = std::sin(phase_ * 2.2f);
            p.lw *= (1.06f + 0.03f * pulse);
            p.rw *= (1.06f + 0.03f * pulse);
            p.lh *= (1.08f + 0.04f * pulse);
            p.rh *= (1.08f + 0.04f * pulse);
        } else if (state == kDeviceStateConnecting || state == kDeviceStateStarting) {
            float scan = std::sin(phase_ * 2.6f) * 14.0f;
            p.lx += scan;
            p.rx += scan;
        } else {
            float breath = std::sin(phase_ * 0.9f);
            p.ly += breath * 2.5f;
            p.ry += breath * 2.5f;
            p.lx += glance_x_;
            p.rx += glance_x_;
            p.ly += glance_y_;
            p.ry += glance_y_;
        }

        if (emotion_ != "sleepy" && now_ms < blink_end_ms_) {
            p.lh = 6.0f;
            p.rh = 6.0f;
            p.lrad = 3.0f;
            p.rrad = 3.0f;
            p.top_lid_l = 0.0f;
            p.top_lid_r = 0.0f;
            p.bot_smile_l = 0.0f;
            p.bot_smile_r = 0.0f;
        }

        p.cloud_offset = std::sin(phase_ * 1.2f) * 3.0f;
        return p;
    }

    static float Lerp(float a, float b, float t) {
        return a + (b - a) * t;
    }

    void ApplyEyeGeometry(lv_obj_t* eye,
                          lv_obj_t* top_lid, lv_obj_t* bot_mask,
                          float cx, float cy, float w, float h, float rad,
                          float top_lid_ratio, float bot_smile_ratio) {
        int32_t iw = std::max<int32_t>(8, static_cast<int32_t>(std::lround(w)));
        int32_t ih = std::max<int32_t>(4, static_cast<int32_t>(std::lround(h)));
        int32_t irad = std::clamp<int32_t>(static_cast<int32_t>(std::lround(rad)), 2, std::min(iw, ih) / 2);
        int32_t ix = static_cast<int32_t>(std::lround(cx));
        int32_t iy = static_cast<int32_t>(std::lround(cy));

        lv_obj_set_size(eye, iw, ih);
        lv_obj_set_style_radius(eye, irad, 0);
        lv_obj_align(eye, LV_ALIGN_CENTER, ix, iy);

        if (top_lid_ratio > 0.03f && ih > 12) {
            int32_t lid_h = static_cast<int32_t>(ih * top_lid_ratio);
            lv_obj_clear_flag(top_lid, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_size(top_lid, iw + 8, lid_h + 4);
            lv_obj_align(top_lid, LV_ALIGN_CENTER, ix, iy - ih / 2 + lid_h / 2 - 2);
        } else {
            lv_obj_add_flag(top_lid, LV_OBJ_FLAG_HIDDEN);
        }

        if (bot_smile_ratio > 0.05f && ih > 16) {
            int32_t mw = iw + 12;
            int32_t mh = ih;
            int32_t lift = static_cast<int32_t>(ih * (0.85f - bot_smile_ratio * 0.55f));
            lv_obj_clear_flag(bot_mask, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_size(bot_mask, mw, mh);
            lv_obj_set_style_radius(bot_mask, LV_RADIUS_CIRCLE, 0);
            lv_obj_align(bot_mask, LV_ALIGN_CENTER, ix, iy + lift);
        } else {
            lv_obj_add_flag(bot_mask, LV_OBJ_FLAG_HIDDEN);
        }
    }

    void ConfigureWeatherVisualUnlocked() {
        if (!w_icon_box_) {
            return;
        }
        bool show_sun = (weather_kind_ == WeatherKind::kSunny ||
                         weather_kind_ == WeatherKind::kPartlyCloudy);
        bool show_cloud = (weather_kind_ != WeatherKind::kSunny);
        bool show_drops = (weather_kind_ == WeatherKind::kRainy ||
                           weather_kind_ == WeatherKind::kStorm ||
                           weather_kind_ == WeatherKind::kSnow);
        bool show_bolt = (weather_kind_ == WeatherKind::kStorm);

        if (show_sun) {
            lv_obj_clear_flag(w_sun_glow_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(w_sun_core_, LV_OBJ_FLAG_HIDDEN);
            int32_t sx = (weather_kind_ == WeatherKind::kSunny) ? 0 : -16;
            int32_t sy = (weather_kind_ == WeatherKind::kSunny) ? 0 : -10;
            lv_obj_align(w_sun_glow_, LV_ALIGN_CENTER, sx, sy);
            lv_obj_align(w_sun_core_, LV_ALIGN_CENTER, sx, sy);
        } else {
            lv_obj_add_flag(w_sun_glow_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(w_sun_core_, LV_OBJ_FLAG_HIDDEN);
        }

        if (show_cloud) {
            lv_color_t cc = (weather_kind_ == WeatherKind::kStorm)
                                ? lv_color_hex(0x9BA6BD)
                                : ((weather_kind_ == WeatherKind::kRainy)
                                       ? lv_color_hex(0xCFD9EA)
                                       : lv_color_hex(0xF5F8FF));
            lv_obj_set_style_bg_color(w_cloud_a_, cc, 0);
            lv_obj_set_style_bg_color(w_cloud_b_, cc, 0);
            lv_obj_clear_flag(w_cloud_a_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(w_cloud_b_, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(w_cloud_a_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(w_cloud_b_, LV_OBJ_FLAG_HIDDEN);
        }

        for (int i = 0; i < 3; ++i) {
            if (show_drops) {
                bool is_snow = (weather_kind_ == WeatherKind::kSnow);
                lv_obj_set_size(w_drops_[i], is_snow ? 7 : 5, is_snow ? 7 : 12);
                lv_obj_set_style_bg_color(w_drops_[i],
                                          is_snow ? lv_color_hex(0xFFFFFF) : lv_color_hex(0x4EE8FF),
                                          0);
                lv_obj_set_style_radius(w_drops_[i], LV_RADIUS_CIRCLE, 0);
                lv_obj_clear_flag(w_drops_[i], LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(w_drops_[i], LV_OBJ_FLAG_HIDDEN);
            }
        }
        if (!show_bolt) {
            lv_obj_add_flag(w_bolt_, LV_OBJ_FLAG_HIDDEN);
        }
    }

    void AnimateWeatherUnlocked() {
        int32_t drift = static_cast<int32_t>(std::lround(std::sin(phase_ * 1.4f) * 5.0f));
        if (weather_kind_ == WeatherKind::kSunny || weather_kind_ == WeatherKind::kPartlyCloudy) {
            int32_t pulse = static_cast<int32_t>(std::lround(std::sin(phase_ * 2.1f) * 5.0f));
            int32_t gsz = ((weather_kind_ == WeatherKind::kSunny) ? 58 : 48) + pulse;
            lv_obj_set_size(w_sun_glow_, gsz, gsz);
            int32_t sx = (weather_kind_ == WeatherKind::kSunny) ? 0 : -16;
            int32_t sy = (weather_kind_ == WeatherKind::kSunny) ? 0 : -10;
            lv_obj_align(w_sun_glow_, LV_ALIGN_CENTER, sx, sy);
        }
        if (weather_kind_ != WeatherKind::kSunny) {
            int32_t cy = (weather_kind_ == WeatherKind::kPartlyCloudy) ? 8 : -2;
            lv_obj_align(w_cloud_a_, LV_ALIGN_CENTER, drift - 6, cy + 4);
            lv_obj_align(w_cloud_b_, LV_ALIGN_CENTER, drift + 10, cy - 6);
        }
        if (weather_kind_ == WeatherKind::kRainy || weather_kind_ == WeatherKind::kStorm ||
            weather_kind_ == WeatherKind::kSnow) {
            bool is_snow = (weather_kind_ == WeatherKind::kSnow);
            float spd = is_snow ? 1.0f : 2.8f;
            for (int i = 0; i < 3; ++i) {
                float cycle = std::fmod(phase_ * spd + i * 0.7f, 2.0f) / 2.0f;
                int32_t dy = 16 + static_cast<int32_t>(cycle * 18.0f);
                int32_t dx = (i - 1) * 16 + (is_snow ? static_cast<int32_t>(std::sin(phase_ * 2.0f + i) * 4.0f) : 0);
                lv_obj_align(w_drops_[i], LV_ALIGN_CENTER, dx, dy);
                lv_opa_t opa = static_cast<lv_opa_t>((1.0f - cycle * 0.75f) * 255.0f);
                lv_obj_set_style_bg_opa(w_drops_[i], opa, 0);
            }
        }
        if (weather_kind_ == WeatherKind::kStorm) {
            bool flash = std::fmod(phase_, 4.2f) > 3.92f;
            if (flash) {
                lv_obj_clear_flag(w_bolt_, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(w_bolt_, LV_OBJ_FLAG_HIDDEN);
            }
        }
    }

    void AdvanceDemo(int64_t now_ms) {
        if (!demo_active_ || now_ms < demo_next_ms_) {
            return;
        }
        static const char* kDemoEmotions[] = {
            "happy", "surprised", "angry", "sad", "thinking", "winking", "sleepy", "neutral"
        };
        constexpr int kNumSteps = sizeof(kDemoEmotions) / sizeof(kDemoEmotions[0]);
        if (demo_step_ < kNumSteps) {
            emotion_ = kDemoEmotions[demo_step_];
            if (demo_step_ == 5) {
                style_ = (demo_saved_style_ == PassportEyeStyle::kCloudViolet)
                             ? PassportEyeStyle::kCyberCyan
                             : PassportEyeStyle::kCloudViolet;
                ApplyVisualsUnlocked();
            } else {
                ApplyPaletteForEmotion();
            }
            demo_step_++;
            demo_next_ms_ = now_ms + 1400;
        } else {
            demo_active_ = false;
            style_ = demo_saved_style_;
            emotion_ = "neutral";
            ApplyVisualsUnlocked();
        }
    }


    static float EaseOutCubic(float t) {
        t = std::clamp(t, 0.0f, 1.0f);
        float inv = 1.0f - t;
        return 1.0f - inv * inv * inv;
    }

    static float EaseOutBack(float t) {
        t = std::clamp(t, 0.0f, 1.0f);
        constexpr float c1 = 1.70158f;
        constexpr float c3 = c1 + 1.0f;
        float u = t - 1.0f;
        return 1.0f + c3 * u * u * u + c1 * u * u;
    }

    uint32_t BootRingColorHex() const {
        if (style_ == PassportEyeStyle::kCloudViolet) return 0xFFFFFF;
        if (style_ == PassportEyeStyle::kLightClean) return 0x008CFF;
        if (style_ == PassportEyeStyle::kMono) return 0xE2E2E8;
        return 0x38F4FF;
    }

    void UpdateBootRingUnlocked(bool visible, int32_t diameter, lv_opa_t opa, int32_t border_w, int32_t y_off) {
        if (!boot_ring_) return;
        if (!visible || opa < 4 || diameter < 8) {
            lv_obj_add_flag(boot_ring_, LV_OBJ_FLAG_HIDDEN);
            return;
        }
        lv_obj_clear_flag(boot_ring_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_size(boot_ring_, diameter, diameter);
        lv_obj_set_style_border_width(boot_ring_, border_w, 0);
        lv_obj_set_style_border_color(boot_ring_, lv_color_hex(BootRingColorHex()), 0);
        lv_obj_set_style_border_opa(boot_ring_, opa, 0);
        lv_obj_align(boot_ring_, LV_ALIGN_CENTER, 0, y_off);
    }

    // Option C: Glowing orb bounces twice -> splits with squash/stretch -> blink & halo bloom -> idle
    bool AdvanceBootAnimUnlocked(int64_t now) {
        const float base_x = (style_ == PassportEyeStyle::kCloudViolet) ? 27.0f : 40.0f;
        const float base_w = (style_ == PassportEyeStyle::kCloudViolet) ? 30.0f : 44.0f;
        const float base_h = (style_ == PassportEyeStyle::kCloudViolet) ? 64.0f : 76.0f;
        const float base_r = (style_ == PassportEyeStyle::kCloudViolet) ? 15.0f : 22.0f;

        if (boot_skip_requested_.exchange(false, std::memory_order_acq_rel)) {
            boot_active_.store(false, std::memory_order_release);
            UpdateBootRingUnlocked(false, 0, 0, 0, 0);
            cur_.lx = -base_x; cur_.rx = base_x;
            cur_.ly = 0.0f;    cur_.ry = 0.0f;
            cur_.lw = base_w;  cur_.rw = base_w;
            cur_.lh = base_h;  cur_.rh = base_h;
            cur_.lrad = base_r; cur_.rrad = base_r;
            cur_.top_lid_l = cur_.top_lid_r = 0.0f;
            cur_.bot_smile_l = cur_.bot_smile_r = 0.0f;
            next_blink_ms_ = now + 1800;
            next_glance_ms_ = now + 2200;
            return false;
        }

        float t = static_cast<float>(now - boot_start_ms_) / 1000.0f;
        if (t >= kBootDurationSec) {
            boot_active_.store(false, std::memory_order_release);
            UpdateBootRingUnlocked(false, 0, 0, 0, 0);
            next_blink_ms_ = now + 2000;
            next_glance_ms_ = now + 2400;
            return false;
        }

        float lx = 0.0f, rx = 0.0f, ly = 0.0f, ry = 0.0f;
        float lw = 24.0f, rw = 24.0f, lh = 24.0f, rh = 24.0f;
        float lr = 12.0f, rr = 12.0f;
        float smile = 0.0f;
        bool ring_vis = false;
        int32_t ring_d = 0, ring_bw = 2, ring_y = 0;
        lv_opa_t ring_opa = 0;

        if (t < 0.36f) {
            // Bounce 1: drop from above, squash flat on landing, emit first ripple
            if (t < 0.25f) {
                float u = t / 0.25f;
                float g = u * u;
                ly = ry = Lerp(-48.0f, 16.0f, g);
                lw = rw = Lerp(22.0f, 20.0f, u);
                lh = rh = Lerp(22.0f, 30.0f, u);
            } else {
                float u = (t - 0.25f) / 0.11f;
                float s = std::sin(u * 3.1415926f);
                ly = ry = 16.0f + s * 4.0f;
                lw = rw = 24.0f + s * 12.0f;
                lh = rh = 24.0f - s * 10.0f;
                ring_vis = true;
                ring_d = static_cast<int32_t>(Lerp(26.0f, 78.0f, EaseOutCubic(u)));
                ring_bw = 2;
                ring_opa = static_cast<lv_opa_t>(Lerp(160.0f, 0.0f, u));
                ring_y = 16;
            }
            lr = rr = std::min(lw, lh) * 0.5f;
        } else if (t < 0.72f) {
            // Bounce 2: smaller cheerful hop & soft settle
            float p = (t - 0.36f) / 0.36f;
            if (p < 0.72f) {
                float u = p / 0.72f;
                float arc = 4.0f * u * (1.0f - u);
                ly = ry = Lerp(16.0f, 8.0f, u) - arc * 38.0f;
                float stretch = std::fabs(1.0f - 2.0f * u);
                lw = rw = 24.0f - stretch * 4.0f;
                lh = rh = 24.0f + stretch * 7.0f;
            } else {
                float u = (p - 0.72f) / 0.28f;
                float s = std::sin(u * 3.1415926f);
                ly = ry = 8.0f + s * 2.0f;
                lw = rw = 24.0f + s * 8.0f;
                lh = rh = 24.0f - s * 6.0f;
                ring_vis = true;
                ring_d = static_cast<int32_t>(Lerp(28.0f, 64.0f, EaseOutCubic(u)));
                ring_bw = 2;
                ring_opa = static_cast<lv_opa_t>(Lerp(120.0f, 0.0f, u));
                ring_y = 8;
            }
            lr = rr = std::min(lw, lh) * 0.5f;
        } else if (t < 1.32f) {
            // Split into twin eyes with energetic overshoot & spring upright
            float p = (t - 0.72f) / 0.60f;
            float slide = EaseOutBack(std::min(1.0f, p / 0.78f));
            lx = -base_x * slide;
            rx =  base_x * slide;
            ly = ry = Lerp(8.0f, 0.0f, EaseOutCubic(std::min(1.0f, p / 0.55f)));

            if (p < 0.42f) {
                float u = EaseOutCubic(p / 0.42f);
                lw = rw = Lerp(24.0f, base_w * 1.12f, u);
                lh = rh = Lerp(24.0f, base_h * 0.54f, u);
            } else if (p < 0.76f) {
                float u = EaseOutBack((p - 0.42f) / 0.34f);
                lw = rw = Lerp(base_w * 1.12f, base_w * 0.94f, u);
                lh = rh = Lerp(base_h * 0.54f, base_h * 1.10f, u);
            } else {
                float u = EaseOutCubic((p - 0.76f) / 0.24f);
                lw = rw = Lerp(base_w * 0.94f, base_w, u);
                lh = rh = Lerp(base_h * 1.10f, base_h, u);
            }
            lr = rr = std::min(lw, lh) * 0.5f;
        } else if (t < 1.82f) {
            // Quick blink -> happy smiling eyes + blooming outer halo ring
            lx = -base_x;
            rx =  base_x;
            float p = (t - 1.32f) / 0.50f;
            if (p < 0.28f) {
                float u = p / 0.28f;
                float b = std::sin(u * 3.1415926f);
                lw = rw = base_w * (1.0f + 0.08f * b);
                lh = rh = Lerp(base_h, 12.0f, b);
                ly = ry = 3.0f * b;
                lr = rr = std::min(lw, lh) * 0.5f;
            } else {
                float u = (p - 0.28f) / 0.72f;
                float pop = EaseOutBack(std::min(1.0f, u / 0.45f));
                lw = rw = base_w * Lerp(1.0f, 1.10f, pop);
                lh = rh = base_h * Lerp(0.86f, 0.90f, pop);
                ly = ry = Lerp(0.0f, -3.0f, pop);
                lr = rr = base_r;
                smile = 0.68f * std::min(1.0f, u / 0.30f);

                ring_vis = true;
                ring_d = static_cast<int32_t>(Lerp(48.0f, 168.0f, EaseOutCubic(u)));
                ring_bw = 3;
                ring_opa = static_cast<lv_opa_t>(Lerp(180.0f, 0.0f, u));
                ring_y = -2;
            }
        } else {
            // Ease smoothly into neutral rest pose
            float u = EaseOutCubic((t - 1.82f) / (kBootDurationSec - 1.82f));
            lx = -base_x;
            rx =  base_x;
            ly = ry = Lerp(-3.0f, 0.0f, u);
            lw = rw = Lerp(base_w * 1.10f, base_w, u);
            lh = rh = Lerp(base_h * 0.90f, base_h, u);
            lr = rr = base_r;
            smile = Lerp(0.68f, 0.0f, u);
        }

        cur_.lx = lx; cur_.rx = rx;
        cur_.ly = ly; cur_.ry = ry;
        cur_.lw = lw; cur_.rw = rw;
        cur_.lh = lh; cur_.rh = rh;
        cur_.lrad = lr; cur_.rrad = rr;
        cur_.top_lid_l = cur_.top_lid_r = 0.0f;
        cur_.bot_smile_l = cur_.bot_smile_r = smile;

        ApplyEyeGeometry(left_eye_, left_top_lid_, left_bot_mask_,
                         cur_.lx, cur_.ly, cur_.lw, cur_.lh, cur_.lrad, 0.0f, cur_.bot_smile_l);
        ApplyEyeGeometry(right_eye_, right_top_lid_, right_bot_mask_,
                         cur_.rx, cur_.ry, cur_.rw, cur_.rh, cur_.rrad, 0.0f, cur_.bot_smile_r);
        UpdateBootRingUnlocked(ring_vis, ring_d, ring_opa, ring_bw, ring_y);

        if (style_ == PassportEyeStyle::kCloudViolet && cloud_wrap_) {
            float cb = std::sin(phase_ * 0.7f) * 3.0f;
            lv_obj_align(cloud_wrap_, LV_ALIGN_CENTER, 0, static_cast<int32_t>(std::lround(cb)) - 4);
        }
        return true;
    }


    struct ClockPalette {
        uint32_t bg;
        uint32_t digit_on;
        uint32_t digit_ghost;
        uint32_t muted;
        uint32_t accent;
        uint32_t track;
    };

    ClockPalette GetClockPalette() const {
        if (style_ == PassportEyeStyle::kLightClean) {
            return {0xF2EFE9, 0x1D2025, 0xE5E1D9, 0x7E8085, 0x4A5B70, 0xDDD8CF};
        }
        if (style_ == PassportEyeStyle::kCloudViolet) {
            return {0x25273D, 0xF1EFF8, 0x30334D, 0x9BA0BF, 0xCFC6EC, 0x3A3D5C};
        }
        if (style_ == PassportEyeStyle::kMono) {
            return {0x0A0A0B, 0xEAEAEF, 0x16161A, 0x686870, 0xC8C8CE, 0x202026};
        }
        // Midnight Slate (calm matte, ZERO neon!)
        return {0x0D1117, 0xE5E9F0, 0x161D26, 0x647084, 0x8EAEC9, 0x1D2632};
    }

    void ApplyClockThemeUnlocked() {
        if (!clock_stage_) return;
        ClockPalette pal = GetClockPalette();
        lv_obj_set_style_bg_color(clock_stage_, lv_color_hex(pal.bg), 0);
        if (clock_date_label_) lv_obj_set_style_text_color(clock_date_label_, lv_color_hex(pal.muted), 0);
        if (clock_bat_label_) lv_obj_set_style_text_color(clock_bat_label_, lv_color_hex(pal.muted), 0);
        if (clock_sec_track_) lv_obj_set_style_bg_color(clock_sec_track_, lv_color_hex(pal.track), 0);
        if (clock_sec_fill_) lv_obj_set_style_bg_color(clock_sec_fill_, lv_color_hex(pal.accent), 0);
        if (clock_footer_left_) lv_obj_set_style_text_color(clock_footer_left_, lv_color_hex(pal.muted), 0);
        if (clock_sec_label_) lv_obj_set_style_text_color(clock_sec_label_, lv_color_hex(pal.accent), 0);
    }

    // Segment bitmask: bit0=A(top), 1=B(tr), 2=C(br), 3=D(bot), 4=E(bl), 5=F(tl), 6=G(mid)
    void SetDigitSegmentsUnlocked(int slot, int value, const ClockPalette& pal) {
        static constexpr uint8_t kSegMask[10] = {
            0x3F, // 0
            0x06, // 1
            0x5B, // 2
            0x4F, // 3
            0x66, // 4
            0x6D, // 5
            0x7D, // 6
            0x07, // 7
            0x7F, // 8
            0x6F, // 9
        };
        uint8_t mask = (value >= 0 && value <= 9) ? kSegMask[value] : 0x40; // '-' if unsynced
        for (int s = 0; s < 7; ++s) {
            if (!clock_segs_[slot][s]) continue;
            bool on = (mask & (1u << s)) != 0;
            lv_obj_set_style_bg_color(clock_segs_[slot][s],
                                      lv_color_hex(on ? pal.digit_on : pal.digit_ghost), 0);
        }
    }

    void UpdateClockUiUnlocked(int64_t now_ms) {
        (void)now_ms;
        if (!clock_stage_) return;
        ClockPalette pal = GetClockPalette();
        ApplyClockThemeUnlocked();

        time_t now_t = time(nullptr);
        struct tm tm_info;
        bool valid = (localtime_r(&now_t, &tm_info) != nullptr && (tm_info.tm_year + 1900) >= 2024);

        static const char* kWk[7] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
        char date_buf[24];
        char bat_buf[16];
        char sec_buf[12];
        int sec = 0;

        if (valid) {
            int wd = std::clamp(tm_info.tm_wday, 0, 6);
            snprintf(date_buf, sizeof(date_buf), "%02d/%02d  %s", tm_info.tm_mon + 1, tm_info.tm_mday, kWk[wd]);
            SetDigitSegmentsUnlocked(0, tm_info.tm_hour / 10, pal);
            SetDigitSegmentsUnlocked(1, tm_info.tm_hour % 10, pal);
            SetDigitSegmentsUnlocked(2, tm_info.tm_min / 10, pal);
            SetDigitSegmentsUnlocked(3, tm_info.tm_min % 10, pal);
            sec = tm_info.tm_sec;
            snprintf(sec_buf, sizeof(sec_buf), "%02ds", sec);
        } else {
            snprintf(date_buf, sizeof(date_buf), "SYNCING");
            for (int i = 0; i < 4; ++i) SetDigitSegmentsUnlocked(i, -1, pal);
            snprintf(sec_buf, sizeof(sec_buf), "--s");
        }

        if (clock_bat_pct_ >= 0) {
            snprintf(bat_buf, sizeof(bat_buf), "%d%%", clock_bat_pct_);
        } else {
            snprintf(bat_buf, sizeof(bat_buf), "--%%");
        }

        lv_label_set_text(clock_date_label_, date_buf);
        lv_label_set_text(clock_bat_label_, bat_buf);
        lv_label_set_text(clock_sec_label_, sec_buf);

        int32_t fill_w = valid ? std::max<int32_t>(4, (sec * 162) / 59) : 28;
        lv_obj_set_size(clock_sec_fill_, fill_w, 2);

        if (has_cached_weather_) {
            char wb[32];
            snprintf(wb, sizeof(wb), "%dC  %s", cached_weather_temp_c_, cached_weather_cond_.c_str());
            lv_label_set_text(clock_footer_left_, wb);
        } else {
            lv_label_set_text(clock_footer_left_, clock_wifi_ok_ ? "WI-FI" : "OFFLINE");
        }
    }

    void OnAnimTick() {
        if (!eye_stage_ || flashlight_on_) {
            return;
        }
        if (emoji_box_ && lv_obj_has_flag(emoji_box_, LV_OBJ_FLAG_HIDDEN)) {
            return;
        }

        int64_t now = NowMs();
        phase_ += 0.10f;
        if (phase_ > 628.3f) {
            phase_ -= 628.3f;
        }

        if (trans_visible_ && now >= trans_until_ms_) {
            trans_visible_ = false;
            RefreshActiveStageUnlocked();
        }

        if (trans_visible_) {
            return;
        }

        if (weather_visible_ && now >= weather_until_ms_) {
            weather_visible_ = false;
            RefreshActiveStageUnlocked();
        }

        if (weather_visible_) {
            AnimateWeatherUnlocked();
            return;
        }

        if (timer_visible_) {
            if (timer_urgent_ && timer_arc_) {
                float p = 0.5f + 0.5f * std::sin(phase_ * 6.0f);
                lv_obj_set_style_arc_opa(timer_arc_, static_cast<lv_opa_t>(140 + p * 115), LV_PART_INDICATOR);
            } else if (timer_arc_) {
                lv_obj_set_style_arc_opa(timer_arc_, LV_OPA_COVER, LV_PART_INDICATOR);
            }
            return;
        }

        if (clock_visible_) {
            if (now - last_clock_update_ms_ >= 250) {
                last_clock_update_ms_ = now;
                UpdateClockUiUnlocked(now);
            }
            return;
        }

        if (boot_active_.load(std::memory_order_acquire)) {
            if (AdvanceBootAnimUnlocked(now)) {
                return;
            }
        }

        AdvanceDemo(now);

        if (now >= next_blink_ms_) {
            blink_end_ms_ = now + 135;
            next_blink_ms_ = now + 2400 + static_cast<int64_t>(NextRand() % 2400);
        }
        if (now >= next_glance_ms_) {
            int r = static_cast<int>(NextRand() % 5);
            if (r == 0) {
                glance_x_ = -11.0f; glance_y_ = -3.0f;
            } else if (r == 1) {
                glance_x_ = 11.0f;  glance_y_ = -3.0f;
            } else if (r == 2) {
                glance_x_ = 0.0f;   glance_y_ = -6.0f;
            } else {
                glance_x_ = 0.0f;   glance_y_ = 0.0f;
            }
            next_glance_ms_ = now + 2500 + static_cast<int64_t>(NextRand() % 3000);
        }

        target_ = ComputeTargetPose(now);
        float alpha = (now < blink_end_ms_) ? 0.58f : 0.24f;

        cur_.lx = Lerp(cur_.lx, target_.lx, alpha);
        cur_.ly = Lerp(cur_.ly, target_.ly, alpha);
        cur_.lw = Lerp(cur_.lw, target_.lw, alpha);
        cur_.lh = Lerp(cur_.lh, target_.lh, alpha);
        cur_.lrad = Lerp(cur_.lrad, target_.lrad, alpha);

        cur_.rx = Lerp(cur_.rx, target_.rx, alpha);
        cur_.ry = Lerp(cur_.ry, target_.ry, alpha);
        cur_.rw = Lerp(cur_.rw, target_.rw, alpha);
        cur_.rh = Lerp(cur_.rh, target_.rh, alpha);
        cur_.rrad = Lerp(cur_.rrad, target_.rrad, alpha);

        cur_.top_lid_l = Lerp(cur_.top_lid_l, target_.top_lid_l, 0.22f);
        cur_.top_lid_r = Lerp(cur_.top_lid_r, target_.top_lid_r, 0.22f);
        cur_.bot_smile_l = Lerp(cur_.bot_smile_l, target_.bot_smile_l, 0.22f);
        cur_.bot_smile_r = Lerp(cur_.bot_smile_r, target_.bot_smile_r, 0.22f);

        ApplyEyeGeometry(left_eye_, left_top_lid_, left_bot_mask_,
                         cur_.lx, cur_.ly, cur_.lw, cur_.lh, cur_.lrad,
                         cur_.top_lid_l, cur_.bot_smile_l);
        ApplyEyeGeometry(right_eye_, right_top_lid_, right_bot_mask_,
                         cur_.rx, cur_.ry, cur_.rw, cur_.rh, cur_.rrad,
                         cur_.top_lid_r, cur_.bot_smile_r);

        if (style_ == PassportEyeStyle::kCloudViolet && cloud_wrap_) {
            int32_t cy = static_cast<int32_t>(std::lround(target_.cloud_offset));
            lv_obj_align(cloud_wrap_, LV_ALIGN_CENTER, 0, cy - 4);
        }
    }

    static void AnimTimerCb(lv_timer_t* timer) {
        auto* self = static_cast<PassportEyeDisplay*>(lv_timer_get_user_data(timer));
        if (self) {
            self->OnAnimTick();
        }
    }

    lv_obj_t* MakeTransparentBox(lv_obj_t* parent, int32_t w, int32_t h) {
        lv_obj_t* o = lv_obj_create(parent);
        lv_obj_set_size(o, w, h);
        lv_obj_center(o);
        lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(o, 0, 0);
        lv_obj_set_style_pad_all(o, 0, 0);
        lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
        return o;
    }

    void BuildStages() {
        lv_obj_set_size(emoji_box_, 228, 264);
        lv_obj_align(emoji_box_, LV_ALIGN_CENTER, 0, 8);
        lv_obj_remove_flag(emoji_box_, LV_OBJ_FLAG_SCROLLABLE);

        if (emoji_label_) {
            lv_obj_add_flag(emoji_label_, LV_OBJ_FLAG_HIDDEN);
        }
        if (emoji_image_) {
            lv_obj_add_flag(emoji_image_, LV_OBJ_FLAG_HIDDEN);
        }

        // === Stage 1: Animated Eyes 2.0 ===
        eye_stage_ = MakeTransparentBox(emoji_box_, 200, 172);
        lv_obj_align(eye_stage_, LV_ALIGN_CENTER, 0, -24);

        cloud_wrap_ = MakeTransparentBox(eye_stage_, 190, 170);
        static const struct { int32_t x, y, d; uint32_t c1, c2; } kCloudLobes[5] = {
            {  0, -30, 86, 0xB4AAFF, 0x8B96FF },
            {-38, -10, 82, 0xA5A0FF, 0x8590FF },
            { 38, -10, 82, 0x9CA2FF, 0x808DFF },
            {-26,  24, 78, 0x939EFF, 0x7D8BFF },
            { 26,  24, 78, 0x8D9BFF, 0x7B8AFF },
        };
        for (int i = 0; i < 5; ++i) {
            lv_obj_t* lobe = lv_obj_create(cloud_wrap_);
            lv_obj_set_size(lobe, kCloudLobes[i].d, kCloudLobes[i].d);
            lv_obj_set_style_radius(lobe, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_border_width(lobe, 0, 0);
            lv_obj_set_style_bg_color(lobe, lv_color_hex(kCloudLobes[i].c1), 0);
            lv_obj_set_style_bg_grad_color(lobe, lv_color_hex(kCloudLobes[i].c2), 0);
            lv_obj_set_style_bg_grad_dir(lobe, LV_GRAD_DIR_VER, 0);
            lv_obj_align(lobe, LV_ALIGN_CENTER, kCloudLobes[i].x, kCloudLobes[i].y);
            cloud_lobes_[i] = lobe;
        }
        lv_obj_t* cloud_core = lv_obj_create(cloud_wrap_);
        lv_obj_set_size(cloud_core, 126, 108);
        lv_obj_set_style_radius(cloud_core, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(cloud_core, 0, 0);
        lv_obj_set_style_bg_color(cloud_core, lv_color_hex(0x7B88FF), 0);
        lv_obj_center(cloud_core);

        auto make_pill = [&](lv_obj_t* parent) {
            lv_obj_t* o = lv_obj_create(parent);
            lv_obj_set_style_border_width(o, 0, 0);
            lv_obj_set_style_pad_all(o, 0, 0);
            lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
            return o;
        };

        boot_ring_ = lv_obj_create(eye_stage_);
        lv_obj_set_size(boot_ring_, 40, 40);
        lv_obj_center(boot_ring_);
        lv_obj_set_style_radius(boot_ring_, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(boot_ring_, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(boot_ring_, 2, 0);
        lv_obj_set_style_border_color(boot_ring_, lv_color_hex(0x38F4FF), 0);
        lv_obj_set_style_border_opa(boot_ring_, LV_OPA_TRANSP, 0);
        lv_obj_set_style_pad_all(boot_ring_, 0, 0);
        lv_obj_remove_flag(boot_ring_, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(boot_ring_, LV_OBJ_FLAG_HIDDEN);

        left_eye_ = make_pill(eye_stage_);
        right_eye_ = make_pill(eye_stage_);

        left_top_lid_ = make_pill(eye_stage_);
        right_top_lid_ = make_pill(eye_stage_);
        left_bot_mask_ = make_pill(eye_stage_);
        right_bot_mask_ = make_pill(eye_stage_);

        // === Stage 2: Timer / Pomodoro Arc Ring ===
        timer_stage_ = MakeTransparentBox(emoji_box_, 200, 172);
        lv_obj_align(timer_stage_, LV_ALIGN_CENTER, 0, -24);
        timer_arc_ = lv_arc_create(timer_stage_);
        lv_obj_set_size(timer_arc_, 148, 148);
        lv_obj_center(timer_arc_);
        lv_arc_set_rotation(timer_arc_, 270);
        lv_arc_set_bg_angles(timer_arc_, 0, 360);
        lv_arc_set_range(timer_arc_, 0, 1000);
        lv_arc_set_value(timer_arc_, 1000);
        lv_obj_set_style_arc_width(timer_arc_, 10, LV_PART_MAIN);
        lv_obj_set_style_arc_width(timer_arc_, 10, LV_PART_INDICATOR);
        lv_obj_set_style_arc_rounded(timer_arc_, true, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(timer_arc_, lv_color_hex(0x1B2636), LV_PART_MAIN);
        lv_obj_set_style_arc_color(timer_arc_, lv_color_hex(0x35F2FF), LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(timer_arc_, LV_OPA_TRANSP, LV_PART_KNOB);
        lv_obj_set_style_pad_all(timer_arc_, 0, LV_PART_KNOB);
        lv_obj_remove_flag(timer_arc_, LV_OBJ_FLAG_CLICKABLE);

        timer_mode_label_ = lv_label_create(timer_stage_);
        lv_obj_set_style_text_font(timer_mode_label_, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(timer_mode_label_, lv_color_hex(0x35F2FF), 0);
        lv_label_set_text(timer_mode_label_, "TIMER");
        lv_obj_align(timer_mode_label_, LV_ALIGN_CENTER, 0, -32);

        timer_time_label_ = lv_label_create(timer_stage_);
        lv_obj_set_style_text_font(timer_time_label_, &lv_font_montserrat_36, 0);
        lv_obj_set_style_text_color(timer_time_label_, lv_color_hex(0xFFFFFF), 0);
        lv_label_set_text(timer_time_label_, "00:00");
        lv_obj_align(timer_time_label_, LV_ALIGN_CENTER, 0, 2);

        timer_sub_label_ = lv_label_create(timer_stage_);
        lv_obj_set_style_text_font(timer_sub_label_, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(timer_sub_label_, lv_color_hex(0x9BB0C9), 0);
        lv_label_set_text(timer_sub_label_, "COUNTDOWN");
        lv_obj_align(timer_sub_label_, LV_ALIGN_CENTER, 0, 34);

        lv_obj_add_flag(timer_stage_, LV_OBJ_FLAG_HIDDEN);

        // === Stage 3: Animated Weather Card ===
        weather_stage_ = MakeTransparentBox(emoji_box_, 200, 172);
        lv_obj_align(weather_stage_, LV_ALIGN_CENTER, 0, -24);

        w_icon_box_ = MakeTransparentBox(weather_stage_, 110, 74);
        lv_obj_align(w_icon_box_, LV_ALIGN_CENTER, 0, -46);

        w_sun_glow_ = make_pill(w_icon_box_);
        lv_obj_set_size(w_sun_glow_, 56, 56);
        lv_obj_set_style_radius(w_sun_glow_, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(w_sun_glow_, lv_color_hex(0xFFAE2B), 0);
        lv_obj_set_style_bg_opa(w_sun_glow_, LV_OPA_30, 0);
        lv_obj_align(w_sun_glow_, LV_ALIGN_CENTER, 0, 0);

        w_sun_core_ = make_pill(w_icon_box_);
        lv_obj_set_size(w_sun_core_, 34, 34);
        lv_obj_set_style_radius(w_sun_core_, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(w_sun_core_, lv_color_hex(0xFFD94A), 0);
        lv_obj_set_style_bg_grad_color(w_sun_core_, lv_color_hex(0xFF961F), 0);
        lv_obj_set_style_bg_grad_dir(w_sun_core_, LV_GRAD_DIR_VER, 0);
        lv_obj_align(w_sun_core_, LV_ALIGN_CENTER, 0, 0);

        w_cloud_a_ = make_pill(w_icon_box_);
        lv_obj_set_size(w_cloud_a_, 62, 26);
        lv_obj_set_style_radius(w_cloud_a_, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(w_cloud_a_, lv_color_hex(0xF5F8FF), 0);
        lv_obj_align(w_cloud_a_, LV_ALIGN_CENTER, -6, 6);

        w_cloud_b_ = make_pill(w_icon_box_);
        lv_obj_set_size(w_cloud_b_, 40, 32);
        lv_obj_set_style_radius(w_cloud_b_, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(w_cloud_b_, lv_color_hex(0xF5F8FF), 0);
        lv_obj_align(w_cloud_b_, LV_ALIGN_CENTER, 10, -4);

        for (int i = 0; i < 3; ++i) {
            lv_obj_t* d = make_pill(w_icon_box_);
            lv_obj_set_size(d, 5, 12);
            lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(d, lv_color_hex(0x4EE8FF), 0);
            lv_obj_align(d, LV_ALIGN_CENTER, (i - 1) * 16, 22);
            lv_obj_add_flag(d, LV_OBJ_FLAG_HIDDEN);
            w_drops_[i] = d;
        }

        w_bolt_ = make_pill(w_icon_box_);
        lv_obj_set_size(w_bolt_, 8, 22);
        lv_obj_set_style_radius(w_bolt_, 3, 0);
        lv_obj_set_style_bg_color(w_bolt_, lv_color_hex(0xFFE95A), 0);
        lv_obj_align(w_bolt_, LV_ALIGN_CENTER, 0, 20);
        lv_obj_add_flag(w_bolt_, LV_OBJ_FLAG_HIDDEN);

        // Temperature row (hollow circle dot for degree symbol — zero missing glyph risk)
        lv_obj_t* temp_row = MakeTransparentBox(weather_stage_, 160, 44);
        lv_obj_set_flex_flow(temp_row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(temp_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(temp_row, 2, 0);
        lv_obj_align(temp_row, LV_ALIGN_CENTER, 0, 4);

        w_temp_label_ = lv_label_create(temp_row);
        lv_obj_set_style_text_font(w_temp_label_, &lv_font_montserrat_36, 0);
        lv_obj_set_style_text_color(w_temp_label_, lv_color_hex(0xFFFFFF), 0);
        lv_label_set_text(w_temp_label_, "20");

        w_deg_dot_ = lv_obj_create(temp_row);
        lv_obj_set_size(w_deg_dot_, 8, 8);
        lv_obj_set_style_radius(w_deg_dot_, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(w_deg_dot_, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(w_deg_dot_, 2, 0);
        lv_obj_set_style_border_color(w_deg_dot_, lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_style_margin_top(w_deg_dot_, 6, 0);
        lv_obj_remove_flag(w_deg_dot_, LV_OBJ_FLAG_SCROLLABLE);

        w_unit_label_ = lv_label_create(temp_row);
        lv_obj_set_style_text_font(w_unit_label_, &lv_font_montserrat_20, 0);
        lv_obj_set_style_text_color(w_unit_label_, lv_color_hex(0x9BB0C9), 0);
        lv_obj_set_style_margin_top(w_unit_label_, 6, 0);
        lv_label_set_text(w_unit_label_, "C");

        // City & condition label (inherits default theme CJK font)
        w_city_label_ = lv_label_create(weather_stage_);
        lv_obj_set_style_text_color(w_city_label_, lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_style_text_align(w_city_label_, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_text(w_city_label_, "台北 多雲");
        lv_obj_align(w_city_label_, LV_ALIGN_CENTER, 0, 36);

        w_range_pill_ = lv_obj_create(weather_stage_);
        lv_obj_set_size(w_range_pill_, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_style_radius(w_range_pill_, 12, 0);
        lv_obj_set_style_pad_hor(w_range_pill_, 12, 0);
        lv_obj_set_style_pad_ver(w_range_pill_, 3, 0);
        lv_obj_set_style_border_width(w_range_pill_, 0, 0);
        lv_obj_set_style_bg_color(w_range_pill_, lv_color_hex(0x162232), 0);
        lv_obj_remove_flag(w_range_pill_, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_align(w_range_pill_, LV_ALIGN_CENTER, 0, 62);

        w_range_label_ = lv_label_create(w_range_pill_);
        lv_obj_set_style_text_font(w_range_label_, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(w_range_label_, lv_color_hex(0xFFFFFF), 0);
        lv_label_set_text(w_range_label_, "H 22   L 15");

        lv_obj_add_flag(weather_stage_, LV_OBJ_FLAG_HIDDEN);

        // === Stage 4: Bilingual Translation Big-Text Card (228x264 full card, no subtitle overlap) ===
        trans_stage_ = MakeTransparentBox(emoji_box_, 228, 264);
        lv_obj_set_flex_flow(trans_stage_, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(trans_stage_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(trans_stage_, 8, 0);
        lv_obj_set_style_pad_ver(trans_stage_, 6, 0);
        lv_obj_set_style_pad_hor(trans_stage_, 4, 0);

        trans_lang_pill_ = lv_obj_create(trans_stage_);
        lv_obj_set_size(trans_lang_pill_, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_style_max_width(trans_lang_pill_, 210, 0);
        lv_obj_set_style_radius(trans_lang_pill_, 10, 0);
        lv_obj_set_style_pad_hor(trans_lang_pill_, 8, 0);
        lv_obj_set_style_pad_ver(trans_lang_pill_, 2, 0);
        lv_obj_set_style_border_width(trans_lang_pill_, 0, 0);
        lv_obj_set_style_bg_color(trans_lang_pill_, lv_color_hex(0x162232), 0);
        lv_obj_remove_flag(trans_lang_pill_, LV_OBJ_FLAG_SCROLLABLE);

        trans_lang_label_ = lv_label_create(trans_lang_pill_);
        lv_label_set_long_mode(trans_lang_label_, LV_LABEL_LONG_DOT);
        lv_obj_set_style_max_width(trans_lang_label_, 192, 0);
        lv_obj_set_style_text_font(trans_lang_label_, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(trans_lang_label_, lv_color_hex(0x35F2FF), 0);
        lv_label_set_text(trans_lang_label_, "TRANSLATE");

        trans_main_label_ = lv_label_create(trans_stage_);
        lv_obj_set_width(trans_main_label_, 220);
        lv_label_set_long_mode(trans_main_label_, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(trans_main_label_, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_line_space(trans_main_label_, 2, 0);
        lv_obj_set_style_text_color(trans_main_label_, lv_color_hex(0xFFFFFF), 0);
        lv_label_set_text(trans_main_label_, "");

        trans_div_ = lv_obj_create(trans_stage_);
        lv_obj_set_size(trans_div_, 120, 1);
        lv_obj_set_style_border_width(trans_div_, 0, 0);
        lv_obj_set_style_pad_all(trans_div_, 0, 0);
        lv_obj_set_style_bg_color(trans_div_, lv_color_hex(0x28405C), 0);

        trans_zh_label_ = lv_label_create(trans_stage_);
        lv_obj_set_width(trans_zh_label_, 220);
        lv_label_set_long_mode(trans_zh_label_, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(trans_zh_label_, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_line_space(trans_zh_label_, 2, 0);
        lv_obj_set_style_text_color(trans_zh_label_, lv_color_hex(0xFFFFFF), 0);
        lv_label_set_text(trans_zh_label_, "");

        trans_sub_label_ = lv_label_create(trans_stage_);
        lv_obj_set_width(trans_sub_label_, 220);
        lv_label_set_long_mode(trans_sub_label_, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(trans_sub_label_, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_line_space(trans_sub_label_, 1, 0);
        lv_obj_set_style_text_color(trans_sub_label_, lv_color_hex(0x9BB0C9), 0);
        lv_label_set_text(trans_sub_label_, "");

        lv_obj_add_flag(trans_stage_, LV_OBJ_FLAG_HIDDEN);

        // === Stage 5: Full-bleed Matte Minimalist Desk Clock (240x320) ===
        clock_stage_ = lv_obj_create(lv_screen_active());
        lv_obj_set_size(clock_stage_, LV_HOR_RES, LV_VER_RES);
        lv_obj_set_pos(clock_stage_, 0, 0);
        lv_obj_set_style_radius(clock_stage_, 0, 0);
        lv_obj_set_style_border_width(clock_stage_, 0, 0);
        lv_obj_set_style_pad_all(clock_stage_, 0, 0);
        lv_obj_set_style_bg_color(clock_stage_, lv_color_hex(0x0D1117), 0);
        lv_obj_set_style_bg_opa(clock_stage_, LV_OPA_COVER, 0);
        lv_obj_remove_flag(clock_stage_, LV_OBJ_FLAG_SCROLLABLE);

        // Top quiet header (date left, battery right)
        clock_date_label_ = lv_label_create(clock_stage_);
        lv_obj_set_style_text_font(clock_date_label_, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(clock_date_label_, lv_color_hex(0x647084), 0);
        lv_label_set_text(clock_date_label_, "SYNCING");
        lv_obj_align(clock_date_label_, LV_ALIGN_TOP_LEFT, 24, 18);

        clock_bat_label_ = lv_label_create(clock_stage_);
        lv_obj_set_style_text_font(clock_bat_label_, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(clock_bat_label_, lv_color_hex(0x647084), 0);
        lv_label_set_text(clock_bat_label_, "--%");
        lv_obj_align(clock_bat_label_, LV_ALIGN_TOP_RIGHT, -24, 18);

        // Giant crisp geometric digits: 72x98 each, 13px rounded capsule stroke, 18px gap
        // Total block width = 72 + 18 + 72 = 162 px (centered: x0 = 39)
        const int32_t dw = 72;
        const int32_t dh = 98;
        const int32_t st = 13;
        const int32_t hpad = 3;
        const int32_t vseg_h = (dh - 3 * st) / 2 + 2;
        const int32_t hseg_w = dw - 2 * hpad - 6;
        const int32_t slot_x[4] = {39, 129, 39, 129};
        const int32_t slot_y[4] = {48, 48, 170, 170};

        for (int slot = 0; slot < 4; ++slot) {
            int32_t ox = slot_x[slot];
            int32_t oy = slot_y[slot];
            struct SegRect { int32_t x, y, w, h; } rects[7] = {
                {ox + hpad + 3, oy,                       hseg_w, st},     // A top
                {ox + dw - st,  oy + st - 1,              st,     vseg_h}, // B top-right
                {ox + dw - st,  oy + dh / 2 + 5,          st,     vseg_h}, // C bot-right
                {ox + hpad + 3, oy + dh - st,             hseg_w, st},     // D bot
                {ox,            oy + dh / 2 + 5,          st,     vseg_h}, // E bot-left
                {ox,            oy + st - 1,              st,     vseg_h}, // F top-left
                {ox + hpad + 3, oy + (dh - st) / 2,       hseg_w, st},     // G mid
            };
            for (int s = 0; s < 7; ++s) {
                lv_obj_t* seg = lv_obj_create(clock_stage_);
                lv_obj_set_pos(seg, rects[s].x, rects[s].y);
                lv_obj_set_size(seg, rects[s].w, rects[s].h);
                lv_obj_set_style_radius(seg, st / 2, 0);
                lv_obj_set_style_border_width(seg, 0, 0);
                lv_obj_set_style_pad_all(seg, 0, 0);
                lv_obj_set_style_bg_color(seg, lv_color_hex(0x161D26), 0);
                lv_obj_remove_flag(seg, LV_OBJ_FLAG_SCROLLABLE);
                clock_segs_[slot][s] = seg;
            }
        }

        // Sleek 162x2 hairline seconds progress bar cleanly dividing HH and MM
        clock_sec_track_ = lv_obj_create(clock_stage_);
        lv_obj_set_pos(clock_sec_track_, 39, 157);
        lv_obj_set_size(clock_sec_track_, 162, 2);
        lv_obj_set_style_radius(clock_sec_track_, 1, 0);
        lv_obj_set_style_border_width(clock_sec_track_, 0, 0);
        lv_obj_set_style_pad_all(clock_sec_track_, 0, 0);
        lv_obj_set_style_bg_color(clock_sec_track_, lv_color_hex(0x1D2632), 0);
        lv_obj_remove_flag(clock_sec_track_, LV_OBJ_FLAG_SCROLLABLE);

        clock_sec_fill_ = lv_obj_create(clock_sec_track_);
        lv_obj_set_pos(clock_sec_fill_, 0, 0);
        lv_obj_set_size(clock_sec_fill_, 28, 2);
        lv_obj_set_style_radius(clock_sec_fill_, 1, 0);
        lv_obj_set_style_border_width(clock_sec_fill_, 0, 0);
        lv_obj_set_style_pad_all(clock_sec_fill_, 0, 0);
        lv_obj_set_style_bg_color(clock_sec_fill_, lv_color_hex(0x8EAEC9), 0);
        lv_obj_remove_flag(clock_sec_fill_, LV_OBJ_FLAG_SCROLLABLE);

        // Bottom quiet metadata row
        clock_footer_left_ = lv_label_create(clock_stage_);
        lv_obj_set_style_text_font(clock_footer_left_, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(clock_footer_left_, lv_color_hex(0x647084), 0);
        lv_label_set_text(clock_footer_left_, "WI-FI");
        lv_obj_align(clock_footer_left_, LV_ALIGN_BOTTOM_LEFT, 24, -18);

        clock_sec_label_ = lv_label_create(clock_stage_);
        lv_obj_set_style_text_font(clock_sec_label_, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(clock_sec_label_, lv_color_hex(0x8EAEC9), 0);
        lv_label_set_text(clock_sec_label_, "00s");
        lv_obj_align(clock_sec_label_, LV_ALIGN_BOTTOM_RIGHT, -24, -18);

        lv_obj_add_flag(clock_stage_, LV_OBJ_FLAG_HIDDEN);

        // Fullscreen white flashlight overlay
        flashlight_overlay_ = lv_obj_create(lv_screen_active());
        lv_obj_set_size(flashlight_overlay_, LV_HOR_RES, LV_VER_RES);
        lv_obj_center(flashlight_overlay_);
        lv_obj_set_style_radius(flashlight_overlay_, 0, 0);
        lv_obj_set_style_border_width(flashlight_overlay_, 0, 0);
        lv_obj_set_style_bg_color(flashlight_overlay_, lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_style_bg_opa(flashlight_overlay_, LV_OPA_COVER, 0);
        lv_obj_add_flag(flashlight_overlay_, LV_OBJ_FLAG_HIDDEN);

        next_blink_ms_ = NowMs() + 1800;
        next_glance_ms_ = NowMs() + 2600;
        boot_start_ms_ = NowMs();
        boot_skip_requested_.store(false, std::memory_order_release);
        boot_active_.store(true, std::memory_order_release);
        ApplyVisualsUnlocked();
        // Draw frame 0 immediately so there's no flash of static idle eyes on power-on.
        AdvanceBootAnimUnlocked(boot_start_ms_);

        if (!anim_timer_) {
            anim_timer_ = lv_timer_create(AnimTimerCb, 33, this);
        }
    }

public:
    PassportEyeDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel,
                       int width, int height, int offset_x, int offset_y,
                       bool mirror_x, bool mirror_y, bool swap_xy)
        : SpiLcdDisplay(panel_io, panel, width, height, offset_x, offset_y,
                        mirror_x, mirror_y, swap_xy) {}

    ~PassportEyeDisplay() {
        if (anim_timer_) {
            lv_timer_delete(anim_timer_);
            anim_timer_ = nullptr;
        }
    }

    void SetupUI() override {
        SpiLcdDisplay::SetupUI();
        DisplayLockGuard lock(this);
        BuildStages();
    }

    bool SetEmotion(const char* emotion) override {
        if (!setup_ui_called_) {
            return false;
        }
        DisplayLockGuard lock(this);
        if (emotion != nullptr && emotion[0] != '\0') {
            emotion_ = emotion;
        } else {
            emotion_ = "neutral";
        }
        if (emoji_label_) {
            lv_obj_add_flag(emoji_label_, LV_OBJ_FLAG_HIDDEN);
        }
        if (emoji_image_) {
            lv_obj_add_flag(emoji_image_, LV_OBJ_FLAG_HIDDEN);
        }
        ApplyPaletteForEmotion();
        return true;
    }

    void SetChatMessage(const char* role, const char* content) override {
        SpiLcdDisplay::SetChatMessage(role, content);
        if (!setup_ui_called_ || !trans_visible_ || !bottom_bar_) {
            return;
        }
        DisplayLockGuard lock(this);
        lv_obj_add_flag(bottom_bar_, LV_OBJ_FLAG_HIDDEN);
    }

    void SetTheme(Theme* theme) override {
        LcdDisplay::SetTheme(theme);
        if (!setup_ui_called_ || !eye_stage_) {
            return;
        }
        DisplayLockGuard lock(this);
        if (theme != nullptr) {
            if (theme->name() == "light") {
                style_ = PassportEyeStyle::kLightClean;
            } else if (style_ == PassportEyeStyle::kLightClean) {
                style_ = PassportEyeStyle::kCyberCyan;
            }
        }
        ApplyVisualsUnlocked();
    }

    std::string CycleEyeStyle() {
        if (style_ == PassportEyeStyle::kCyberCyan) {
            style_ = PassportEyeStyle::kCloudViolet;
        } else if (style_ == PassportEyeStyle::kCloudViolet) {
            style_ = PassportEyeStyle::kLightClean;
        } else if (style_ == PassportEyeStyle::kLightClean) {
            style_ = PassportEyeStyle::kMono;
        } else {
            style_ = PassportEyeStyle::kCyberCyan;
        }
        SyncThemeAndVisuals();
        return GetStyleName();
    }

    bool SetEyeStyleByName(const std::string& name) {
        if (name == "cyber" || name == "cyan" || name == "dark") {
            style_ = PassportEyeStyle::kCyberCyan;
        } else if (name == "cloud" || name == "violet" || name == "purple") {
            style_ = PassportEyeStyle::kCloudViolet;
        } else if (name == "light" || name == "day") {
            style_ = PassportEyeStyle::kLightClean;
        } else if (name == "mono" || name == "bw" || name == "gray" || name == "grey" ||
                   name == "monochrome" || name == "blackwhite") {
            style_ = PassportEyeStyle::kMono;
        } else {
            return false;
        }
        SyncThemeAndVisuals();
        return true;
    }

    void SkipBootAnimation() {
        if (boot_active_.load(std::memory_order_acquire)) {
            boot_skip_requested_.store(true, std::memory_order_release);
        }
    }

    void ReplayBootAnimation() {
        DisplayLockGuard lock(this);
        boot_start_ms_ = NowMs();
        boot_skip_requested_.store(false, std::memory_order_release);
        boot_active_.store(true, std::memory_order_release);
        AdvanceBootAnimUnlocked(boot_start_ms_);
    }

    std::string GetStyleName() const {
        switch (style_) {
            case PassportEyeStyle::kCyberCyan: return "cyber";
            case PassportEyeStyle::kCloudViolet: return "cloud";
            case PassportEyeStyle::kLightClean: return "light";
            case PassportEyeStyle::kMono: return "mono";
        }
        return "cyber";
    }

    void StartEmotionDemo() {
        DisplayLockGuard lock(this);
        trans_visible_ = false;
        weather_visible_ = false;
        demo_saved_style_ = style_;
        demo_active_ = true;
        demo_step_ = 0;
        demo_next_ms_ = NowMs();
        RefreshActiveStageUnlocked();
    }

    bool IsFlashlightOn() const {
        return flashlight_on_;
    }

    void SetFlashlight(bool on) {
        DisplayLockGuard lock(this);
        flashlight_on_ = on;
        if (!flashlight_overlay_) {
            return;
        }
        if (on) {
            lv_obj_clear_flag(flashlight_overlay_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(flashlight_overlay_);
        } else {
            lv_obj_add_flag(flashlight_overlay_, LV_OBJ_FLAG_HIDDEN);
        }
    }

    void UpdateTimerVisual(bool visible, int remaining_sec, int total_sec, const std::string& mode) {
        if (!setup_ui_called_ || !timer_stage_ || !timer_arc_) {
            return;
        }
        DisplayLockGuard lock(this);
        timer_visible_ = visible;
        if (!visible) {
            timer_urgent_ = false;
            RefreshActiveStageUnlocked();
            return;
        }
        if (remaining_sec < 0) remaining_sec = 0;
        if (total_sec < 1) total_sec = 1;

        int32_t arc_val = std::clamp<int32_t>((remaining_sec * 1000) / total_sec, 0, 1000);
        lv_arc_set_value(timer_arc_, arc_val);

        int mins = remaining_sec / 60;
        int secs = remaining_sec % 60;
        char tbuf[16];
        snprintf(tbuf, sizeof(tbuf), "%02d:%02d", mins, secs);
        lv_label_set_text(timer_time_label_, tbuf);

        timer_urgent_ = (remaining_sec <= 10 && remaining_sec > 0);
        const char* mode_title = "TIMER";
        const char* mode_sub = "COUNTDOWN";
        uint32_t accent = 0x35F2FF;

        if (mode == "pomodoro_focus") {
            mode_title = "POMODORO";
            mode_sub = "FOCUS";
            accent = 0xFF5A4E;
        } else if (mode == "pomodoro_break") {
            mode_title = "BREAK";
            mode_sub = "RELAX";
            accent = 0x34E89E;
        }
        if (timer_urgent_) {
            accent = 0xFF4522;
        }
        timer_accent_hex_ = accent;

        lv_label_set_text(timer_mode_label_, mode_title);
        lv_label_set_text(timer_sub_label_, mode_sub);
        lv_obj_set_style_text_color(timer_mode_label_, lv_color_hex(accent), 0);
        lv_obj_set_style_arc_color(timer_arc_, lv_color_hex(accent), LV_PART_INDICATOR);
        ApplyTextContrastForStyleUnlocked();
        RefreshActiveStageUnlocked();
    }

    void ShowWeatherVisual(const std::string& city, int temp_c, const std::string& condition,
                           int high_c, int low_c, int duration_ms = 15000) {
        if (!setup_ui_called_ || !weather_stage_) {
            return;
        }
        DisplayLockGuard lock(this);
        std::string cond_zh;
        weather_kind_ = ParseWeatherKind(condition, &cond_zh);
        ConfigureWeatherVisualUnlocked();

        char temp_buf[16];
        snprintf(temp_buf, sizeof(temp_buf), "%d", temp_c);
        lv_label_set_text(w_temp_label_, temp_buf);

        std::string city_line = city.empty() ? cond_zh : (city + " " + cond_zh);
        lv_label_set_text(w_city_label_, city_line.c_str());

        char range_buf[32];
        snprintf(range_buf, sizeof(range_buf), "H %d   L %d", high_c, low_c);
        lv_label_set_text(w_range_label_, range_buf);

        has_cached_weather_ = true;
        cached_weather_temp_c_ = temp_c;
        cached_weather_cond_ = cond_zh;
        ApplyTextContrastForStyleUnlocked();
        trans_visible_ = false;
        weather_visible_ = true;
        weather_until_ms_ = NowMs() + std::max(3000, duration_ms);
        RefreshActiveStageUnlocked();
    }

    bool DismissWeatherVisual() {
        if (!setup_ui_called_ || !weather_visible_) {
            return false;
        }
        DisplayLockGuard lock(this);
        weather_visible_ = false;
        RefreshActiveStageUnlocked();
        return true;
    }

    bool IsTranslationVisible() const {
        return trans_visible_;
    }

    void ShowTranslationVisual(const std::string& lang_pair, const std::string& translated,
                               const std::string& chinese, const std::string& reading,
                               int duration_ms = 10000) {
        if (!setup_ui_called_ || !trans_stage_) {
            return;
        }
        DisplayLockGuard lock(this);
        const lv_font_t* cjk_font = nullptr;
        if (current_theme_ != nullptr) {
            auto* lt = static_cast<LvglTheme*>(current_theme_);
            if (lt && lt->text_font()) {
                cjk_font = lt->text_font()->font();
            }
        }

        std::string badge = lang_pair.empty() ? "TRANSLATE" : lang_pair;
        if (IsPureAscii(badge)) {
            lv_obj_set_style_text_font(trans_lang_label_, &lv_font_montserrat_14, 0);
        } else if (cjk_font) {
            lv_obj_set_style_text_font(trans_lang_label_, cjk_font, 0);
        } else {
            lv_obj_remove_local_style_prop(trans_lang_label_, LV_STYLE_TEXT_FONT, 0);
        }
        lv_label_set_text(trans_lang_label_, badge.c_str());

        bool main_ascii = IsPureAscii(translated);
        if (main_ascii) {
            lv_obj_set_style_text_font(trans_main_label_,
                                       translated.size() <= 26 ? &lv_font_montserrat_20
                                                               : &lv_font_montserrat_14,
                                       0);
        } else if (cjk_font) {
            lv_obj_set_style_text_font(trans_main_label_, cjk_font, 0);
        } else {
            lv_obj_remove_local_style_prop(trans_main_label_, LV_STYLE_TEXT_FONT, 0);
        }
        lv_label_set_long_mode(trans_main_label_, LV_LABEL_LONG_WRAP);
        lv_obj_set_height(trans_main_label_, LV_SIZE_CONTENT);
        lv_label_set_text(trans_main_label_, translated.c_str());

        bool has_zh = !chinese.empty();
        bool has_reading = !reading.empty();
        if (has_zh || has_reading) {
            lv_obj_clear_flag(trans_div_, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(trans_div_, LV_OBJ_FLAG_HIDDEN);
        }

        if (has_zh) {
            if (cjk_font) {
                lv_obj_set_style_text_font(trans_zh_label_, cjk_font, 0);
            } else {
                lv_obj_remove_local_style_prop(trans_zh_label_, LV_STYLE_TEXT_FONT, 0);
            }
            lv_label_set_text(trans_zh_label_, chinese.c_str());
            lv_obj_clear_flag(trans_zh_label_, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(trans_zh_label_, LV_OBJ_FLAG_HIDDEN);
        }

        if (has_reading) {
            if (IsPureAscii(reading)) {
                lv_obj_set_style_text_font(trans_sub_label_, &lv_font_montserrat_14, 0);
            } else if (cjk_font) {
                lv_obj_set_style_text_font(trans_sub_label_, cjk_font, 0);
            } else {
                lv_obj_remove_local_style_prop(trans_sub_label_, LV_STYLE_TEXT_FONT, 0);
            }
            lv_label_set_text(trans_sub_label_, reading.c_str());
            lv_obj_clear_flag(trans_sub_label_, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(trans_sub_label_, LV_OBJ_FLAG_HIDDEN);
        }

        lv_label_set_long_mode(trans_zh_label_, LV_LABEL_LONG_WRAP);
        lv_obj_set_height(trans_zh_label_, LV_SIZE_CONTENT);
        lv_label_set_long_mode(trans_sub_label_, LV_LABEL_LONG_WRAP);
        lv_obj_set_height(trans_sub_label_, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_row(trans_stage_, 8, 0);
        lv_obj_set_style_pad_ver(trans_stage_, 6, 0);

        ApplyTextContrastForStyleUnlocked();
        weather_visible_ = false;
        trans_visible_ = true;
        trans_until_ms_ = NowMs() + std::clamp(duration_ms, 5000, 25000);
        RefreshActiveStageUnlocked();

        // Post-layout auto-fit: prevent vertical clipping on long sentences
        lv_obj_update_layout(trans_stage_);
        auto total_content_h = [&]() {
            int32_t sum = 0;
            int vis = 0;
            uint32_t cnt = lv_obj_get_child_count(trans_stage_);
            for (uint32_t i = 0; i < cnt; ++i) {
                lv_obj_t* ch = lv_obj_get_child(trans_stage_, i);
                if (!lv_obj_has_flag(ch, LV_OBJ_FLAG_HIDDEN)) {
                    sum += lv_obj_get_height(ch);
                    vis++;
                }
            }
            int32_t gap = lv_obj_get_style_pad_row(trans_stage_, LV_PART_MAIN);
            int32_t pv = lv_obj_get_style_pad_top(trans_stage_, LV_PART_MAIN) +
                         lv_obj_get_style_pad_bottom(trans_stage_, LV_PART_MAIN);
            return sum + (vis > 1 ? (vis - 1) * gap : 0) + pv;
        };

        int32_t dbg_h0 = total_content_h();
        ESP_LOGI("TransCard", "pair='%s' trans='%s'(%u) zh='%s'(%u) read='%s'(%u) h0=%ld main=%ldx%ld zh=%ldx%ld sub=%ldx%ld",
                 badge.c_str(), translated.c_str(), (unsigned)translated.size(),
                 chinese.c_str(), (unsigned)chinese.size(),
                 reading.c_str(), (unsigned)reading.size(),
                 (long)dbg_h0,
                 (long)lv_obj_get_width(trans_main_label_), (long)lv_obj_get_height(trans_main_label_),
                 (long)lv_obj_get_width(trans_zh_label_), (long)lv_obj_get_height(trans_zh_label_),
                 (long)lv_obj_get_width(trans_sub_label_), (long)lv_obj_get_height(trans_sub_label_));
        if (dbg_h0 > 254) {
            lv_obj_set_style_pad_row(trans_stage_, 4, 0);
            lv_obj_set_style_pad_ver(trans_stage_, 4, 0);
            if (main_ascii) {
                lv_obj_set_style_text_font(trans_main_label_, &lv_font_montserrat_14, 0);
            }
            lv_obj_update_layout(trans_stage_);
        }
        if (total_content_h() > 254) {
            lv_label_set_long_mode(trans_main_label_, LV_LABEL_LONG_DOT);
            lv_obj_set_height(trans_main_label_, 84);
            if (has_zh) {
                lv_label_set_long_mode(trans_zh_label_, LV_LABEL_LONG_DOT);
                lv_obj_set_height(trans_zh_label_, 76);
            }
            if (has_reading) {
                lv_label_set_long_mode(trans_sub_label_, LV_LABEL_LONG_DOT);
                lv_obj_set_height(trans_sub_label_, 48);
            }
            lv_obj_update_layout(trans_stage_);
            ESP_LOGI("TransCard", "fallback ellipse applied, final_h=%ld", (long)total_content_h());
        }
    }

    void SetClockMeta(int bat_pct, bool wifi_ok) {
        DisplayLockGuard lock(this);
        clock_bat_pct_ = bat_pct;
        clock_wifi_ok_ = wifi_ok;
        if (clock_visible_) {
            UpdateClockUiUnlocked(NowMs());
        }
    }

    void SetClockVisible(bool visible, int bat_pct = -1, bool wifi_ok = false) {
        if (!setup_ui_called_ || !clock_stage_) {
            return;
        }
        DisplayLockGuard lock(this);
        if (bat_pct >= 0) clock_bat_pct_ = bat_pct;
        clock_wifi_ok_ = wifi_ok;
        clock_visible_ = visible;
        if (visible) {
            boot_active_.store(false, std::memory_order_release);
            UpdateBootRingUnlocked(false, 0, 0, 0, 0);
            trans_visible_ = false;
            weather_visible_ = false;
            last_clock_update_ms_ = NowMs();
            UpdateClockUiUnlocked(last_clock_update_ms_);
        }
        ApplyTextContrastForStyleUnlocked();
        RefreshActiveStageUnlocked();
    }

    bool IsClockVisible() const {
        return clock_visible_;
    }

    bool ToggleDeskClock(int bat_pct, bool wifi_ok) {
        bool next = !clock_visible_;
        SetClockVisible(next, bat_pct, wifi_ok);
        return next;
    }

    bool DismissClockVisual() {
        if (!setup_ui_called_ || !clock_visible_) {
            return false;
        }
        SetClockVisible(false);
        return true;
    }

    bool DismissTranslationVisual() {
        if (!setup_ui_called_ || !trans_visible_) {
            return false;
        }
        DisplayLockGuard lock(this);
        trans_visible_ = false;
        RefreshActiveStageUnlocked();
        return true;
    }
};

#endif // PASSPORT_EYE_DISPLAY_H
