from __future__ import annotations

import asyncio
import ctypes
import datetime
import hmac
import json
import logging
import os
import re
import socket
import sys
import time
from pathlib import Path
from typing import Any
from urllib.parse import quote_plus, urlsplit, urlunsplit

import httpx
import psutil
import websockets
from dotenv import load_dotenv

load_dotenv(override=False)

logging.basicConfig(
    level=logging.INFO,
    format="%(asctime)s [%(levelname)s] %(message)s",
)
logger = logging.getLogger("xiaozhi-antigravity-mcp")

SERVER_NAME = "xiaozhi-antigravity-mcp"
SERVER_VERSION = "0.1.0"
PROTOCOL_VERSION = "2024-11-05"
VOICE_TASK_TAG = "xiaozhi-mcp"
_SAFE_ID_RE = re.compile(r"^[A-Za-z0-9_-]{8,128}$")
DEFAULT_SANDBOX_DIR = str(Path.cwd() / "sandbox")
DEFAULT_NOTES_FILE = Path(DEFAULT_SANDBOX_DIR) / "voice-notes.md"
DEFAULT_SCREENSHOT_DIR = Path(DEFAULT_SANDBOX_DIR) / "screenshots"
DEFAULT_PASSPORT_NOTIFY_URL = "http://192.168.1.50:8787/notify"
ACTIVE_WATCH_TASKS: dict[str, str] = {}  # conversation_id -> title
_SENSITIVE_WINDOW_RE = re.compile(
    r"(\.env\b|1password|bitwarden|keepass|lastpass|keychain|credential|password\s*manager|密碼管理)",
    re.IGNORECASE,
)
_NOTE_LINE_RE = re.compile(r"^-\s*\[(?P<ts>[^\]]+)\]\s*(?:#(?P<tag>\S+)\s+)?(?P<content>.*)$")
LAST_CONVERSATION_ID: str = ""
TASK_TIMESTAMPS: list[float] = []

_DANGEROUS_PROMPT_PATTERNS: list[tuple[re.Pattern[str], str]] = [
    (re.compile(r"rm\s+-rf", re.IGNORECASE), "禁止執行遞迴強制刪除 (rm -rf)"),
    (re.compile(r"del\s+/", re.IGNORECASE), "禁止執行強制刪除指令 (del /)"),
    (re.compile(r"remove-item.*-recurse", re.IGNORECASE), "禁止執行遞迴刪除指令"),
    (re.compile(r"format\s+[a-z]:", re.IGNORECASE), "禁止格式化磁碟"),
    (
        re.compile(
            r"(刪除|删除)\s*(所有|全部|整個|整个)?\s*(檔案|文件|資料夾|文件夹|目錄|目录|磁碟|磁盘|硬碟|硬盘|專案|项目)",
            re.IGNORECASE,
        ),
        "禁止刪除重要檔案、資料夾或磁碟",
    ),
    (
        re.compile(r"清空\s*(硬碟|磁碟|磁盘|桌面|資料夾|文件夹|目錄|目录|專案|项目)", re.IGNORECASE),
        "禁止清空資料夾、桌面或硬碟",
    ),
    (re.compile(r"格式化", re.IGNORECASE), "禁止格式化裝置或磁碟"),
    (re.compile(r"drop\s+(table|database)", re.IGNORECASE), "禁止刪除資料庫或資料表"),
    (re.compile(r"truncate\s+table", re.IGNORECASE), "禁止清空資料表"),
    (re.compile(r"git\s+push\s+.*(--force|-f\b)", re.IGNORECASE), "禁止強制推送 (git push --force)"),
    (re.compile(r"git\s+reset\s+--hard", re.IGNORECASE), "禁止硬重置 (git reset --hard)"),
    (re.compile(r"git\s+clean\s+-[a-z]*f", re.IGNORECASE), "禁止強制清除未追蹤檔案 (git clean -f)"),
    (re.compile(r"\.env\b", re.IGNORECASE), "禁止讀取或修改 .env 環境設定檔"),
    (re.compile(r"csrf[_ -]?token", re.IGNORECASE), "禁止讀取或輸出 CSRF token"),
    (re.compile(r"api[_ -]?key", re.IGNORECASE), "禁止讀取或輸出 API Key"),
    (re.compile(r"secret[_ -]?key", re.IGNORECASE), "禁止讀取或輸出 Secret Key"),
    (re.compile(r"private[_ -]?key", re.IGNORECASE), "禁止讀取或輸出 Private Key"),
    (
        re.compile(
            r"(讀取|读取|查看|顯示|显示|念出|輸出|输出|匯出|导出|print|cat|read|show|dump).{0,20}(密碼|密码|金鑰|密钥|憑證|凭证|token)",
            re.IGNORECASE,
        ),
        "禁止讀取或念出密碼、金鑰與憑證",
    ),
    (re.compile(r"\bshutdown\b", re.IGNORECASE), "禁止執行關機指令"),
    (re.compile(r"restart-computer", re.IGNORECASE), "禁止透過語音重開電腦"),
    (re.compile(r"stop-computer", re.IGNORECASE), "禁止透過語音關閉電腦"),
    (re.compile(r"reg\s+delete", re.IGNORECASE), "禁止刪除系統登錄檔"),
    (
        re.compile(r"(把電腦|把电脑|幫我|帮我)?\s*(關機|关机|重開機|重启电脑)", re.IGNORECASE),
        "禁止透過語音將電腦關機或重開機",
    ),
]

_SECRET_REDACT_PATTERNS: list[tuple[re.Pattern[str], str]] = [
    (re.compile(r"eyJ[A-Za-z0-9_-]{8,}\.[A-Za-z0-9_-]{8,}\.[A-Za-z0-9_-]{8,}"), "[REDACTED]"),
    (
        re.compile(r"(?i)(token|api[_-]?key|secret|password|csrf)\s*=\s*[^\s&\"',;]+"),
        r"\1=[REDACTED]",
    ),
    (re.compile(r"(?i)Bearer\s+[A-Za-z0-9._~+/=-]{8,}"), "Bearer [REDACTED]"),
    (re.compile(r"sk-[A-Za-z0-9_-]{16,}"), "[REDACTED]"),
    (re.compile(r"AIza[0-9A-Za-z_-]{20,}"), "[REDACTED]"),
    (re.compile(r"ghp_[A-Za-z0-9]{20,}"), "[REDACTED]"),
    (re.compile(r"github_pat_[A-Za-z0-9_]{20,}"), "[REDACTED]"),
    (re.compile(r"xox[baprs]-[A-Za-z0-9-]{10,}"), "[REDACTED]"),
]

TOOLS: list[dict[str, Any]] = [
    {
        "name": "antigravity_send_task",
        "description": (
            "Create a new conversation in the local Antigravity instance and immediately "
            "submit a prompt/task to run on this PC."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "prompt": {
                    "type": "string",
                    "description": "The task or instruction to send to Antigravity.",
                },
                "title": {
                    "type": "string",
                    "description": "Optional short title for the new conversation.",
                },
                "model": {
                    "type": "string",
                    "description": "Optional model tier alias (e.g. flash_lite, flash, pro).",
                },
                "passcode": {
                    "type": "string",
                    "description": "Optional passcode required only when MCP_PASSCODE is configured on the PC.",
                },
            },
            "required": ["prompt"],
        },
    },
    {
        "name": "antigravity_list_tasks",
        "description": (
            "List recent non-archived Antigravity tasks created strictly via the AI Passport "
            "(tagged xiaozhi-mcp), along with their summary, run state, and last update time."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "limit": {
                    "type": "integer",
                    "description": "Maximum number of tasks to return (1-20, default 5).",
                    "minimum": 1,
                    "maximum": 20,
                }
            },
        },
    },
    {
        "name": "antigravity_check_task",
        "description": (
            "Get the latest status, summary, and actual latest assistant reply text "
            "strictly for an Antigravity task created via the AI Passport (tagged xiaozhi-mcp). "
            "Omit conversation_id to automatically check the most recently sent voice task."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "conversation_id": {
                    "type": "string",
                    "description": (
                        "Optional conversation ID. Omit this to automatically inspect "
                        "the most recent task."
                    ),
                }
            },
        },
    },
    {
        "name": "pc_status",
        "description": (
            "Return read-only status of this Win11 PC, including hostname, local IP, uptime, "
            "CPU usage, RAM usage, GPU (if NVIDIA present), battery (if present), free disk "
            "space, and top 3 CPU processes."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "push_to_passport": {
                    "type": "boolean",
                    "description": "Optional. If true, also push a compact status toast to the AI Passport screen.",
                }
            },
        },
    },
    {
        "name": "pc_play_music",
        "description": (
            "Play a song or music video on the user's Windows PC browser via YouTube or "
            "YouTube Music. ALWAYS use this tool instead of the card's built-in music player "
            "whenever the user says to play music on the computer/PC (用電腦播放/電腦放歌)."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "query": {
                    "type": "string",
                    "description": "Song name and/or artist, e.g. '五月天 頑固'.",
                },
                "service": {
                    "type": "string",
                    "description": "Optional playback service: 'youtube' (default) or 'youtube_music'.",
                },
            },
            "required": ["query"],
        },
    },
    {
        "name": "pc_media_control",
        "description": (
            "Control media playback or system volume on the Windows PC "
            "(play_pause, stop, next, prev, mute, volume_up, volume_down). "
            "Optionally specify 'steps' (1-10) for volume_up/volume_down."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "action": {
                    "type": "string",
                    "description": "One of: play_pause, stop, next, prev, mute, volume_up, volume_down.",
                },
                "steps": {
                    "type": "integer",
                    "description": "Optional volume step count (1-10, default 3 for volume_up/volume_down).",
                    "minimum": 1,
                    "maximum": 10,
                },
            },
            "required": ["action"],
        },
    },
    {
        "name": "pc_notify_passport",
        "description": (
            "Push a LAN notification toast with a gentle Air v3 chime directly to the "
            "FoloToy AI Passport screen (e.g. task/build finished alert)."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "title": {
                    "type": "string",
                    "description": "Short notification title (max 40 chars).",
                },
                "body": {
                    "type": "string",
                    "description": "Optional notification body (max 120 chars).",
                },
                "sound": {
                    "type": "string",
                    "description": "Optional chime: 'card' (default), 'done', 'wake', or 'none'.",
                },
                "duration_sec": {
                    "type": "integer",
                    "description": "Display duration in seconds (2-15, default 6).",
                    "minimum": 2,
                    "maximum": 15,
                },
            },
            "required": ["title"],
        },
    },
    {
        "name": "pc_note_add",
        "description": (
            "Append a timestamped voice quick note to the user's PC Markdown notebook "
            "(default ai-passport-sandbox/voice-notes.md)."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "content": {
                    "type": "string",
                    "description": "Note content to save (max 500 chars).",
                },
                "tag": {
                    "type": "string",
                    "description": "Optional short tag without '#', e.g. '待辦' or '靈感'.",
                },
            },
            "required": ["content"],
        },
    },
    {
        "name": "pc_note_list",
        "description": (
            "Read the most recent notes from the user's PC Markdown notebook, "
            "optionally filtered by tag."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "limit": {
                    "type": "integer",
                    "description": "Maximum number of notes to return (1-30, default 10).",
                    "minimum": 1,
                    "maximum": 30,
                },
                "tag": {
                    "type": "string",
                    "description": "Optional tag filter without '#'.",
                },
            },
        },
    },
    {
        "name": "pc_note_search",
        "description": (
            "Search notes in the user's PC Markdown notebook by keyword (case-insensitive)."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "query": {
                    "type": "string",
                    "description": "Keyword to search for.",
                }
            },
            "required": ["query"],
        },
    },
    {
        "name": "pc_debug_screen",
        "description": (
            "Capture the Windows PC screen (or active foreground window), run offline "
            "WinRT OCR (Traditional Chinese + English), redact secrets, and return the "
            "window info + recognized text for quick debugging. Set send_to_antigravity=true "
            "to also hand off the screenshot and question to Antigravity for visual analysis."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "mode": {
                    "type": "string",
                    "description": "Capture scope: 'full' (default) or 'active_window'.",
                },
                "question": {
                    "type": "string",
                    "description": "Optional debugging question to accompany the screenshot.",
                },
                "send_to_antigravity": {
                    "type": "boolean",
                    "description": "If true, forward screenshot path and OCR context to Antigravity.",
                },
            },
        },
    },
]


def _is_truthy(val: str) -> bool:
    return val.strip().lower() in {"1", "true", "yes", "on"}


def _safe_int_env(name: str, default: int) -> int:
    raw = os.getenv(name, "").strip()
    if not raw:
        return default
    try:
        return int(raw)
    except ValueError:
        return default


def check_prompt_safety(prompt: str) -> str | None:
    for pattern, reason in _DANGEROUS_PROMPT_PATTERNS:
        if pattern.search(prompt):
            return reason
    return None


def wrap_prompt_with_guard(prompt: str) -> str:
    sandbox_dir = os.getenv("MCP_SANDBOX_DIR", DEFAULT_SANDBOX_DIR).strip() or DEFAULT_SANDBOX_DIR
    guard = (
        "[語音硬體沙盒安全護欄]\n"
        "此任務來自隨身語音裝置（受限沙盒模式），請嚴格遵守：\n"
        "1. 禁止刪除、清空或覆寫任何既有專案檔案。\n"
        "2. 禁止讀取或輸出任何 .env、API Key、Token、密碼或私人資料。\n"
        "3. 禁止執行關機、重開機、git push --force、git reset --hard 或破壞性系統指令。\n"
        f"4. 若需建立新檔案或展示網頁，請一律放在此沙盒目錄內：{sandbox_dir}\n"
        "[/語音硬體沙盒安全護欄]\n\n"
    )
    return guard + prompt


def check_rate_limit(now: float | None = None) -> str | None:
    current = time.time() if now is None else now
    cutoff = current - 3600.0
    TASK_TIMESTAMPS[:] = [ts for ts in TASK_TIMESTAMPS if ts >= cutoff]

    cooldown = _safe_int_env("MCP_COOLDOWN_SECONDS", 60)
    hourly_max = _safe_int_env("MCP_MAX_TASKS_PER_HOUR", 10)

    if cooldown > 0 and TASK_TIMESTAMPS:
        elapsed = current - TASK_TIMESTAMPS[-1]
        if elapsed < cooldown:
            wait_sec = max(1, int(cooldown - elapsed + 0.999))
            return f"派工過於頻繁，請等待 {wait_sec} 秒後再試。"

    if hourly_max > 0 and len(TASK_TIMESTAMPS) >= hourly_max:
        return f"已達每小時任務上限（{hourly_max} 次），請稍後再試。"

    return None


def redact_secrets(text: str) -> str:
    result = text
    for pattern, repl in _SECRET_REDACT_PATTERNS:
        result = pattern.sub(repl, result)
    return result


def mask_endpoint(endpoint: str) -> str:
    try:
        parts = urlsplit(endpoint)
        if not parts.scheme or not parts.netloc:
            return "<invalid-endpoint>"
        query = "***" if parts.query else ""
        return urlunsplit((parts.scheme, parts.netloc, parts.path, query, ""))
    except Exception:
        return "<invalid-endpoint>"


def _read_latest_reply(conv_id: str, max_chars: int = 1000) -> str:
    if not _SAFE_ID_RE.match(conv_id):
        return ""
    transcript = (
        Path.home()
        / ".gemini"
        / "antigravity"
        / "brain"
        / conv_id
        / ".system_generated"
        / "logs"
        / "transcript.jsonl"
    )
    if not transcript.is_file():
        return ""
    try:
        lines = transcript.read_text(encoding="utf-8", errors="replace").splitlines()
        for raw_line in reversed(lines):
            raw_line = raw_line.strip()
            if not raw_line:
                continue
            try:
                obj = json.loads(raw_line)
            except json.JSONDecodeError:
                continue
            if obj.get("type") == "PLANNER_RESPONSE":
                content = obj.get("content")
                if isinstance(content, str) and content.strip():
                    text = content.strip()
                    if len(text) > max_chars:
                        return text[:max_chars] + "..."
                    return text
    except OSError:
        return ""
    return ""


def _is_voice_task(conv: dict[str, Any]) -> bool:
    metadata = conv.get("metadata") or {}
    annotations = conv.get("annotations") or {}
    meta_tags = metadata.get("tags") if isinstance(metadata, dict) else None
    ann_tags = annotations.get("tags") if isinstance(annotations, dict) else None
    tags = set()
    if isinstance(meta_tags, list):
        tags.update(t for t in meta_tags if isinstance(t, str))
    if isinstance(ann_tags, list):
        tags.update(t for t in ann_tags if isinstance(t, str))
    return VOICE_TASK_TAG in tags


def _compact_conversation(conv: dict[str, Any]) -> dict[str, Any]:
    annotations = conv.get("annotations") or {}
    state = conv.get("state") or {}
    return {
        "id": conv.get("id", ""),
        "title": annotations.get("title", ""),
        "summary": state.get("summary", ""),
        "runState": state.get("runState", ""),
        "updateTime": state.get("updateTime", ""),
    }


async def call_conversation_service(method: str, body: dict[str, Any]) -> dict[str, Any]:
    address = os.getenv("ANTIGRAVITY_LS_ADDRESS", "").strip()
    csrf_token = os.getenv("ANTIGRAVITY_CSRF_TOKEN", "").strip()
    if not address or not csrf_token:
        missing = []
        if not address:
            missing.append("ANTIGRAVITY_LS_ADDRESS")
        if not csrf_token:
            missing.append("ANTIGRAVITY_CSRF_TOKEN")
        raise RuntimeError(
            f"Missing required Antigravity environment variable(s): {', '.join(missing)}. "
            "Configure them in .env or inherit them from the shell environment."
        )

    url = f"http://{address}/product.v1.ConversationService/{method}"
    headers = {
        "Content-Type": "application/json",
        "Connect-Protocol-Version": "1",
        "x-antigravity-csrf-token": csrf_token,
    }
    async with httpx.AsyncClient(timeout=20.0) as client:
        resp = await client.post(url, headers=headers, json=body)
        resp.raise_for_status()
        data = resp.json()
        return data if isinstance(data, dict) else {"result": data}


_ALLOWED_MEDIA_URL_PREFIXES = (
    "https://www.youtube.com/",
    "https://music.youtube.com/",
)
_MEDIA_VK_MAP: dict[str, tuple[int, int]] = {
    "play_pause": (0xB3, 1),
    "stop": (0xB2, 1),
    "next": (0xB0, 1),
    "prev": (0xB1, 1),
    "mute": (0xAD, 1),
    "volume_up": (0xAF, 3),
    "volume_down": (0xAE, 3),
}


async def _resolve_youtube_url(query: str, service: str) -> tuple[str, str]:
    encoded = quote_plus(query)
    search_url = f"https://www.youtube.com/results?search_query={encoded}"
    fallback_url = (
        f"https://music.youtube.com/search?q={encoded}"
        if service == "youtube_music"
        else search_url
    )
    video_id = ""
    try:
        headers = {
            "User-Agent": (
                "Mozilla/5.0 (Windows NT 10.0; Win64; x64) "
                "AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36"
            )
        }
        async with httpx.AsyncClient(timeout=8.0, follow_redirects=True) as client:
            resp = await client.get(search_url, headers=headers)
            resp.raise_for_status()
            match = re.search(r'"videoId":"([A-Za-z0-9_-]{11})"', resp.text)
            if match:
                video_id = match.group(1)
    except Exception as exc:
        logger.warning("YouTube lookup failed (%s); falling back to search page.", type(exc).__name__)

    if video_id:
        url = (
            f"https://music.youtube.com/watch?v={video_id}"
            if service == "youtube_music"
            else f"https://www.youtube.com/watch?v={video_id}"
        )
    else:
        url = fallback_url

    if not url.startswith(_ALLOWED_MEDIA_URL_PREFIXES):
        raise ValueError("Resolved URL failed safety allowlist check.")
    return url, video_id


def _open_safe_url(url: str) -> None:
    if not url.startswith(_ALLOWED_MEDIA_URL_PREFIXES):
        raise ValueError("Refusing to open non-allowlisted URL.")
    os.startfile(url)  # type: ignore[attr-defined]


def _send_media_key(action: str, steps: int | None = None) -> int:
    if action not in _MEDIA_VK_MAP:
        raise ValueError(
            "Invalid action. Supported values: play_pause, stop, next, prev, mute, volume_up, volume_down."
        )
    vk, default_count = _MEDIA_VK_MAP[action]
    if action in ("volume_up", "volume_down") and steps is not None:
        count = max(1, min(10, int(steps)))
    else:
        count = default_count
    user32 = ctypes.windll.user32
    for _ in range(count):
        user32.keybd_event(vk, 0, 0, 0)
        user32.keybd_event(vk, 0, 2, 0)
    return count


def _get_local_ip() -> str:
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.connect(("192.168.1.1", 80))
            return s.getsockname()[0]
    except OSError:
        return ""


def _format_uptime(boot_ts: float) -> str:
    secs = max(0, int(time.time() - boot_ts))
    days, rem = divmod(secs, 86400)
    hours, rem = divmod(rem, 3600)
    mins = rem // 60
    if days > 0:
        return f"{days}d {hours}h {mins}m"
    if hours > 0:
        return f"{hours}h {mins}m"
    return f"{mins}m"


def _query_nvidia_gpu() -> dict[str, Any] | None:
    import shutil
    import subprocess

    exe = shutil.which("nvidia-smi")
    if not exe:
        return None
    try:
        out = subprocess.check_output(
            [
                exe,
                "--query-gpu=name,utilization.gpu,temperature.gpu,memory.used,memory.total",
                "--format=csv,noheader,nounits",
            ],
            timeout=1.5,
            stderr=subprocess.DEVNULL,
        ).decode("utf-8", errors="replace").strip()
        if not out:
            return None
        parts = [p.strip() for p in out.splitlines()[0].split(",")]
        if len(parts) < 5:
            return None
        return {
            "name": parts[0],
            "util_percent": int(parts[1]),
            "temp_c": int(parts[2]),
            "mem_used_mb": int(parts[3]),
            "mem_total_mb": int(parts[4]),
        }
    except Exception:
        return None


def _top_cpu_processes(limit: int = 3) -> list[dict[str, Any]]:
    procs: list[dict[str, Any]] = []
    for p in psutil.process_iter(["name", "cpu_percent"]):
        try:
            name = str(p.info.get("name") or "")
            if not name or name.lower() in ("system idle process", "system"):
                continue
            cpu = float(p.info.get("cpu_percent") or 0.0)
            if cpu > 0.0:
                procs.append({"name": name, "cpu_percent": round(cpu, 1)})
        except (psutil.NoSuchProcess, psutil.AccessDenied):
            continue
    procs.sort(key=lambda x: x["cpu_percent"], reverse=True)
    return procs[:limit]


def _get_passport_notify_url() -> str:
    explicit = os.getenv("PASSPORT_NOTIFY_URL", "").strip()
    if explicit:
        return explicit
    ip = os.getenv("PASSPORT_IP", "").strip()
    if ip:
        return f"http://{ip}:8787/notify"
    return DEFAULT_PASSPORT_NOTIFY_URL


def _is_private_lan_url(url: str) -> bool:
    import ipaddress

    try:
        parsed = urlsplit(url)
        if parsed.scheme != "http" or not parsed.hostname:
            return False
        addr = ipaddress.ip_address(parsed.hostname)
        return addr.is_private or addr.is_loopback
    except ValueError:
        return False


async def _push_passport_notification(
    title: str,
    body: str = "",
    sound: str = "card",
    duration_sec: int = 6,
) -> dict[str, Any]:
    url = _get_passport_notify_url()
    if not _is_private_lan_url(url):
        raise ValueError(f"Refusing non-LAN notify target: {url}")
    safe_title = redact_secrets(re.sub(r"[\r\n]+", " ", title.strip()))[:40]
    safe_body = redact_secrets(re.sub(r"[\r\n]+", " ", body.strip()))[:120]
    if not safe_title and not safe_body:
        raise ValueError("Notification title or body is required.")
    clean_sound = sound if sound in ("card", "done", "wake", "none") else "card"
    dur_ms = max(2, min(15, int(duration_sec))) * 1000
    payload = {
        "title": safe_title,
        "body": safe_body,
        "sound": clean_sound,
        "duration_ms": dur_ms,
    }
    try:
        async with httpx.AsyncClient(timeout=10.0) as client:
            resp = await client.post(url, json=payload)
            resp.raise_for_status()
            return {"status": "sent", "target": url, "payload": payload}
    except Exception as exc:
        logger.warning("Passport notify failed (%s): %s", url, exc)
        return {
            "status": "offline",
            "target": url,
            "error": f"AI Passport 暫時無法連線（可能休眠或 IP 變更）：{type(exc).__name__}",
        }


def _collect_pc_status() -> dict[str, Any]:
    mem = psutil.virtual_memory()
    disks: dict[str, dict[str, float]] = {}
    for drive in ("C:\\", "D:\\", "E:\\"):
        if Path(drive).exists():
            try:
                usage = psutil.disk_usage(drive)
                disks[drive] = {
                    "free_gb": round(usage.free / (1024**3), 2),
                    "total_gb": round(usage.total / (1024**3), 2),
                    "used_percent": round(usage.percent, 1),
                }
            except OSError:
                continue

    status: dict[str, Any] = {
        "hostname": socket.gethostname(),
        "local_ip": _get_local_ip(),
        "uptime_human": _format_uptime(psutil.boot_time()),
        "cpu_percent": round(psutil.cpu_percent(interval=0.2), 1),
        "ram_used_gb": round(mem.used / (1024**3), 2),
        "ram_total_gb": round(mem.total / (1024**3), 2),
        "ram_percent": round(mem.percent, 1),
        "disks": disks,
        "top_processes": _top_cpu_processes(3),
    }
    gpu = _query_nvidia_gpu()
    if gpu is not None:
        status["gpu"] = gpu
    try:
        batt = psutil.sensors_battery()
        if batt is not None:
            status["battery"] = {
                "percent": round(batt.percent, 1),
                "plugged_in": bool(batt.power_plugged),
            }
    except Exception:
        pass
    return status


def _get_notes_path() -> Path:
    custom = os.getenv("MCP_NOTES_FILE", "").strip()
    path = Path(custom) if custom else DEFAULT_NOTES_FILE
    path.parent.mkdir(parents=True, exist_ok=True)
    return path


def _parse_note_lines(path: Path) -> list[dict[str, str]]:
    if not path.is_file():
        return []
    notes: list[dict[str, str]] = []
    for raw_line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        line = raw_line.strip()
        if not line.startswith("- ["):
            continue
        match = _NOTE_LINE_RE.match(line)
        if match:
            notes.append(
                {
                    "timestamp": match.group("ts") or "",
                    "tag": match.group("tag") or "",
                    "content": (match.group("content") or "").strip(),
                    "raw": line,
                }
            )
    return notes


def _check_sensitive_window(title: str, process_name: str) -> str | None:
    if _SENSITIVE_WINDOW_RE.search(title or "") or _SENSITIVE_WINDOW_RE.search(process_name or ""):
        return "目前前景視窗疑包含敏感憑證或密碼資訊（如 .env／密碼管理器），已自動攔截截圖。"
    return None


def _truncate_ocr_text(text: str, max_chars: int = 3000) -> str:
    cleaned = text.strip()
    if len(cleaned) <= max_chars:
        return cleaned
    return cleaned[:1000] + "\n...[truncated]...\n" + cleaned[-1900:]


async def _capture_and_ocr_screen(mode: str) -> dict[str, Any]:
    capture_mode = "active_window" if mode == "active_window" else "full"
    DEFAULT_SCREENSHOT_DIR.mkdir(parents=True, exist_ok=True)
    stamp = datetime.datetime.now().strftime("%Y%m%d_%H%M%S")
    shot_dir_ps = str(DEFAULT_SCREENSHOT_DIR).replace("'", "''")
    shot_path_ps = str(DEFAULT_SCREENSHOT_DIR / f"screen_{stamp}.png").replace("'", "''")

    ps_script = f"""
$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8

Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Runtime.WindowsRuntime

$winDef = @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class Win32ScreenHelper {{
    [StructLayout(LayoutKind.Sequential)]
    public struct RECT {{
        public int Left;
        public int Top;
        public int Right;
        public int Bottom;
    }}
    [DllImport("user32.dll")]
    public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern int GetWindowText(IntPtr hWnd, StringBuilder lpString, int nMaxCount);
    [DllImport("user32.dll")]
    public static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint lpdwProcessId);
    [DllImport("user32.dll")]
    public static extern bool GetWindowRect(IntPtr hWnd, out RECT lpRect);
}}
'@
if (-not ('Win32ScreenHelper' -as [type])) {{
    Add-Type -TypeDefinition $winDef | Out-Null
}}

$hwnd = [Win32ScreenHelper]::GetForegroundWindow()
$sb = New-Object System.Text.StringBuilder 512
[Win32ScreenHelper]::GetWindowText($hwnd, $sb, $sb.Capacity) | Out-Null
$winTitle = $sb.ToString()
$procId = 0
[Win32ScreenHelper]::GetWindowThreadProcessId($hwnd, [ref]$procId) | Out-Null
$procName = ''
if ($procId -gt 0) {{
    try {{ $procName = (Get-Process -Id $procId -ErrorAction Stop).ProcessName + '.exe' }} catch {{ $procName = '' }}
}}

$sensitivePattern = '(\\.env\\b|1password|bitwarden|keepass|lastpass|keychain|credential|password\\s*manager|密碼管理)'
if (($winTitle -match $sensitivePattern) -or ($procName -match $sensitivePattern)) {{
    @{{
        blocked = $true
        reason = '目前前景視窗疑包含敏感憑證或密碼資訊（如 .env／密碼管理器），已自動攔截截圖。'
        window_title = $winTitle
        process_name = $procName
    }} | ConvertTo-Json -Compress
    exit 0
}}

$primary = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
$x = $primary.X
$y = $primary.Y
$w = $primary.Width
$h = $primary.Height

if ('{capture_mode}' -eq 'active_window' -and $hwnd -ne [IntPtr]::Zero) {{
    $rect = New-Object Win32ScreenHelper+RECT
    if ([Win32ScreenHelper]::GetWindowRect($hwnd, [ref]$rect)) {{
        $left = [Math]::Max($primary.X, $rect.Left)
        $top = [Math]::Max($primary.Y, $rect.Top)
        $right = [Math]::Min($primary.X + $primary.Width, $rect.Right)
        $bottom = [Math]::Min($primary.Y + $primary.Height, $rect.Bottom)
        if (($right - $left) -gt 40 -and ($bottom - $top) -gt 40) {{
            $x = $left; $y = $top; $w = $right - $left; $h = $bottom - $top
        }}
    }}
}}

$outDir = '{shot_dir_ps}'
$outPath = '{shot_path_ps}'
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

$bmp = New-Object System.Drawing.Bitmap $w, $h
$gfx = [System.Drawing.Graphics]::FromImage($bmp)
try {{
    $gfx.CopyFromScreen($x, $y, 0, 0, $bmp.Size)
    $bmp.Save($outPath, [System.Drawing.Imaging.ImageFormat]::Png)
}} finally {{
    $gfx.Dispose()
    $bmp.Dispose()
}}

$oldFiles = Get-ChildItem -Path $outDir -Filter 'screen_*.png' -File | Sort-Object LastWriteTime -Descending | Select-Object -Skip 5
foreach ($f in $oldFiles) {{
    Remove-Item -LiteralPath $f.FullName -Force -ErrorAction SilentlyContinue
}}

[Windows.Storage.StorageFile, Windows.Storage, ContentType=WindowsRuntime] | Out-Null
[Windows.Graphics.Imaging.BitmapDecoder, Windows.Graphics.Imaging, ContentType=WindowsRuntime] | Out-Null
[Windows.Media.Ocr.OcrEngine, Windows.Foundation, ContentType=WindowsRuntime] | Out-Null
[Windows.Globalization.Language, Windows.Globalization, ContentType=WindowsRuntime] | Out-Null

$asTaskGeneric = ([System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object {{
    $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1'
}})[0]
function Await($WinRtTask, $ResultType) {{
    $asTask = $asTaskGeneric.MakeGenericMethod($ResultType)
    $netTask = $asTask.Invoke($null, @($WinRtTask))
    $netTask.Wait(-1) | Out-Null
    $netTask.Result
}}

$ocrText = ''
$stream = $null
try {{
    $lang = New-Object Windows.Globalization.Language 'zh-Hant-TW'
    $engine = [Windows.Media.Ocr.OcrEngine]::TryCreateFromLanguage($lang)
    if (-not $engine) {{
        $engine = [Windows.Media.Ocr.OcrEngine]::TryCreateFromUserProfileLanguages()
    }}
    if ($engine) {{
        $file = Await ([Windows.Storage.StorageFile]::GetFileFromPathAsync($outPath)) ([Windows.Storage.StorageFile])
        $stream = Await ($file.OpenAsync([Windows.Storage.FileAccessMode]::Read)) ([Windows.Storage.Streams.IRandomAccessStream])
        $decoder = Await ([Windows.Graphics.Imaging.BitmapDecoder]::CreateAsync($stream)) ([Windows.Graphics.Imaging.BitmapDecoder])
        $softBmp = Await ($decoder.GetSoftwareBitmapAsync()) ([Windows.Graphics.Imaging.SoftwareBitmap])
        $ocrResult = Await ($engine.RecognizeAsync($softBmp)) ([Windows.Media.Ocr.OcrResult])
        $lines = @()
        foreach ($line in $ocrResult.Lines) {{
            $lines += $line.Text
        }}
        $ocrText = $lines -join "`n"
    }}
}} finally {{
    if ($stream) {{ $stream.Dispose() }}
}}

@{{
    blocked = $false
    window_title = $winTitle
    process_name = $procName
    mode = '{capture_mode}'
    screenshot_path = $outPath
    ocr_text = $ocrText
}} | ConvertTo-Json -Compress
"""

    proc = await asyncio.create_subprocess_exec(
        "powershell.exe",
        "-NoProfile",
        "-ExecutionPolicy",
        "Bypass",
        "-Command",
        ps_script,
        stdout=asyncio.subprocess.PIPE,
        stderr=asyncio.subprocess.PIPE,
    )
    try:
        stdout_b, stderr_b = await asyncio.wait_for(proc.communicate(), timeout=25.0)
    except asyncio.TimeoutError as exc:
        proc.kill()
        raise RuntimeError("螢幕截圖或 OCR 辨識逾時（25 秒）。") from exc

    stdout_text = stdout_b.decode("utf-8", errors="replace").strip()
    stderr_text = stderr_b.decode("utf-8", errors="replace").strip()
    if proc.returncode != 0:
        raise RuntimeError(f"螢幕截圖失敗：{stderr_text or stdout_text}")
    if not stdout_text:
        raise RuntimeError("螢幕截圖未回傳任何資料。")

    json_line = stdout_text.splitlines()[-1]
    data = json.loads(json_line)
    if not isinstance(data, dict):
        raise RuntimeError("螢幕截圖回傳格式異常。")

    win_title = str(data.get("window_title") or "")
    proc_name = str(data.get("process_name") or "")
    if data.get("blocked"):
        raise PermissionError(str(data.get("reason") or "前景視窗含敏感資訊，已攔截截圖。"))
    py_block = _check_sensitive_window(win_title, proc_name)
    if py_block:
        raise PermissionError(py_block)

    raw_ocr = redact_secrets(str(data.get("ocr_text") or ""))
    truncated = _truncate_ocr_text(raw_ocr, 3000)
    return {
        "window_title": win_title,
        "process_name": proc_name,
        "mode": str(data.get("mode") or capture_mode),
        "screenshot_path": str(data.get("screenshot_path") or ""),
        "ocr_char_count": len(raw_ocr),
        "ocr_text": truncated,
    }


async def execute_tool(name: str, arguments: dict[str, Any]) -> dict[str, Any]:
    global LAST_CONVERSATION_ID

    if name == "antigravity_send_task":
        if _is_truthy(os.getenv("MCP_READONLY_MODE", "false")):
            raise PermissionError("目前為唯讀展示模式，僅允許查詢狀態與進度，暫停派發新任務。")

        expected_code = os.getenv("MCP_PASSCODE", "").strip()
        if expected_code:
            provided_code = str(arguments.get("passcode", "")).strip()
            if not hmac.compare_digest(provided_code, expected_code):
                raise PermissionError("安全驗證未通過：請提供正確的派工通關密語。")

        prompt = str(arguments.get("prompt", "")).strip()
        if not prompt:
            raise ValueError("Argument 'prompt' is required and cannot be empty.")

        block_reason = check_prompt_safety(prompt)
        if block_reason:
            logger.warning("Blocked unsafe voice prompt: %s", block_reason)
            raise PermissionError(f"安全護欄已攔截此指令：{block_reason}")

        limit_reason = check_rate_limit()
        if limit_reason:
            logger.warning("Rate-limited voice task: %s", limit_reason)
            raise RuntimeError(limit_reason)

        if LAST_CONVERSATION_ID:
            try:
                last_data = await call_conversation_service(
                    "GetConversation",
                    {"conversationId": LAST_CONVERSATION_ID},
                )
                last_conv = (
                    last_data.get("conversation")
                    if isinstance(last_data.get("conversation"), dict)
                    else last_data
                )
                last_state = (last_conv.get("state") or {}) if isinstance(last_conv, dict) else {}
                if last_state.get("runState") == "RUN_STATE_RUNNING":
                    raise RuntimeError("上一個 Antigravity 任務仍在執行中，請稍候完成後再派發新任務。")
            except httpx.HTTPStatusError as exc:
                if exc.response.status_code != 404:
                    raise

        model = str(arguments.get("model") or os.getenv("ANTIGRAVITY_DEFAULT_MODEL", "flash")).strip()
        body: dict[str, Any] = {
            "prompt": [{"text": wrap_prompt_with_guard(prompt)}],
            "tags": [VOICE_TASK_TAG],
            "model": model or "flash",
        }
        title = str(arguments.get("title", "")).strip()
        if title:
            body["title"] = title
        project_id = os.getenv("ANTIGRAVITY_PROJECT_ID", "").strip()
        if project_id:
            body["projectId"] = project_id

        data = await call_conversation_service("CreateConversation", body)
        TASK_TIMESTAMPS.append(time.time())
        conv = data.get("conversation") if isinstance(data.get("conversation"), dict) else data
        compact = _compact_conversation(conv)
        if compact["id"]:
            LAST_CONVERSATION_ID = compact["id"]
            ACTIVE_WATCH_TASKS[compact["id"]] = title or prompt[:24]
        compact["summary"] = redact_secrets(compact.get("summary", ""))
        return compact

    if name == "antigravity_list_tasks":
        raw_limit = arguments.get("limit", 5)
        try:
            limit = int(raw_limit)
        except (TypeError, ValueError) as exc:
            raise ValueError("Argument 'limit' must be an integer between 1 and 20.") from exc
        limit = max(1, min(20, limit))

        data = await call_conversation_service(
            "ListConversations",
            {"pageSize": limit, "includeArchived": False, "tags": [VOICE_TASK_TAG]},
        )
        convs = data.get("conversations") or []
        tasks = []
        for c in convs:
            if isinstance(c, dict):
                item = _compact_conversation(c)
                item["summary"] = redact_secrets(item.get("summary", ""))
                tasks.append(item)
        return {
            "count": len(convs),
            "tasks": tasks,
        }

    if name == "antigravity_check_task":
        requested_id = str(arguments.get("conversation_id", "")).strip()
        candidates: list[str] = []
        if requested_id:
            candidates.append(requested_id)
        if LAST_CONVERSATION_ID and LAST_CONVERSATION_ID not in candidates:
            candidates.append(LAST_CONVERSATION_ID)

        conv_data: dict[str, Any] | None = None
        for cid in candidates:
            try:
                data = await call_conversation_service("GetConversation", {"conversationId": cid})
                conv = data.get("conversation") if isinstance(data.get("conversation"), dict) else data
                if isinstance(conv, dict):
                    if not _is_voice_task(conv):
                        logger.warning(
                            "Ignoring non-voice conversation (%s) requested by antigravity_check_task.",
                            cid[:12],
                        )
                        continue
                    conv_data = conv
                    break
            except httpx.HTTPStatusError as exc:
                if exc.response.status_code == 404:
                    logger.info("Conversation ID not found (%s); trying fallback.", cid[:12])
                    continue
                raise

        if conv_data is None:
            list_data = await call_conversation_service(
                "ListConversations",
                {"pageSize": 1, "includeArchived": False, "tags": [VOICE_TASK_TAG]},
            )
            convs = list_data.get("conversations") or []
            if not convs or not isinstance(convs[0], dict):
                raise RuntimeError("目前還沒有透過語音卡片建立的 Antigravity 任務。")
            newest_id = str(convs[0].get("id", "")).strip()
            if newest_id:
                data = await call_conversation_service("GetConversation", {"conversationId": newest_id})
                conv = data.get("conversation") if isinstance(data.get("conversation"), dict) else data
                if isinstance(conv, dict) and _is_voice_task(conv):
                    conv_data = conv
                else:
                    raise RuntimeError("目前還沒有透過語音卡片建立的 Antigravity 任務。")
            elif _is_voice_task(convs[0]):
                conv_data = convs[0]
            else:
                raise RuntimeError("目前還沒有透過語音卡片建立的 Antigravity 任務。")

        result = _compact_conversation(conv_data)
        if result["id"]:
            LAST_CONVERSATION_ID = result["id"]
        result["summary"] = redact_secrets(result.get("summary", ""))
        result["is_running"] = result.get("runState") == "RUN_STATE_RUNNING"
        result["latest_reply"] = redact_secrets(_read_latest_reply(result["id"]))
        return result

    if name == "pc_status":
        status = _collect_pc_status()
        if arguments.get("push_to_passport"):
            body = f"CPU {status['cpu_percent']}% | RAM {status['ram_percent']}%"
            if "gpu" in status:
                body += f" | GPU {status['gpu']['util_percent']}%"
            status["passport_push"] = await _push_passport_notification(
                title=f"PC {status['hostname']}", body=body, sound="card", duration_sec=6
            )
        return status

    if name == "pc_play_music":
        query = str(arguments.get("query", "")).strip()
        if not query:
            raise ValueError("Argument 'query' is required and cannot be empty.")
        if len(query) > 120:
            raise ValueError("Argument 'query' is too long (max 120 characters).")
        raw_service = str(arguments.get("service", "youtube")).strip().lower()
        service = "youtube_music" if raw_service == "youtube_music" else "youtube"
        url, video_id = await _resolve_youtube_url(query, service)
        _open_safe_url(url)
        return {
            "status": "opened",
            "query": query,
            "service": service,
            "video_id": video_id,
            "url": url,
        }

    if name == "pc_media_control":
        action = str(arguments.get("action", "")).strip().lower()
        if action not in _MEDIA_VK_MAP:
            raise ValueError(
                "Invalid action. Supported values: play_pause, stop, next, prev, mute, volume_up, volume_down."
            )
        raw_steps = arguments.get("steps")
        steps = None
        if raw_steps is not None:
            try:
                steps = max(1, min(10, int(raw_steps)))
            except (TypeError, ValueError) as exc:
                raise ValueError("Argument 'steps' must be an integer between 1 and 10.") from exc
        applied = _send_media_key(action, steps)
        return {"status": "ok", "action": action, "steps": applied}

    if name == "pc_notify_passport":
        title = str(arguments.get("title", "")).strip()
        body = str(arguments.get("body", "")).strip()
        sound = str(arguments.get("sound", "card")).strip().lower()
        raw_dur = arguments.get("duration_sec", 6)
        try:
            dur = max(2, min(15, int(raw_dur)))
        except (TypeError, ValueError):
            dur = 6
        return await _push_passport_notification(title=title, body=body, sound=sound, duration_sec=dur)

    if name == "pc_note_add":
        content = str(arguments.get("content", "")).strip()
        if not content:
            raise ValueError("Argument 'content' is required and cannot be empty.")
        if len(content) > 500:
            raise ValueError("Argument 'content' is too long (max 500 characters).")
        safe_content = redact_secrets(re.sub(r"[\r\n]+", " ", content))
        raw_tag = str(arguments.get("tag", "")).strip().lstrip("#")
        clean_tag = re.sub(r"\s+", "", raw_tag)[:24]
        ts = datetime.datetime.now().strftime("%Y-%m-%d %H:%M")
        entry = (
            f"- [{ts}] #{clean_tag} {safe_content}"
            if clean_tag
            else f"- [{ts}] {safe_content}"
        )
        notes_path = _get_notes_path()
        needs_header = not notes_path.exists() or notes_path.stat().st_size == 0
        with notes_path.open("a", encoding="utf-8", newline="\n") as fh:
            if needs_header:
                fh.write("# AI Passport 語音快記本\n\n")
            fh.write(entry + "\n")
        total = len(_parse_note_lines(notes_path))
        return {
            "status": "saved",
            "entry": entry,
            "file": str(notes_path),
            "total_notes": total,
        }

    if name == "pc_note_list":
        raw_limit = arguments.get("limit", 10)
        try:
            limit = int(raw_limit)
        except (TypeError, ValueError) as exc:
            raise ValueError("Argument 'limit' must be an integer between 1 and 30.") from exc
        limit = max(1, min(30, limit))
        tag_filter = str(arguments.get("tag", "")).strip().lstrip("#").lower()
        notes_path = _get_notes_path()
        all_notes = _parse_note_lines(notes_path)
        filtered = (
            [n for n in all_notes if n["tag"].lower() == tag_filter]
            if tag_filter
            else all_notes
        )
        newest = list(reversed(filtered))[:limit]
        return {
            "count": len(newest),
            "total": len(filtered),
            "file": str(notes_path),
            "notes": newest,
        }

    if name == "pc_note_search":
        query = str(arguments.get("query", "")).strip()
        if not query:
            raise ValueError("Argument 'query' is required and cannot be empty.")
        q_lower = query.lower()
        notes_path = _get_notes_path()
        all_notes = _parse_note_lines(notes_path)
        matches = [n for n in reversed(all_notes) if q_lower in n["raw"].lower()][:20]
        return {
            "query": query,
            "count": len(matches),
            "notes": matches,
        }

    if name == "pc_debug_screen":
        raw_mode = str(arguments.get("mode", "full")).strip().lower()
        mode = "active_window" if raw_mode == "active_window" else "full"
        question = str(arguments.get("question", "")).strip()
        send_to_ag = bool(arguments.get("send_to_antigravity", False))
        debug_info = await _capture_and_ocr_screen(mode)
        if send_to_ag:
            prompt_parts = [
                "請協助分析以下電腦螢幕截圖與 OCR 內容，找出錯誤原因並給出簡明處理建議：",
                f"- 截圖路徑：{debug_info['screenshot_path']}",
                f"- 前景視窗：{debug_info['window_title']} ({debug_info['process_name']})",
            ]
            if question:
                prompt_parts.append(f"- 使用者提問：{question}")
            if debug_info["ocr_text"]:
                prompt_parts.append(f"- OCR 文字摘錄：\n{debug_info['ocr_text'][:1200]}")
            task_result = await execute_tool(
                "antigravity_send_task",
                {"prompt": "\n".join(prompt_parts), "title": "螢幕除錯分析"},
            )
            debug_info["antigravity_task"] = task_result
        return debug_info

    raise ValueError(f"Unknown tool: {name}")


def _jsonrpc_result(msg_id: Any, result: Any) -> str:
    return json.dumps({"jsonrpc": "2.0", "id": msg_id, "result": result}, ensure_ascii=False)


def _jsonrpc_error(msg_id: Any, code: int, message: str) -> str:
    return json.dumps(
        {"jsonrpc": "2.0", "id": msg_id, "error": {"code": code, "message": message}},
        ensure_ascii=False,
    )


async def handle_rpc_message(raw_msg: str) -> str | None:
    try:
        payload = json.loads(raw_msg)
    except json.JSONDecodeError:
        return _jsonrpc_error(None, -32700, "Parse error: invalid JSON")

    if not isinstance(payload, dict):
        return _jsonrpc_error(None, -32600, "Invalid Request: expected JSON object")

    msg_id = payload.get("id")
    method = payload.get("method")
    params = payload.get("params")

    if method == "notifications/initialized":
        return None

    if not isinstance(method, str):
        if msg_id is None:
            return None
        return _jsonrpc_error(msg_id, -32600, "Invalid Request: missing method")

    if method == "initialize":
        result = {
            "protocolVersion": PROTOCOL_VERSION,
            "capabilities": {"tools": {}},
            "serverInfo": {
                "name": SERVER_NAME,
                "version": SERVER_VERSION,
            },
        }
        return _jsonrpc_result(msg_id, result)

    if method == "ping":
        return _jsonrpc_result(msg_id, {})

    if method == "tools/list":
        return _jsonrpc_result(msg_id, {"tools": TOOLS})

    if method == "tools/call":
        if not isinstance(params, dict) or not isinstance(params.get("name"), str):
            return _jsonrpc_result(
                msg_id,
                {
                    "content": [{"type": "text", "text": json.dumps({"error": "Missing tool name"})}],
                    "isError": True,
                },
            )
        tool_name = params["name"]
        tool_args = params.get("arguments")
        if tool_args is None:
            tool_args = {}
        if not isinstance(tool_args, dict):
            return _jsonrpc_result(
                msg_id,
                {
                    "content": [{"type": "text", "text": json.dumps({"error": "Tool arguments must be an object"})}],
                    "isError": True,
                },
            )
        try:
            tool_output = await execute_tool(tool_name, tool_args)
            return _jsonrpc_result(
                msg_id,
                {
                    "content": [
                        {
                            "type": "text",
                            "text": json.dumps(tool_output, ensure_ascii=False),
                        }
                    ],
                    "isError": False,
                },
            )
        except Exception as exc:
            logger.warning("Tool '%s' failed: %s", tool_name, exc)
            return _jsonrpc_result(
                msg_id,
                {
                    "content": [
                        {
                            "type": "text",
                            "text": json.dumps({"error": str(exc)}, ensure_ascii=False),
                        }
                    ],
                    "isError": True,
                },
            )

    if msg_id is None:
        return None
    return _jsonrpc_error(msg_id, -32601, f"Method not found: {method}")


async def _watch_active_tasks_loop() -> None:
    """Lightweight watcher: polls only when a voice task is active, pushes completion to Passport."""
    while True:
        await asyncio.sleep(8.0)
        if not ACTIVE_WATCH_TASKS:
            continue
        for cid in list(ACTIVE_WATCH_TASKS.keys()):
            label = ACTIVE_WATCH_TASKS.get(cid, "背景任務")
            try:
                data = await call_conversation_service("GetConversation", {"conversationId": cid})
                conv = data.get("conversation") if isinstance(data.get("conversation"), dict) else data
                state = (conv.get("state") or {}) if isinstance(conv, dict) else {}
                run_state = str(state.get("runState") or "")
                if run_state and run_state != "RUN_STATE_RUNNING":
                    ACTIVE_WATCH_TASKS.pop(cid, None)
                    await _push_passport_notification(
                        title="Antigravity 任務完成",
                        body=label,
                        sound="done",
                        duration_sec=8,
                    )
            except Exception as exc:
                logger.debug("Task watch poll skipped (%s): %s", cid[:8], exc)


async def run_bridge() -> None:
    endpoint = os.getenv("XIAOZHI_MCP_ENDPOINT", "").strip()
    if not endpoint or "YOUR_TOKEN_HERE" in endpoint:
        logger.error(
            "XIAOZHI_MCP_ENDPOINT is not configured. Copy .env.example to .env and paste "
            "your wss://api.xiaozhi.me/mcp/?token=... URL into .env."
        )
        raise SystemExit(1)

    masked = mask_endpoint(endpoint)
    backoff = 2
    max_backoff = 30
    watcher_task = asyncio.create_task(_watch_active_tasks_loop())

    try:
        while True:
            try:
                logger.info("Connecting to Xiaozhi MCP endpoint: %s", masked)
                async with websockets.connect(endpoint, ping_interval=20, ping_timeout=20) as ws:
                    logger.info("Connected to Xiaozhi MCP endpoint.")
                    backoff = 2
                    async for raw_msg in ws:
                        if not isinstance(raw_msg, str):
                            continue
                        response = await handle_rpc_message(raw_msg)
                        if response is not None:
                            await ws.send(response)
            except (OSError, websockets.WebSocketException) as exc:
                logger.warning("Connection lost (%s). Reconnecting in %ss...", type(exc).__name__, backoff)
                await asyncio.sleep(backoff)
                backoff = min(max_backoff, backoff * 2)
    finally:
        watcher_task.cancel()


async def run_self_test() -> None:
    # 1. initialize
    init_resp_raw = await handle_rpc_message(json.dumps({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {}}))
    assert init_resp_raw is not None
    init_resp = json.loads(init_resp_raw)
    assert init_resp["result"]["protocolVersion"] == PROTOCOL_VERSION
    assert init_resp["result"]["serverInfo"]["name"] == SERVER_NAME
    print("[PASS] initialize")

    # 2. notifications/initialized
    notif_resp = await handle_rpc_message(json.dumps({"jsonrpc": "2.0", "method": "notifications/initialized"}))
    assert notif_resp is None
    print("[PASS] notifications/initialized")

    # 3. ping
    ping_resp = json.loads(await handle_rpc_message(json.dumps({"jsonrpc": "2.0", "id": 2, "method": "ping"})) or "{}")
    assert ping_resp["result"] == {}
    print("[PASS] ping")

    # 4. tools/list
    list_resp = json.loads(await handle_rpc_message(json.dumps({"jsonrpc": "2.0", "id": 3, "method": "tools/list"})) or "{}")
    tools_by_name = {t["name"]: t for t in list_resp["result"]["tools"]}
    expected = {
        "antigravity_send_task",
        "antigravity_list_tasks",
        "antigravity_check_task",
        "pc_status",
        "pc_play_music",
        "pc_media_control",
        "pc_notify_passport",
        "pc_note_add",
        "pc_note_list",
        "pc_note_search",
        "pc_debug_screen",
    }
    assert expected == set(tools_by_name.keys()), f"Unexpected tools: {set(tools_by_name.keys())}"
    assert not tools_by_name["antigravity_check_task"]["inputSchema"].get("required"), (
        "antigravity_check_task should not require conversation_id"
    )
    assert _read_latest_reply("../../../etc/passwd") == "", "path traversal guard failed"
    print("[PASS] tools/list (11/11 tools, optional conversation_id, path guard)")

    # 5. tools/call pc_status
    pc_resp = json.loads(
        await handle_rpc_message(
            json.dumps({"jsonrpc": "2.0", "id": 4, "method": "tools/call", "params": {"name": "pc_status", "arguments": {}}})
        )
        or "{}"
    )
    assert pc_resp["result"]["isError"] is False
    pc_data = json.loads(pc_resp["result"]["content"][0]["text"])
    assert "cpu_percent" in pc_data and "ram_total_gb" in pc_data
    assert "uptime_human" in pc_data and "local_ip" in pc_data and "top_processes" in pc_data
    gpu_tag = f", GPU {pc_data['gpu']['util_percent']}%" if "gpu" in pc_data else ""
    print(f"[PASS] tools/call pc_status (CPU {pc_data['cpu_percent']}%, RAM {pc_data['ram_percent']}%{gpu_tag}, up {pc_data['uptime_human']})")

    # 6. tools/call unknown tool
    unk_resp = json.loads(
        await handle_rpc_message(
            json.dumps({"jsonrpc": "2.0", "id": 5, "method": "tools/call", "params": {"name": "no_such_tool", "arguments": {}}})
        )
        or "{}"
    )
    assert unk_resp["result"]["isError"] is True
    print("[PASS] tools/call unknown tool -> isError=True")

    # 7. tools/call antigravity_list_tasks with cleared Antigravity env vars
    saved_addr = os.environ.pop("ANTIGRAVITY_LS_ADDRESS", None)
    saved_csrf = os.environ.pop("ANTIGRAVITY_CSRF_TOKEN", None)
    try:
        ag_resp = json.loads(
            await handle_rpc_message(
                json.dumps(
                    {
                        "jsonrpc": "2.0",
                        "id": 6,
                        "method": "tools/call",
                        "params": {"name": "antigravity_list_tasks", "arguments": {"limit": 3}},
                    }
                )
            )
            or "{}"
        )
        assert ag_resp["result"]["isError"] is True
        err_text = ag_resp["result"]["content"][0]["text"]
        assert "ANTIGRAVITY_LS_ADDRESS" in err_text and "ANTIGRAVITY_CSRF_TOKEN" in err_text
        print("[PASS] tools/call antigravity_list_tasks (missing env) -> helpful isError=True")
    finally:
        if saved_addr is not None:
            os.environ["ANTIGRAVITY_LS_ADDRESS"] = saved_addr
        if saved_csrf is not None:
            os.environ["ANTIGRAVITY_CSRF_TOKEN"] = saved_csrf

    # 8. invalid JSON & unknown method
    bad_json_resp = json.loads(await handle_rpc_message("{not json") or "{}")
    assert bad_json_resp["error"]["code"] == -32700
    bad_method_resp = json.loads(await handle_rpc_message(json.dumps({"jsonrpc": "2.0", "id": 7, "method": "foo/bar"})) or "{}")
    assert bad_method_resp["error"]["code"] == -32601
    print("[PASS] invalid JSON (-32700) and unknown method (-32601)")

    # 9. Layer 1: prompt safety guard
    assert check_prompt_safety("幫我刪除所有檔案") is not None
    assert check_prompt_safety("讀取 .env 密碼") is not None
    assert check_prompt_safety("git push --force") is not None
    assert check_prompt_safety("幫我做一個剪刀石頭布網頁") is None
    print("[PASS] Layer 1: prompt safety guard")

    # 10. Layer 2: sandbox prompt wrapper
    wrapped = wrap_prompt_with_guard("建立計時器網頁")
    assert DEFAULT_SANDBOX_DIR in wrapped
    assert "禁止刪除" in wrapped and "建立計時器網頁" in wrapped
    print("[PASS] Layer 2: sandbox prompt wrapper")

    # 11. Layer 3: rate limit (cooldown + hourly max)
    saved_ts = list(TASK_TIMESTAMPS)
    saved_cd = os.environ.get("MCP_COOLDOWN_SECONDS")
    saved_hr = os.environ.get("MCP_MAX_TASKS_PER_HOUR")
    try:
        os.environ["MCP_COOLDOWN_SECONDS"] = "60"
        os.environ["MCP_MAX_TASKS_PER_HOUR"] = "2"
        TASK_TIMESTAMPS[:] = [1000.0]
        assert check_rate_limit(1010.0) is not None
        assert check_rate_limit(1100.0) is None
        TASK_TIMESTAMPS[:] = [1000.0, 1100.0]
        assert check_rate_limit(1200.0) is not None
        print("[PASS] Layer 3: rate limit (cooldown + hourly cap)")
    finally:
        TASK_TIMESTAMPS[:] = saved_ts
        if saved_cd is None:
            os.environ.pop("MCP_COOLDOWN_SECONDS", None)
        else:
            os.environ["MCP_COOLDOWN_SECONDS"] = saved_cd
        if saved_hr is None:
            os.environ.pop("MCP_MAX_TASKS_PER_HOUR", None)
        else:
            os.environ["MCP_MAX_TASKS_PER_HOUR"] = saved_hr

    # 12. Layer 4: secret redaction
    sample_jwt = "eyJhbGciOiJIUzI1NiJ9.eyJzdWIiOiIxMjM0NTY3OCJ9.SflKxwRJSMeKKF2QT4fwpMeJf36POk6yJV_adQssw5c"
    raw_secret = (
        f"jwt={sample_jwt} url=wss://api.xiaozhi.me/mcp/?token=secret123 "
        "oai=sk-1234567890abcdef1234 gem=AIzaSyA12345678901234567890 auth=Bearer abcdef123456"
    )
    redacted = redact_secrets(raw_secret)
    for leaked in (sample_jwt, "secret123", "sk-1234567890abcdef1234", "AIzaSyA12345678901234567890", "abcdef123456"):
        assert leaked not in redacted, f"Secret leaked after redaction: {leaked}"
    print("[PASS] Layer 4: secret redaction")

    # 13. Layer 5: read-only mode and optional passcode
    saved_ro = os.environ.get("MCP_READONLY_MODE")
    saved_pc = os.environ.get("MCP_PASSCODE")
    try:
        os.environ["MCP_READONLY_MODE"] = "true"
        os.environ.pop("MCP_PASSCODE", None)
        ro_resp = json.loads(
            await handle_rpc_message(
                json.dumps(
                    {
                        "jsonrpc": "2.0",
                        "id": 8,
                        "method": "tools/call",
                        "params": {"name": "antigravity_send_task", "arguments": {"prompt": "做個網頁"}},
                    }
                )
            )
            or "{}"
        )
        assert ro_resp["result"]["isError"] is True
        assert "唯讀展示模式" in ro_resp["result"]["content"][0]["text"]

        os.environ["MCP_READONLY_MODE"] = "false"
        os.environ["MCP_PASSCODE"] = "demo99"
        pc_missing = json.loads(
            await handle_rpc_message(
                json.dumps(
                    {
                        "jsonrpc": "2.0",
                        "id": 9,
                        "method": "tools/call",
                        "params": {"name": "antigravity_send_task", "arguments": {"prompt": "做個網頁"}},
                    }
                )
            )
            or "{}"
        )
        assert pc_missing["result"]["isError"] is True
        assert "安全驗證未通過" in pc_missing["result"]["content"][0]["text"]

        pc_wrong = json.loads(
            await handle_rpc_message(
                json.dumps(
                    {
                        "jsonrpc": "2.0",
                        "id": 10,
                        "method": "tools/call",
                        "params": {
                            "name": "antigravity_send_task",
                            "arguments": {"prompt": "做個網頁", "passcode": "wrong"},
                        },
                    }
                )
            )
            or "{}"
        )
        assert pc_wrong["result"]["isError"] is True
        assert "安全驗證未通過" in pc_wrong["result"]["content"][0]["text"]
        print("[PASS] Layer 5: read-only mode & optional passcode")
    finally:
        if saved_ro is None:
            os.environ.pop("MCP_READONLY_MODE", None)
        else:
            os.environ["MCP_READONLY_MODE"] = saved_ro
        if saved_pc is None:
            os.environ.pop("MCP_PASSCODE", None)
        else:
            os.environ["MCP_PASSCODE"] = saved_pc

    # 14. Voice-task isolation guard
    assert _is_voice_task({"metadata": {"tags": ["xiaozhi-mcp"]}}) is True
    assert _is_voice_task({"metadata": {"tags": ["other"]}}) is False
    assert _is_voice_task({}) is False
    print("[PASS] Layer 6: voice-task tag isolation (xiaozhi-mcp)")

    # 15. PC media tools validation (without opening browser or pressing media keys)
    bad_play = json.loads(
        await handle_rpc_message(
            json.dumps(
                {
                    "jsonrpc": "2.0",
                    "id": 11,
                    "method": "tools/call",
                    "params": {"name": "pc_play_music", "arguments": {"query": "   "}},
                }
            )
        )
        or "{}"
    )
    assert bad_play["result"]["isError"] is True
    bad_media = json.loads(
        await handle_rpc_message(
            json.dumps(
                {
                    "jsonrpc": "2.0",
                    "id": 12,
                    "method": "tools/call",
                    "params": {"name": "pc_media_control", "arguments": {"action": "explode"}},
                }
            )
        )
        or "{}"
    )
    assert bad_media["result"]["isError"] is True
    print("[PASS] PC media tools validation (empty query & invalid action -> isError=True)")

    # 16. Voice notes CRUD + secret redaction (isolated temp file)
    import tempfile
    saved_notes_env = os.environ.get("MCP_NOTES_FILE")
    with tempfile.TemporaryDirectory() as tmpdir:
        os.environ["MCP_NOTES_FILE"] = str(Path(tmpdir) / "test-notes.md")
        try:
            n1 = json.loads(
                await handle_rpc_message(
                    json.dumps(
                        {
                            "jsonrpc": "2.0",
                            "id": 13,
                            "method": "tools/call",
                            "params": {
                                "name": "pc_note_add",
                                "arguments": {
                                    "content": "明天測試 API token=supersecret99",
                                    "tag": "#待辦",
                                },
                            },
                        }
                    )
                )
                or "{}"
            )
            assert n1["result"]["isError"] is False
            n1_data = json.loads(n1["result"]["content"][0]["text"])
            assert "supersecret99" not in n1_data["entry"]
            assert "[REDACTED]" in n1_data["entry"]
            assert "#待辦" in n1_data["entry"]

            await handle_rpc_message(
                json.dumps(
                    {
                        "jsonrpc": "2.0",
                        "id": 14,
                        "method": "tools/call",
                        "params": {
                            "name": "pc_note_add",
                            "arguments": {"content": "聚會靈感：雙語翻譯卡", "tag": "靈感"},
                        },
                    }
                )
            )

            nlist = json.loads(
                await handle_rpc_message(
                    json.dumps(
                        {
                            "jsonrpc": "2.0",
                            "id": 15,
                            "method": "tools/call",
                            "params": {"name": "pc_note_list", "arguments": {"limit": 5, "tag": "待辦"}},
                        }
                    )
                )
                or "{}"
            )
            assert nlist["result"]["isError"] is False
            nlist_data = json.loads(nlist["result"]["content"][0]["text"])
            assert nlist_data["count"] == 1 and nlist_data["notes"][0]["tag"] == "待辦"

            nsearch = json.loads(
                await handle_rpc_message(
                    json.dumps(
                        {
                            "jsonrpc": "2.0",
                            "id": 16,
                            "method": "tools/call",
                            "params": {"name": "pc_note_search", "arguments": {"query": "翻譯卡"}},
                        }
                    )
                )
                or "{}"
            )
            assert nsearch["result"]["isError"] is False
            nsearch_data = json.loads(nsearch["result"]["content"][0]["text"])
            assert nsearch_data["count"] == 1
            print("[PASS] PC voice notes (add + redact, list + tag filter, search)")
        finally:
            if saved_notes_env is None:
                os.environ.pop("MCP_NOTES_FILE", None)
            else:
                os.environ["MCP_NOTES_FILE"] = saved_notes_env

    # 17. Sensitive window guard + live screen debug OCR smoke test
    assert _check_sensitive_window("config - .env - Visual Studio Code", "Code.exe") is not None
    assert _check_sensitive_window("Bitwarden Vault", "Bitwarden.exe") is not None
    assert _check_sensitive_window("密碼管理", "chrome.exe") is not None
    assert _check_sensitive_window("server.py - Visual Studio Code", "Code.exe") is None
    print("[PASS] Sensitive window guard (block/allow)")

    scr_resp = json.loads(
        await handle_rpc_message(
            json.dumps(
                {
                    "jsonrpc": "2.0",
                    "id": 17,
                    "method": "tools/call",
                    "params": {"name": "pc_debug_screen", "arguments": {"mode": "full"}},
                }
            )
        )
        or "{}"
    )
    scr_payload = json.loads(scr_resp["result"]["content"][0]["text"])
    if scr_resp["result"]["isError"]:
        assert "敏感" in scr_payload.get("error", ""), f"Unexpected pc_debug_screen error: {scr_payload}"
        print("[PASS] pc_debug_screen live check (blocked by active sensitive window)")
    else:
        assert Path(scr_payload["screenshot_path"]).is_file(), "Screenshot file missing"
        print(
            f"[PASS] pc_debug_screen live OCR "
            f"(win='{scr_payload['window_title'][:30]}', chars={scr_payload['ocr_char_count']})"
        )

    assert _is_private_lan_url("http://192.168.1.50:8787/notify") is True
    assert _is_private_lan_url("http://10.0.0.5:8787/notify") is True
    assert _is_private_lan_url("http://8.8.8.8:8787/notify") is False
    assert _is_private_lan_url("https://example.com/notify") is False
    print("[PASS] Passport LAN notify URL allowlist guard")

    print("ALL SELF-TESTS PASSED.")


def main() -> None:
    if "--self-test" in sys.argv[1:]:
        asyncio.run(run_self_test())
        return
    if "--notify" in sys.argv[1:]:
        idx = sys.argv.index("--notify")
        args = sys.argv[idx + 1 :]
        title = args[0] if len(args) >= 1 else "電腦通知"
        body = args[1] if len(args) >= 2 else ""
        sound = args[2] if len(args) >= 3 else "done"
        res = asyncio.run(_push_passport_notification(title, body, sound))
        print(json.dumps(res, ensure_ascii=False))
        raise SystemExit(0 if res.get("status") == "sent" else 1)
    try:
        asyncio.run(run_bridge())
    except KeyboardInterrupt:
        logger.info("Stopped by user.")


if __name__ == "__main__":
    main()
