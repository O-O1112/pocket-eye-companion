#ifndef PASSPORT_NOTIFY_SERVER_H
#define PASSPORT_NOTIFY_SERVER_H

#include "application.h"

#include <cJSON.h>
#include <esp_http_server.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <lwip/sockets.h>
#include <wifi_manager.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>

class PassportNotifyServer {
public:
    struct NotifyPayload {
        std::string title;
        std::string body;
        std::string sound;  // "card" | "done" | "wake" | "none"
        int duration_ms = 6000;
    };

    using NotifyCallback = std::function<void(const NotifyPayload&)>;
    using StatusJsonCallback = std::function<std::string()>;

    PassportNotifyServer(NotifyCallback on_notify, StatusJsonCallback get_status_json)
        : on_notify_(std::move(on_notify)), get_status_json_(std::move(get_status_json)) {}

    ~PassportNotifyServer() { Stop(); }

    // Polls lightly (every 3s) until Wi-Fi is connected, then starts the LAN HTTP
    // server once and stops the poll timer. Never touches WifiBoard's callbacks.
    void StartWhenConnected() {
        if (server_ != nullptr) {
            return;
        }
        if (WifiManager::GetInstance().IsConnected()) {
            Start();
            return;
        }
        if (poll_timer_ != nullptr) {
            return;
        }
        esp_timer_create_args_t args = {};
        args.callback = [](void* arg) {
            auto* self = static_cast<PassportNotifyServer*>(arg);
            if (self->server_ != nullptr) {
                esp_timer_stop(self->poll_timer_);
                return;
            }
            if (WifiManager::GetInstance().IsConnected()) {
                esp_timer_stop(self->poll_timer_);
                Application::GetInstance().Schedule([self]() { self->Start(); });
            }
        };
        args.arg = this;
        args.name = "notify_poll";
        if (esp_timer_create(&args, &poll_timer_) == ESP_OK) {
            esp_timer_start_periodic(poll_timer_, 3000000ULL);
        }
    }

    bool Start() {
        if (server_ != nullptr) {
            return true;
        }
        httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
        cfg.server_port = kPort;
        cfg.ctrl_port = kPort + 1;
        cfg.stack_size = 3584;
        cfg.max_open_sockets = 2;
        cfg.max_uri_handlers = 3;
        cfg.lru_purge_enable = true;

        if (httpd_start(&server_, &cfg) != ESP_OK) {
            ESP_LOGE(kTag, "Failed to start LAN notify server on port %d", kPort);
            server_ = nullptr;
            return false;
        }

        httpd_uri_t ping_uri = {};
        ping_uri.uri = "/ping";
        ping_uri.method = HTTP_GET;
        ping_uri.handler = HandlePing;
        ping_uri.user_ctx = this;
        httpd_register_uri_handler(server_, &ping_uri);

        httpd_uri_t notify_uri = {};
        notify_uri.uri = "/notify";
        notify_uri.method = HTTP_POST;
        notify_uri.handler = HandleNotify;
        notify_uri.user_ctx = this;
        httpd_register_uri_handler(server_, &notify_uri);

        ESP_LOGI(kTag, "LAN notify server listening on http://%s:%d",
                 WifiManager::GetInstance().GetIpAddress().c_str(), kPort);
        return true;
    }

    void Stop() {
        if (poll_timer_ != nullptr) {
            esp_timer_stop(poll_timer_);
            esp_timer_delete(poll_timer_);
            poll_timer_ = nullptr;
        }
        if (server_ != nullptr) {
            httpd_stop(server_);
            server_ = nullptr;
        }
    }

    bool IsRunning() const { return server_ != nullptr; }

private:
    static constexpr const char* kTag = "NotifySrv";
    static constexpr uint16_t kPort = 8787;
    static constexpr size_t kMaxBodyLen = 512;

    static void Utf8TrimToBytes(std::string& s, size_t max_bytes) {
        if (s.size() <= max_bytes) return;
        size_t cut = max_bytes;
        while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) {
            --cut;
        }
        s.resize(cut);
    }

    static bool IsPrivateIpv4(uint32_t addr_host_order) {
        if ((addr_host_order & 0xFF000000u) == 0x7F000000u) return true;  // 127.0.0.0/8
        if ((addr_host_order & 0xFF000000u) == 0x0A000000u) return true;  // 10.0.0.0/8
        if ((addr_host_order & 0xFFF00000u) == 0xAC100000u) return true;  // 172.16.0.0/12
        if ((addr_host_order & 0xFFFF0000u) == 0xC0A80000u) return true;  // 192.168.0.0/16
        return false;
    }

    static bool IsLanClient(httpd_req_t* req) {
        int sock = httpd_req_to_sockfd(req);
        if (sock < 0) return false;
        struct sockaddr_storage addr = {};
        socklen_t len = sizeof(addr);
        if (getpeername(sock, reinterpret_cast<struct sockaddr*>(&addr), &len) != 0) {
            return false;
        }
        if (addr.ss_family == AF_INET) {
            const auto* s4 = reinterpret_cast<const struct sockaddr_in*>(&addr);
            return IsPrivateIpv4(ntohl(s4->sin_addr.s_addr));
        }
#if LWIP_IPV6
        if (addr.ss_family == AF_INET6) {
            const auto* s6 = reinterpret_cast<const struct sockaddr_in6*>(&addr);
            if (IN6_IS_ADDR_V4MAPPED(&s6->sin6_addr)) {
                uint32_t ip4_net = 0;
                std::memcpy(&ip4_net, &s6->sin6_addr.s6_addr[12], sizeof(ip4_net));
                return IsPrivateIpv4(ntohl(ip4_net));
            }
            if (IN6_IS_ADDR_LINKLOCAL(&s6->sin6_addr) || IN6_IS_ADDR_LOOPBACK(&s6->sin6_addr)) {
                return true;
            }
        }
#endif
        return false;
    }

    static esp_err_t HandlePing(httpd_req_t* req) {
        if (!IsLanClient(req)) {
            httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "LAN only");
            return ESP_FAIL;
        }
        auto* self = static_cast<PassportNotifyServer*>(req->user_ctx);
        std::string body = self->get_status_json_ ? self->get_status_json_() : "{\"ok\":true}";
        httpd_resp_set_type(req, "application/json");
        httpd_resp_send(req, body.c_str(), body.size());
        return ESP_OK;
    }

    static esp_err_t HandleNotify(httpd_req_t* req) {
        if (!IsLanClient(req)) {
            httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "LAN only");
            return ESP_FAIL;
        }
        if (req->content_len <= 0 || req->content_len > static_cast<int>(kMaxBodyLen)) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid body size");
            return ESP_FAIL;
        }
        std::string raw(req->content_len, '\0');
        int received = 0;
        int timeouts = 0;
        while (received < req->content_len) {
            int n = httpd_req_recv(req, raw.data() + received, req->content_len - received);
            if (n <= 0) {
                if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts <= 3) {
                    continue;
                }
                httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Receive failed");
                return ESP_FAIL;
            }
            received += n;
        }

        cJSON* root = cJSON_ParseWithLength(raw.c_str(), raw.size());
        if (!root || !cJSON_IsObject(root)) {
            if (root) cJSON_Delete(root);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
            return ESP_FAIL;
        }

        NotifyPayload payload;
        if (auto* t = cJSON_GetObjectItem(root, "title"); cJSON_IsString(t) && t->valuestring) {
            payload.title = t->valuestring;
            Utf8TrimToBytes(payload.title, 64);
        }
        if (auto* b = cJSON_GetObjectItem(root, "body"); cJSON_IsString(b) && b->valuestring) {
            payload.body = b->valuestring;
            Utf8TrimToBytes(payload.body, 160);
        }
        if (auto* s = cJSON_GetObjectItem(root, "sound"); cJSON_IsString(s) && s->valuestring) {
            payload.sound = s->valuestring;
        } else {
            payload.sound = "card";
        }
        if (auto* d = cJSON_GetObjectItem(root, "duration_ms"); cJSON_IsNumber(d)) {
            payload.duration_ms = std::clamp(d->valueint, 2000, 15000);
        }
        cJSON_Delete(root);

        if (payload.title.empty() && payload.body.empty()) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Empty notification");
            return ESP_FAIL;
        }

        auto* self = static_cast<PassportNotifyServer*>(req->user_ctx);
        if (self->on_notify_) {
            Application::GetInstance().Schedule(
                [self, payload = std::move(payload)]() { self->on_notify_(payload); });
        }

        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":true}");
        return ESP_OK;
    }

    NotifyCallback on_notify_;
    StatusJsonCallback get_status_json_;
    httpd_handle_t server_ = nullptr;
    esp_timer_handle_t poll_timer_ = nullptr;
};

#endif  // PASSPORT_NOTIFY_SERVER_H
