# xiaozhi-antigravity-mcp

將 **FoloToy AI Passport（小智 AI）** 的 `MCP 接入點`（`wss://api.xiaozhi.me/mcp/?token=...`）安全橋接到這台 Win11 電腦的 **本機 Antigravity `ConversationService`** 與系統狀態查詢 `( •̀ ω •́ )`。

免開公網埠、免重刷卡片，由電腦主動連出 WebSocket，支援斷線自動指數退避重連（2s → 30s）。

## 5 層聚會安全防護 `(｀・ω・´)`
1. **危險關鍵字硬攔截**：擋下刪除／清空／格式化、`rm -rf`、`DROP TABLE`、`git push --force`、`git reset --hard`、讀取 `.env`／金鑰／密碼、關機／重開電腦等指令。
2. **安全沙盒護欄**：自動為派發的語音任務加上護欄，禁止改動既有專案或讀取敏感檔案，新建檔案統一限定在 `MCP_SANDBOX_DIR`（預設 `ai-passport-sandbox\`）。
3. **防狂刷額度**：預設每 `60` 秒最多派 1 次、每小時最多 `10` 次，且上一個任務還在執行中（`RUN_STATE_RUNNING`）時拒絕疊加。
4. **回覆密鑰自動脫敏**：回傳 `summary` 與 `latest_reply` 前自動遮罩 JWT、`token=...`、`Bearer`、`sk-`、`AIza`、`ghp_` 等疑似敏感字串為 `[REDACTED]`。
5. **語音任務嚴格隔離**：`antigravity_list_tasks` 與 `antigravity_check_task` 僅限讀取帶有 `xiaozhi-mcp` 標籤的語音任務，絕不會讀到你電腦上的其他專案對話或私人聊天。
6. **`.env` 選配開關**：
   - `MCP_READONLY_MODE=false`：改為 `true` 立即切換唯讀展示模式（只准查詢，禁止派新任務）。
   - `MCP_PASSCODE=`：填入通關密語後，派工時必須帶入正確 `passcode` 才會放行。
   - `MCP_COOLDOWN_SECONDS=60` / `MCP_MAX_TASKS_PER_HOUR=10`：調整派工冷卻與每小時上限。
   - `MCP_SANDBOX_DIR=...`：自訂語音新建檔案的沙盒目錄。
   - `MCP_NOTES_FILE=...`：自訂語音快記本 Markdown 檔案路徑（預設 `ai-passport-sandbox\voice-notes.md`）。
   - `PASSPORT_IP=192.168.1.50` / `PASSPORT_NOTIFY_URL=...`：設定 AI Passport 區網推播位址（預設 `http://192.168.1.50:8787/notify`，僅允許 RFC1918 私有 IP）。

## 安全提醒
- `.env` 已加入 `.gitignore`，**嚴禁**將真實 `XIAOZHI_MCP_ENDPOINT`、`ANTIGRAVITY_CSRF_TOKEN` 或 `MCP_PASSCODE` 提交至版控或貼到對話視窗。
- 預設**不提供**任意 shell 指令執行工具，降低語音辨識誤觸風險。
- 日誌會自動遮罩 WebSocket query string 與 token，不外洩密鑰。

## 快速啟用（3 步驟）

1. **建立本機設定檔**（在專案目錄執行）：
   ```powershell
   Copy-Item .env.example .env
   ```
2. **填入 `.env`**：
   - `XIAOZHI_MCP_ENDPOINT`：從 `xiaozhi.me` → 智能體配置 → `擴充能力` → `MCP 接入點` 複製完整的 `wss://...` 網址貼上。
   - `ANTIGRAVITY_LS_ADDRESS` / `ANTIGRAVITY_CSRF_TOKEN`：若由 Antigravity shell 環境啟動，程式會自動繼承；若於獨立終端機啟動，請填入當前 Antigravity 執行個體的位址與 CSRF token（重啟 Antigravity 後這兩個值可能會變動，需同步更新）。
   - `ANTIGRAVITY_PROJECT_ID`（選填）：指定新對話預設歸屬的專案 ID。
   - `ANTIGRAVITY_DEFAULT_MODEL`（選填，預設 `flash`）：可設 `flash_lite`、`flash`、`pro`。
3. **安裝相依並啟動**：
   ```powershell
   uv sync
   uv run server.py
   ```
   連上後回到 `xiaozhi.me` 重新整理，`MCP 接入點` 狀態就會變成「**已連接**」`d(･∀･)b`。

## 離線自測

不需填寫真實 token，可直接驗證 MCP JSON-RPC 2.0 協定處理與 `pc_status` 工具：

```powershell
uv run server.py --self-test
```

## 提供工具一覽

| 工具名稱 | 參數 | 功能說明 |
| :--- | :--- | :--- |
| `antigravity_send_task` | `prompt`（必填）、`title`、`model` | 呼叫 `CreateConversation`，在 Antigravity 開新對話並立即送出指令 |
| `antigravity_list_tasks` | `limit`（1–20，預設 5） | 呼叫 `ListConversations`，回報最近非封存對話與執行狀態 |
| `antigravity_check_task` | `conversation_id`（選填） | 呼叫 `GetConversation`，查詢指定或最新語音任務進度與回覆內容 |
| `pc_status` | `push_to_passport`（選填） | 回報主機名、區網 IP、Uptime、CPU、RAM、GPU（若有）、電量（若有）、磁碟與 CPU 前 3 名程序；可選順便推播至卡片螢幕 |
| `pc_play_music` | `query`（必填）、`service`（`youtube` / `youtube_music`） | 在 Win11 瀏覽器開啟對應 YouTube / YouTube Music 歌曲直接播放 |
| `pc_media_control` | `action`（`play_pause`、`stop`、`next`、`prev`、`mute`、`volume_up`、`volume_down`）、`steps`（1–10） | 透過 Windows 媒體鍵控制電腦播放與系統音量 |
| `pc_notify_passport` | `title`（必填）、`body`、`sound`（`card`/`done`/`wake`/`none`）、`duration_sec`（2–15） | 透過區網直推通知並播放 `Air v3` 柔音至 AI Passport 螢幕 |
| `pc_note_add` | `content`（必填）、`tag`（選填） | 新增帶時間戳記與脫敏處理的語音快記至 `voice-notes.md` |
| `pc_note_list` | `limit`（1–30，預設 10）、`tag`（選填） | 讀取最新語音快記，可依標籤篩選 |
| `pc_note_search` | `query`（必填） | 依關鍵字搜尋歷史語音快記 |
| `pc_debug_screen` | `mode`（`full` / `active_window`）、`question`、`send_to_antigravity` | 截取螢幕並以 WinRT 離線 OCR（繁中＋英文）辨識錯誤訊息；內建敏感視窗攔截與脫敏，可選交棒給 Antigravity 看圖分析 |

## 語音測試話術 `(*ﾟ∀ﾟ*)`
- 「幫我查一下家裡電腦現在的 CPU、記憶體跟硬碟空間」
- 「用電腦播放五月天頑固」
- 「把電腦音樂暫停 / 停止 / 下一首 / 靜音 / 調大聲 5 格」
- 手動推播通知（可直接串在建置或下載指令後面）：
  ```powershell
  uv run server.py --notify "建置完成" "全部測試已通過" done
  ```
- 「幫我記一筆標籤待辦：明天要測試藍牙遙控」
- 「唸一下我最近的待辦筆記 / 幫我找有關翻譯卡的筆記」
- 「幫我看看電腦螢幕現在紅字是什麼錯誤」
- 「幫我在 Antigravity 開一個任務，整理今天專案的 TODO」
- 「幫我看看 Antigravity 最近有幾個任務還在跑」
