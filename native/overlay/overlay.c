/* overlay.c —— 游戏窗口右上角的测试按钮（见 overlay.h）。
 *
 * 形态：一个 WS_EX_LAYERED 的小 popup，盖在游戏客户区右上角，半透明深色底 +
 * "TEST" 字样。点中 → hook.log 记一行 `overlay` 事件 + 按钮闪一下。
 *
 * 线程模型：compile()（游戏线程）里 `overlay_maybe_start()` 只负责 CreateThread；
 * 窗口与消息循环全在新线程上，游戏线程零打扰。游戏窗口每 250ms 重新定位一次
 * （跟随窗口移动/分辨率变化；游戏重启后 hwnd 失效会重新枚举）。
 */
#include <windows.h>
#include <stdio.h>
#include <ctype.h>

#include "forward.h"
#include "overlay.h"

#define OV_W      140
#define OV_H      40
#define OV_MARGIN 10
#define OV_TIMER  1
#define OV_TRACK  250          /* 毫秒：跟随游戏窗口重定位 */
#define OV_FLASH_MS 600

static HWND g_game = NULL;    /* 游戏主窗口（枚举到的那个） */
static HWND g_ov   = NULL;    /* 覆盖层窗口 */
static DWORD g_flash_until = 0;
static int    g_clicked = 0;
static char   g_title[256];   /* 上次见到的游戏窗口标题（变了才记日志） */
static char   g_title_want[128]; /* opt.ini 的 overlay_title：非空则标题须包含它才显示 */

/* ---- 找游戏主窗口 -------------------------------------------------------
 * 与 libs/winmem.py / simctl 同一条规则：可见 + 有标题 + 非 #32770 对话框 +
 * 无 owner，且属于本进程。 */
struct find_ctx { DWORD pid; HWND hit; };

static BOOL CALLBACK find_game_cb(HWND hwnd, LPARAM lp) {
    struct find_ctx* c = (struct find_ctx*)lp;
    if (hwnd == g_ov) return TRUE;                    /* 绝不能把自己当游戏窗口 */
    if (!IsWindowVisible(hwnd)) return TRUE;
    if (GetWindowTextLengthA(hwnd) == 0) return TRUE;
    if (GetWindow(hwnd, GW_OWNER) != NULL) return TRUE;
    char cls[64];
    GetClassNameA(hwnd, cls, sizeof cls);
    if (lstrcmpA(cls, "#32770") == 0 || lstrcmpA(cls, "TcToolkitOverlay") == 0) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == c->pid) { c->hit = hwnd; return FALSE; }
    return TRUE;
}

static HWND find_game_window(void) {
    struct find_ctx c;
    c.pid = GetCurrentProcessId();
    c.hit = NULL;
    EnumWindows(find_game_cb, (LPARAM)&c);
    return c.hit;
}

/* 大小写不敏感的子串匹配（标题匹配用；ASCII 够了，标题里不会有只有大小写之分的模式名）。 */
static int contains_ci(const char* hay, const char* needle) {
    if (!needle[0]) return 1;
    for (; *hay; hay++) {
        const char* a = hay;
        const char* b = needle;
        while (*a && *b && (char)tolower((unsigned char)*a) == (char)tolower((unsigned char)*b)) {
            a++; b++;
        }
        if (!*b) return 1;
    }
    return 0;
}

/* 读游戏窗口标题：变了就记一行 hook.log（`overlay` 事件，seq=000），
 * 并把「该不该显示」的判定收进 track_game。 */
static void sync_title(void) {
    char t[256];
    t[0] = 0;
    if (g_game && IsWindow(g_game)) GetWindowTextA(g_game, t, sizeof t);
    if (lstrcmpA(t, g_title) != 0) {
        lstrcpynA(g_title, t, (int)sizeof g_title);
        char kv[300];
        snprintf(kv, sizeof kv, "event=title\ttitle=%s", t[0] ? t : "(无标题)");
        forward_log(0, "overlay", kv);
    }
}

/* 把覆盖层贴到游戏客户区左下角（边距 OV_MARGIN）。客户区原点要
 * ClientToScreen 换算 —— GetWindowRect 含标题栏/边框，直接贴会偏。 */
static void track_game(void) {
    if (!g_game || !IsWindow(g_game)) {
        g_game = find_game_window();
        if (!g_game) { ShowWindow(g_ov, SW_HIDE); return; }
    }
    sync_title();
    /* overlay_title 非空 = 只在标题含该子串时显示（沙盒模式限定用）。 */
    if (g_title_want[0] && !contains_ci(g_title, g_title_want)) {
        ShowWindow(g_ov, SW_HIDE);
        return;
    }
    RECT rc;
    if (!GetClientRect(g_game, &rc)) { ShowWindow(g_ov, SW_HIDE); return; }
    POINT pt = { rc.left, rc.bottom };
    ClientToScreen(g_game, &pt);
    SetWindowPos(g_ov, HWND_TOPMOST,
                 pt.x + OV_MARGIN, pt.y - OV_H - OV_MARGIN,
                 OV_W, OV_H, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

/* ---- 窗口过程 ----------------------------------------------------------- */
static LRESULT CALLBACK ov_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        /* 半透明靠窗口级 alpha；这里只管配色。闪一下用亮色。 */
        int flash = (int)(GetTickCount() < g_flash_until);
        HBRUSH bg = CreateSolidBrush(flash ? RGB(70, 130, 200) : RGB(40, 40, 48));
        FillRect(dc, &rc, bg);
        DeleteObject(bg);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(235, 235, 235));
        HFONT f = CreateFontA(16, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              DEFAULT_QUALITY, DEFAULT_PITCH, "Segoe UI");
        HFONT old = (HFONT)SelectObject(dc, f);
        char text[64];
        lstrcpynA(text, g_clicked ? "CLICKED!" : "TEST", (int)sizeof text);
        DrawTextA(dc, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, old);
        DeleteObject(f);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_LBUTTONDOWN:
        g_clicked = 1;
        g_flash_until = GetTickCount() + OV_FLASH_MS;
        InvalidateRect(hwnd, NULL, FALSE);
        /* seq=0：不占用编译调用编号（那是 src/out 配对用的）；事件名 overlay，
           消费者忽略不认识的事件。 */
        forward_log(0, "overlay", "event=click");
        return 0;

    case WM_TIMER:
        if (wp == OV_TRACK) {
            track_game();
            /* 闪完恢复字样 */
            if (g_clicked && GetTickCount() >= g_flash_until) {
                g_clicked = 0;
                InvalidateRect(hwnd, NULL, FALSE);
            }
        }
        return 0;

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static DWORD WINAPI overlay_thread(LPVOID unused) {
    (void)unused;

    /* 本线程的 DPI 感知：不设的话窗口按 DPI-unaware 虚拟化坐标建，
       游戏若是 DPI-aware，缩放 ≠100% 时位置会偏。只影响本线程建的窗口。 */
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    WNDCLASSA wc;
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = ov_wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "TcToolkitOverlay";
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    if (!RegisterClassA(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return 0;

    /* NOACTIVATE：点它不抢游戏焦点；TOPMOST：盖在游戏之上；TOOLWINDOW：不进任务栏。 */
    /* 标题必须为空：非空标题 + 可见 + 无 owner 会让 find_game_window 把自己选中
       （坐标变成相对自己的，位置就"跑"了）。 */
    g_ov = CreateWindowExA(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
                           "TcToolkitOverlay", NULL,
                           WS_POPUP, 0, 0, OV_W, OV_H,
                           NULL, NULL, wc.hInstance, NULL);
    if (!g_ov) return 0;
    SetLayeredWindowAttributes(g_ov, 0, 215, LWA_ALPHA);
    ShowWindow(g_ov, SW_SHOW);
    SetTimer(g_ov, OV_TRACK, OV_TRACK, NULL);

    track_game();

    MSG m;
    while (GetMessageA(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    return 0;
}

void overlay_maybe_start(void) {
    static LONG started = 0;
    if (InterlockedCompareExchange(&started, 1, 0) != 0) return;

    char cfg[16];
    if (!forward_config_get("overlay", cfg, sizeof cfg) ||
        lstrcmpA(cfg, "on") != 0) {
        started = 0;               /* 没开就复位，下次还能再试（配置热改） */
        return;
    }
    /* overlay_title：可选。非空 = 只在游戏窗口标题含该子串（不分大小写）时显示。 */
    forward_config_get("overlay_title", g_title_want, sizeof g_title_want);
    HANDLE t = CreateThread(NULL, 0, overlay_thread, NULL, 0, NULL);
    if (t) CloseHandle(t);
    else started = 0;
}
