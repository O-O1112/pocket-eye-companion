#ifndef PASSPORT_WIFI_PICKER_H
#define PASSPORT_WIFI_PICKER_H

#include "application.h"
#include "display/lvgl_display/lvgl_display.h"
#include "display/lvgl_display/lvgl_theme.h"
#include "passport_eye_display.h"

#include <esp_log.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <lvgl.h>
#include <ssid_manager.h>
#include <wifi_manager.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

class PassportWifiPicker {
public:
    enum class Page {
        kClosed,
        kMenu,
        kScanning,
        kApList,
        kPassword,
        kSaving,
    };

    struct ApEntry {
        std::string ssid;
        int rssi = -100;
        uint8_t channel = 0;
        bool open = false;
    };

    PassportWifiPicker(LvglDisplay* display,
                       std::function<void()> on_start_ap_portal,
                       std::function<void()> on_click_sfx)
        : display_(display),
          on_start_ap_portal_(std::move(on_start_ap_portal)),
          on_click_sfx_(std::move(on_click_sfx)) {}

    ~PassportWifiPicker() {
        Close(false);
    }

    bool IsActive() const {
        return page_.load(std::memory_order_acquire) != Page::kClosed;
    }

    void OpenMenu() {
        if (!display_) {
            return;
        }
        station_stopped_for_scan_ = false;
        scan_gen_.fetch_add(1, std::memory_order_acq_rel);
        menu_idx_ = 0;
        ap_idx_ = 0;
        kb_page_ = 0;
        kb_idx_ = 0;
        password_.clear();
        selected_ssid_.clear();
        selected_channel_ = 0;
        aps_.clear();

        page_.store(Page::kMenu, std::memory_order_release);
        EnsureOverlay();
        RenderCurrentPage();
        ClickSfx();
    }

    void Close(bool resume_station_if_stopped = true) {
        scan_gen_.fetch_add(1, std::memory_order_acq_rel);
        if (close_timer_) {
            esp_timer_stop(close_timer_);
        }
        bool was_active = IsActive();
        page_.store(Page::kClosed, std::memory_order_release);
        if (display_ && overlay_) {
            DisplayLockGuard lock(display_);
            if (overlay_) {
                lv_obj_del(overlay_);
                overlay_ = nullptr;
            }
        }
        std::vector<ApEntry>().swap(aps_);
        password_.clear();
        selected_ssid_.clear();
        if (was_active && resume_station_if_stopped && station_stopped_for_scan_) {
            station_stopped_for_scan_ = false;
            WifiManager::GetInstance().StartStation();
        } else {
            station_stopped_for_scan_ = false;
        }
    }

    void OnUp(int steps = 1) {
        if (steps <= 0) return;
        Page p = page_.load(std::memory_order_acquire);
        if (p == Page::kMenu) {
            constexpr int kCount = 3;
            menu_idx_ = (menu_idx_ - steps % kCount + kCount) % kCount;
            RenderCurrentPage();
            ClickSfx();
        } else if (p == Page::kApList) {
            int count = static_cast<int>(aps_.size()) + 2;  // + rescan + back
            ap_idx_ = (ap_idx_ - steps % count + count) % count;
            RenderCurrentPage();
            ClickSfx();
        } else if (p == Page::kPassword) {
            constexpr int kKeys = 30;
            kb_idx_ = (kb_idx_ - steps % kKeys + kKeys) % kKeys;
            RenderCurrentPage();
            ClickSfx();
        }
    }

    void OnDown(int steps = 1) {
        if (steps <= 0) return;
        Page p = page_.load(std::memory_order_acquire);
        if (p == Page::kMenu) {
            constexpr int kCount = 3;
            menu_idx_ = (menu_idx_ + steps) % kCount;
            RenderCurrentPage();
            ClickSfx();
        } else if (p == Page::kApList) {
            int count = static_cast<int>(aps_.size()) + 2;
            ap_idx_ = (ap_idx_ + steps) % count;
            RenderCurrentPage();
            ClickSfx();
        } else if (p == Page::kPassword) {
            constexpr int kKeys = 30;
            kb_idx_ = (kb_idx_ + steps) % kKeys;
            RenderCurrentPage();
            ClickSfx();
        }
    }

    void OnUpFast() {
        Page p = page_.load(std::memory_order_acquire);
        if (p == Page::kPassword) {
            OnUp(kKbCols);
        } else if (p == Page::kApList) {
            OnUp(3);
        } else {
            OnUp(1);
        }
    }

    void OnDownFast() {
        Page p = page_.load(std::memory_order_acquire);
        if (p == Page::kPassword) {
            OnDown(kKbCols);
        } else if (p == Page::kApList) {
            OnDown(3);
        } else {
            OnDown(1);
        }
    }

    void OnOk() {
        Page p = page_.load(std::memory_order_acquire);
        ClickSfx();
        if (p == Page::kMenu) {
            if (menu_idx_ == 0) {
                StartScan();
            } else if (menu_idx_ == 1) {
                Close(false);
                if (on_start_ap_portal_) {
                    on_start_ap_portal_();
                }
            } else {
                Close(true);
            }
        } else if (p == Page::kScanning) {
            // Ignore short OK while radio scans
        } else if (p == Page::kApList) {
            int n = static_cast<int>(aps_.size());
            if (ap_idx_ < n) {
                const auto& ap = aps_[ap_idx_];
                selected_ssid_ = ap.ssid;
                selected_channel_ = ap.channel;
                if (ap.open) {
                    SaveAndConnect(selected_ssid_, "", selected_channel_);
                    return;
                }
                // Pre-fill existing saved password if user picks a known network
                password_.clear();
                for (const auto& item : SsidManager::GetInstance().GetSsidList()) {
                    if (item.ssid == selected_ssid_) {
                        password_ = item.password;
                        break;
                    }
                }
                kb_page_ = 0;
                kb_idx_ = 0;
                page_.store(Page::kPassword, std::memory_order_release);
                RenderCurrentPage();
            } else if (ap_idx_ == n) {
                StartScan();
            } else {
                page_.store(Page::kMenu, std::memory_order_release);
                RenderCurrentPage();
            }
        } else if (p == Page::kPassword) {
            HandleKeyPress();
        } else if (p == Page::kSaving) {
            Close(false);
        }
    }

    void OnOkLong() {
        Page p = page_.load(std::memory_order_acquire);
        ClickSfx();
        if (p == Page::kMenu || p == Page::kScanning || p == Page::kSaving) {
            Close(true);
        } else if (p == Page::kApList) {
            page_.store(Page::kMenu, std::memory_order_release);
            RenderCurrentPage();
        } else if (p == Page::kPassword) {
            if (!password_.empty()) {
                password_.pop_back();
                RenderCurrentPage();
            } else {
                page_.store(Page::kApList, std::memory_order_release);
                RenderCurrentPage();
            }
        }
    }

    void HandleScanDone(uint32_t gen, std::vector<ApEntry> results) {
        if (gen != scan_gen_.load(std::memory_order_acquire)) {
            return;
        }
        if (page_.load(std::memory_order_acquire) != Page::kScanning) {
            return;
        }
        aps_ = std::move(results);
        ap_idx_ = 0;
        page_.store(Page::kApList, std::memory_order_release);
        RenderCurrentPage();
    }

private:
    static constexpr const char* kTag = "WifiPicker";
    static constexpr int kKbCols = 6;
    static constexpr int kKbRows = 5;
    static constexpr int kKbCount = kKbCols * kKbRows;
    static constexpr int kMaxVisibleAps = 6;
    static constexpr size_t kMaxPasswordLen = 63;

    // 4 compact pages x 30 keys (indices 26..29 are action keys)
    static constexpr const char* kKeyPages[4][30] = {
        {
            "a","b","c","d","e","f",
            "g","h","i","j","k","l",
            "m","n","o","p","q","r",
            "s","t","u","v","w","x",
            "y","z","Aa","12","<","GO"
        },
        {
            "A","B","C","D","E","F",
            "G","H","I","J","K","L",
            "M","N","O","P","Q","R",
            "S","T","U","V","W","X",
            "Y","Z","12","!@","<","GO"
        },
        {
            "0","1","2","3","4","5",
            "6","7","8","9","-","_",
            ".","@","!","?","#","$",
            "%","^","&","*","+","=",
            "/"," ","ab","!@","<","GO"
        },
        {
            "~","`","(",")","[","]",
            "{","}","<",">",":",";",
            "'","\"",",","\\","|","_",
            "-",".","@","!","?"," ",
            "~","=","ab","Aa","<","GO"
        },
    };

    void ClickSfx() {
        if (on_click_sfx_) {
            on_click_sfx_();
        }
    }

    const lv_font_t* GetCjkFont() const {
        if (display_) {
            auto* theme = static_cast<LvglTheme*>(display_->GetTheme());
            if (theme && theme->text_font() && theme->text_font()->font()) {
                return theme->text_font()->font();
            }
        }
        return &lv_font_montserrat_14;
    }

    void EnsureOverlay() {
        if (!display_) return;
        DisplayLockGuard lock(display_);
        if (overlay_) {
            return;
        }
        overlay_ = lv_obj_create(lv_screen_active());
        lv_obj_set_size(overlay_, LV_HOR_RES, LV_VER_RES);
        lv_obj_center(overlay_);
        lv_obj_set_style_radius(overlay_, 0, 0);
        lv_obj_set_style_border_width(overlay_, 0, 0);
        lv_obj_set_style_pad_all(overlay_, 6, 0);
        lv_obj_set_style_bg_color(overlay_, lv_color_hex(ActivePal().bg), 0);
        lv_obj_set_style_bg_opa(overlay_, LV_OPA_COVER, 0);
        lv_obj_remove_flag(overlay_, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_move_foreground(overlay_);
    }

    const PassportPalette& ActivePal() const {
        return static_cast<PassportEyeDisplay*>(display_)->ActivePalette();
    }

    lv_obj_t* MakeLabel(lv_obj_t* parent, const char* txt, const lv_font_t* font, uint32_t hex) {
        lv_obj_t* lbl = lv_label_create(parent);
        lv_obj_set_style_text_font(lbl, font, 0);
        lv_obj_set_style_text_color(lbl, lv_color_hex(hex), 0);
        lv_label_set_text(lbl, txt);
        return lbl;
    }

    lv_obj_t* MakeRow(lv_obj_t* parent, int32_t w, int32_t h, bool active) {
        lv_obj_t* row = lv_obj_create(parent);
        lv_obj_set_size(row, w, h);
        lv_obj_set_style_radius(row, 8, 0);
        lv_obj_set_style_border_width(row, 1, 0);
        const auto& pal = ActivePal();
        lv_obj_set_style_border_color(row, lv_color_hex(active ? pal.accent : pal.border), 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(active ? pal.surface_hi : pal.surface), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_hor(row, 8, 0);
        lv_obj_set_style_pad_ver(row, 2, 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        return row;
    }

    void RenderCurrentPage() {
        if (!display_ || !overlay_) {
            return;
        }
        DisplayLockGuard lock(display_);
        if (!overlay_) {
            return;
        }
        lv_obj_clean(overlay_);
        const auto& pal = ActivePal();
        lv_obj_set_style_bg_color(overlay_, lv_color_hex(pal.bg), 0);
        const lv_font_t* cjk = GetCjkFont();
        Page p = page_.load(std::memory_order_acquire);

        if (p == Page::kMenu) {
            lv_obj_set_flex_flow(overlay_, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_flex_align(overlay_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_row(overlay_, 10, 0);

            MakeLabel(overlay_, "Wi-Fi 設定", cjk, pal.accent);
            static const char* kMenuItems[3] = {
                "1. 本機掃描輸入",
                "2. 手機熱點配網",
                "3. 返回",
            };
            for (int i = 0; i < 3; ++i) {
                lv_obj_t* row = MakeRow(overlay_, 216, 46, i == menu_idx_);
                lv_obj_t* lbl = MakeLabel(row, kMenuItems[i], cjk,
                                          i == menu_idx_ ? pal.text : pal.muted);
                lv_obj_center(lbl);
            }
            lv_obj_t* hint = MakeLabel(overlay_, "UP/DN 選 OK 確認",
                                       cjk, pal.muted);
            lv_obj_set_width(hint, 224);
            lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
        } else if (p == Page::kScanning) {
            lv_obj_set_flex_flow(overlay_, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_flex_align(overlay_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_row(overlay_, 12, 0);

            MakeLabel(overlay_, "掃描 2.4G Wi-Fi", cjk, pal.accent);
            MakeLabel(overlay_, "搜尋中...", cjk, pal.text);
            MakeLabel(overlay_, "長按 OK 可取消", cjk, pal.muted);
        } else if (p == Page::kApList) {
            lv_obj_set_flex_flow(overlay_, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_flex_align(overlay_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_row(overlay_, 5, 0);

            MakeLabel(overlay_, "選擇 Wi-Fi (2.4G)", cjk, pal.accent);
            int total = static_cast<int>(aps_.size()) + 2;
            int start = 0;
            if (ap_idx_ >= kMaxVisibleAps) {
                start = ap_idx_ - kMaxVisibleAps + 1;
            }
            int end = std::min(total, start + kMaxVisibleAps);
            for (int i = start; i < end; ++i) {
                bool sel = (i == ap_idx_);
                lv_obj_t* row = MakeRow(overlay_, 220, 34, sel);
                if (i < static_cast<int>(aps_.size())) {
                    const auto& ap = aps_[i];
                    const char* bars = (ap.rssi >= -55) ? "||||" :
                                       (ap.rssi >= -67) ? "|||" :
                                       (ap.rssi >= -78) ? "||" : "|";
                    std::string line = Utf8Truncate(ap.ssid, 15);
                    lv_obj_t* name_lbl = MakeLabel(row, line.c_str(), &lv_font_montserrat_14,
                                                   sel ? pal.text : pal.text);
                    lv_obj_align(name_lbl, LV_ALIGN_LEFT_MID, 0, 0);
                    char meta[24];
                    snprintf(meta, sizeof(meta), "%s %s", ap.open ? "O" : "*", bars);
                    lv_obj_t* rssi_lbl = MakeLabel(row, meta, &lv_font_montserrat_14,
                                                   sel ? pal.accent : pal.muted);
                    lv_obj_align(rssi_lbl, LV_ALIGN_RIGHT_MID, 0, 0);
                } else if (i == static_cast<int>(aps_.size())) {
                    lv_obj_t* lbl = MakeLabel(row, "重新掃描", cjk, sel ? pal.accent : pal.muted);
                    lv_obj_center(lbl);
                } else {
                    lv_obj_t* lbl = MakeLabel(row, "返回選單", cjk, sel ? pal.text : pal.muted);
                    lv_obj_center(lbl);
                }
            }
            if (aps_.empty()) {
                MakeLabel(overlay_, "未發現 2.4G 網路", cjk, pal.warn);
            }
            MakeLabel(overlay_, "長按OK返回", cjk, pal.muted);
        } else if (p == Page::kPassword) {
            lv_obj_set_flex_flow(overlay_, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_flex_align(overlay_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_row(overlay_, 5, 0);

            std::string title = selected_ssid_;
            title = Utf8Truncate(title, 17);
            static const char* kPgTag[4] = {"[abc]", "[ABC]", "[123]", "[!@#]"};
            std::string hdr = title + " " + kPgTag[kb_page_];
            MakeLabel(overlay_, hdr.c_str(), &lv_font_montserrat_14, pal.accent);

            lv_obj_t* box = MakeRow(overlay_, 222, 34, false);
            lv_obj_set_style_bg_color(box, lv_color_hex(pal.surface), 0);
            std::string shown = password_.empty() ? "(空白密碼)" : password_;
            if (shown.size() > 21) {
                shown = ".." + shown.substr(shown.size() - 19);
            }
            lv_obj_t* pw_lbl = MakeLabel(box, shown.c_str(),
                                         password_.empty() ? cjk : &lv_font_montserrat_14,
                                         password_.empty() ? pal.muted : pal.text);
            lv_obj_align(pw_lbl, LV_ALIGN_LEFT_MID, 0, 0);

            // 6x5 key grid (36x34 keys fit 228px cleanly)
            lv_obj_t* grid = lv_obj_create(overlay_);
            lv_obj_set_size(grid, 228, 186);
            lv_obj_set_style_bg_opa(grid, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(grid, 0, 0);
            lv_obj_set_style_pad_all(grid, 0, 0);
            lv_obj_set_style_pad_row(grid, 3, 0);
            lv_obj_set_style_pad_column(grid, 2, 0);
            lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
            lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_remove_flag(grid, LV_OBJ_FLAG_SCROLLABLE);

            for (int i = 0; i < kKbCount; ++i) {
                bool sel = (i == kb_idx_);
                bool is_action = (i >= 26);
                lv_obj_t* key = lv_obj_create(grid);
                lv_obj_set_size(key, 36, 34);
                lv_obj_set_style_radius(key, 6, 0);
                lv_obj_set_style_border_width(key, 1, 0);
                uint32_t bg = sel ? pal.accent : (i == 29 ? pal.surface_hi : (is_action ? pal.surface_hi : pal.surface));
                uint32_t bd = sel ? pal.accent : (i == 29 ? pal.ok : pal.border);
                uint32_t fg = sel ? pal.accent_fg : (i == 29 ? pal.ok : pal.text);
                lv_obj_set_style_bg_color(key, lv_color_hex(bg), 0);
                lv_obj_set_style_border_color(key, lv_color_hex(bd), 0);
                lv_obj_set_style_pad_all(key, 0, 0);
                lv_obj_remove_flag(key, LV_OBJ_FLAG_SCROLLABLE);

                const char* cap = kKeyPages[kb_page_][i];
                if (strcmp(cap, " ") == 0) cap = "SP";
                lv_obj_t* kl = MakeLabel(key, cap, &lv_font_montserrat_14, fg);
                lv_obj_center(kl);
            }

            lv_obj_t* foot = MakeLabel(overlay_, "長按UP/DN換列", cjk, pal.muted);
            lv_obj_set_width(foot, 224);
            lv_obj_set_style_text_align(foot, LV_TEXT_ALIGN_CENTER, 0);
        } else if (p == Page::kSaving) {
            lv_obj_set_flex_flow(overlay_, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_flex_align(overlay_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_row(overlay_, 10, 0);

            MakeLabel(overlay_, "已儲存 Wi-Fi", cjk, pal.ok);
            MakeLabel(overlay_, selected_ssid_.c_str(), &lv_font_montserrat_14, pal.text);
            MakeLabel(overlay_, "正在連線中...", cjk, pal.muted);
        }
        lv_obj_invalidate(overlay_);
    }

    void HandleKeyPress() {
        const char* cap = kKeyPages[kb_page_][kb_idx_];
        if (strcmp(cap, "ab") == 0) {
            kb_page_ = 0;
        } else if (strcmp(cap, "Aa") == 0) {
            kb_page_ = 1;
        } else if (strcmp(cap, "12") == 0) {
            kb_page_ = 2;
        } else if (strcmp(cap, "!@") == 0) {
            kb_page_ = 3;
        } else if (kb_idx_ == 28) {
            if (!password_.empty()) password_.pop_back();
        } else if (kb_idx_ == 29) {
            SaveAndConnect(selected_ssid_, password_, selected_channel_);
            return;
        } else if (password_.size() < kMaxPasswordLen) {
            password_ += cap;
        }
        RenderCurrentPage();
    }

    void SaveAndConnect(const std::string& ssid, const std::string& pwd, uint8_t ch) {
        if (ssid.empty()) {
            Close(true);
            return;
        }
        ESP_LOGI(kTag, "Saving SSID '%s' (len=%u, ch=%u)", ssid.c_str(), (unsigned)pwd.size(), ch);
        SsidManager::GetInstance().AddSsid(ssid, pwd, ch);
        station_stopped_for_scan_ = false;
        page_.store(Page::kSaving, std::memory_order_release);
        RenderCurrentPage();
        WifiManager::GetInstance().StartStation();

        if (!close_timer_) {
            esp_timer_create_args_t args = {};
            args.callback = [](void* arg) {
                auto* self = static_cast<PassportWifiPicker*>(arg);
                Application::GetInstance().Schedule([self]() {
                    if (self->page_.load(std::memory_order_acquire) == Page::kSaving) {
                        self->Close(false);
                    }
                });
            };
            args.arg = this;
            args.name = "wifi_pick_done";
            esp_timer_create(&args, &close_timer_);
        }
        if (close_timer_) {
            esp_timer_stop(close_timer_);
            esp_timer_start_once(close_timer_, 1400000ULL);
        }
    }

    struct ScanTaskArgs {
        PassportWifiPicker* self;
        uint32_t gen;
    };

    void StartScan() {
        if (scan_running_.exchange(true, std::memory_order_acq_rel)) {
            ESP_LOGW(kTag, "Scan already running, ignoring duplicate trigger");
            return;
        }
        uint32_t gen = scan_gen_.fetch_add(1, std::memory_order_acq_rel) + 1;
        page_.store(Page::kScanning, std::memory_order_release);
        RenderCurrentPage();

        // Stop station loop cleanly so esp_wifi_scan_start doesn't collide with reconnects.
        WifiManager::GetInstance().StopStation();
        station_stopped_for_scan_ = true;

        auto* args = new ScanTaskArgs{this, gen};
        BaseType_t ok = xTaskCreate([](void* raw) {
            auto* a = static_cast<ScanTaskArgs*>(raw);
            PassportWifiPicker* self = a->self;
            uint32_t my_gen = a->gen;
            delete a;

            std::vector<ApEntry> results;
            esp_wifi_set_mode(WIFI_MODE_STA);
            esp_err_t err = esp_wifi_start();
            if (err == ESP_OK || err == ESP_ERR_WIFI_NOT_STOPPED) {
                wifi_scan_config_t cfg = {};
                cfg.show_hidden = false;
                cfg.scan_type = WIFI_SCAN_TYPE_ACTIVE;
                if (esp_wifi_scan_start(&cfg, true) == ESP_OK) {
                    uint16_t count = 0;
                    esp_wifi_scan_get_ap_num(&count);
                    if (count > 20) count = 20;
                    if (count > 0) {
                        std::vector<wifi_ap_record_t> recs(count);
                        if (esp_wifi_scan_get_ap_records(&count, recs.data()) == ESP_OK) {
                            for (uint16_t i = 0; i < count; ++i) {
                                const char* raw_ssid = reinterpret_cast<const char*>(recs[i].ssid);
                                if (!raw_ssid || raw_ssid[0] == '\0') continue;
                                std::string ssid(raw_ssid);
                                auto it = std::find_if(results.begin(), results.end(),
                                                       [&](const ApEntry& e) { return e.ssid == ssid; });
                                bool is_open = (recs[i].authmode == WIFI_AUTH_OPEN);
                                if (it == results.end()) {
                                    results.push_back({ssid, recs[i].rssi, recs[i].primary, is_open});
                                } else if (recs[i].rssi > it->rssi) {
                                    it->rssi = recs[i].rssi;
                                    it->channel = recs[i].primary;
                                    it->open = is_open;
                                }
                            }
                            std::sort(results.begin(), results.end(),
                                      [](const ApEntry& x, const ApEntry& y) { return x.rssi > y.rssi; });
                            if (results.size() > 12) results.resize(12);
                        }
                    }
                }
                if (my_gen == self->scan_gen_.load(std::memory_order_acquire)) {
                    esp_wifi_stop();
                } else {
                    ESP_LOGI(kTag, "Scan cancelled before stop; skipping esp_wifi_stop()");
                }
            }

            self->scan_running_.store(false, std::memory_order_release);
            Application::GetInstance().Schedule([self, my_gen, res = std::move(results)]() mutable {
                self->HandleScanDone(my_gen, std::move(res));
            });
            vTaskDelete(nullptr);
        }, "wifi_scan", 4096, args, 4, nullptr);

        if (ok != pdPASS) {
            delete args;
            scan_running_.store(false, std::memory_order_release);
            HandleScanDone(gen, {});
        }
    }

    LvglDisplay* display_ = nullptr;
    std::function<void()> on_start_ap_portal_;
    std::function<void()> on_click_sfx_;

    lv_obj_t* overlay_ = nullptr;
    esp_timer_handle_t close_timer_ = nullptr;

    std::atomic<Page> page_{Page::kClosed};
    std::atomic<uint32_t> scan_gen_{0};
    std::atomic<bool> scan_running_{false};
    bool station_stopped_for_scan_ = false;

    static std::string Utf8Truncate(const std::string& s, size_t max_bytes, const char* suffix = "..") {
        if (s.size() <= max_bytes) return s;
        size_t cut = max_bytes;
        while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) {
            --cut;
        }
        return s.substr(0, cut) + suffix;
    }

    int menu_idx_ = 0;
    int ap_idx_ = 0;
    int kb_page_ = 0;
    int kb_idx_ = 0;

    std::vector<ApEntry> aps_;
    std::string selected_ssid_;
    uint8_t selected_channel_ = 0;
    std::string password_;
};

#endif  // PASSPORT_WIFI_PICKER_H
