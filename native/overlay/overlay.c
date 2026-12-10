/* overlay.c —— 游戏窗口上的按钮测试 v2（见 overlay.h，覆盖原 TEST 按钮）。
 *
 * 形态：一个 WS_EX_LAYERED 的小 popup，盖在游戏客户区右下角（边距 OV_MARGIN），
 * 内含若干自绘按钮，布局随状态伸缩：
 *   默认    [切换按钮] [点击按钮]
 *   展开后  [切换按钮] [子菜单按钮] [点击按钮]
 * - 点击按钮 / 子菜单按钮：点中 → 该格文字闪 "点击!" 约 OV_FLASH_MS 毫秒后复原，
 *   并向 hook.log 记一行 `overlay` 事件。
 * - 切换按钮：点中即翻转 g_submenu；亮绿 = 子菜单展开，暗 = 收起。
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

#define OV_MARGIN   10
#define OV_BTN_H    60
#define OV_GAP      8
#define OV_PAD_X    10
#define OV_PAD_Y    6
#define OV_TIMER    1
#define OV_TRACK    250          /* 毫秒：跟随游戏窗口重定位 */
#define OV_FLASH_MS 600
#define OV_MAX_BTNS 3

/* 按钮 id：显示序不是固定的（子菜单可隐藏），用 id 做状态键。 */
enum { BTN_TOGGLE = 0, BTN_SUB = 1, BTN_MAIN = 2 };

static HWND g_game = NULL;    /* 游戏主窗口（枚举到的那个） */
static HWND g_ov   = NULL;    /* 覆盖层窗口 */
static HFONT g_font = NULL;   /* 中文标签用宽字符 API，字体也用 W 版 */
static int   g_submenu = 0;   /* 切换按钮状态：子菜单展开中 */
static int   g_flash_btn = -1;/* 正在闪 "点击!" 的按钮 id，-1 = 无 */
static DWORD g_flash_until = 0;
static int   g_bw[OV_MAX_BTNS]; /* 各按钮实测宽度（像素） */
static char  g_title[256];      /* 上次见到的游戏窗口标题（变了才记日志） */
static char  g_title_want[128]; /* opt.ini 的 overlay_title：非空则标题须包含它才显示 */

static const wchar_t* BTN_LABEL[OV_MAX_BTNS] = { L"切换按钮", L"子菜单按钮", L"点击按钮" };
static const char*    BTN_LOG[OV_MAX_BTNS]   = { "toggle", "sub", "main" };
static const wchar_t* FLASH_TEXT = L"点击!";

/* ---- 按钮几何 ------------------------------------------------------------
 * 显示序：0 = 切换按钮；g_submenu 时 1 = 子菜单按钮、末位 = 点击按钮；
 * 否则末位（下标 1）= 点击按钮。窗口宽度随 disp_count 伸缩。 */
static int disp_count(void) { return g_submenu ? 3 : 2; }

static int disp_btn(int d) {
    if (d == 0) return BTN_TOGGLE;
    if (g_submenu) return d == 1 ? BTN_SUB : BTN_MAIN;
    return BTN_MAIN;
}

static int overlay_width(void) {
    int w = OV_PAD_X * 2 + OV_GAP * (disp_count() - 1);
    for (int d = 0; d < disp_count(); d++) w += g_bw[disp_btn(d)];
    return w;
}

static int ov_height(void) { return OV_BTN_H + OV_PAD_Y * 2; }

static RECT btn_rect(int d) {
    RECT rc;
    int x = OV_PAD_X;
    for (int i = 0; i < d; i++) x += g_bw[disp_btn(i)] + OV_GAP;
    int id = disp_btn(d);
    rc.left = x;  rc.top = OV_PAD_Y;
    rc.right = x + g_bw[id];  rc.bottom = OV_PAD_Y + OV_BTN_H;
    return rc;
}

/* 用当前字体实测各按钮文字宽度（+24 留边距）。只需在字体建好后调一次。 */
static void measure_buttons(void) {
    if (!g_ov || !g_font) return;
    HDC dc = GetDC(g_ov);
    HFONT old = (HFONT)SelectObject(dc, g_font);
    for (int i = 0; i < OV_MAX_BTNS; i++) {
        SIZE sz;
        GetTextExtentPoint32W(dc, BTN_LABEL[i], -1, &sz);
        g_bw[i] = sz.cx + 108;
    }
    SelectObject(dc, old);
    ReleaseDC(g_ov, dc);
}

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

/* 把覆盖层贴到游戏客户区右下角（边距 OV_MARGIN）。客户区原点要
 * ClientToScreen 换算 —— GetWindowRect 含标题栏/边框，直接贴会偏。
 * 宽度随按钮数伸缩，右边锚定不动。 */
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
    int w = overlay_width();
    int client_w = rc.right - rc.left;
    SetWindowPos(g_ov, HWND_TOPMOST,
                 pt.x + client_w - w - OV_MARGIN, pt.y - ov_height() - OV_MARGIN,
                 w, ov_height(), SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

/* ---- 按钮行为 ------------------------------------------------------------ */
static void activate_button(int id) {
    char kv[96];
    if (id == BTN_TOGGLE) {
        g_submenu = !g_submenu;
        snprintf(kv, sizeof kv, "event=toggle\tstate=%s", g_submenu ? "on" : "off");
        forward_log(0, "overlay", kv);
        InvalidateRect(g_ov, NULL, FALSE);
        track_game();              /* 宽度变了，立刻重定位，不等下一个 tick */
        return;
    }
    /* 点击类按钮：闪 "点击!" */
    g_flash_btn = id;
    g_flash_until = GetTickCount() + OV_FLASH_MS;
    snprintf(kv, sizeof kv, "event=click\twhich=%s", BTN_LOG[id]);
    forward_log(0, "overlay", kv);
    InvalidateRect(g_ov, NULL, FALSE);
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
        /* 半透明靠窗口级 alpha；这里只管配色。 */
        HBRUSH bg = CreateSolidBrush(RGB(30, 30, 36));
        FillRect(dc, &rc, bg);
        DeleteObject(bg);

        SetBkMode(dc, TRANSPARENT);
        HFONT old = g_font ? (HFONT)SelectObject(dc, g_font) : NULL;
        for (int d = 0; d < disp_count(); d++) {
            int id = disp_btn(d);
            RECT br = btn_rect(d);
            int on = (id == BTN_TOGGLE && g_submenu);
            int flash = (id == g_flash_btn);
            COLORREF fill = on ? RGB(38, 110, 64)              /* 展开态：绿 */
                         : flash ? RGB(38, 110, 64)          /* 点击反馈：同绿 */
                         : RGB(52, 54, 64);                   /* 常态：深灰 */
            HBRUSH bb = CreateSolidBrush(fill);
            FillRect(dc, &br, bb);
            DeleteObject(bb);
            SetTextColor(dc, RGB(235, 235, 235));
            DrawTextW(dc, flash ? FLASH_TEXT : BTN_LABEL[id], -1, &br,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        if (old) SelectObject(dc, old);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_LBUTTONDOWN: {
        int x = (int)(short)LOWORD(lp);
        int y = (int)(short)HIWORD(lp);
        for (int d = 0; d < disp_count(); d++) {
            RECT br = btn_rect(d);
            if (x >= br.left && x < br.right && y >= br.top && y < br.bottom) {
                activate_button(disp_btn(d));
                break;
            }
        }
        return 0;
    }

    case WM_TIMER:
        if (wp == OV_TRACK) {
            track_game();
            /* 闪完恢复字样 */
            if (g_flash_btn >= 0 && GetTickCount() >= g_flash_until) {
                g_flash_btn = -1;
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
    /* 初始尺寸给个够大的上限，measure_buttons 后 track_game 会按实际宽度重设。 */
    g_ov = CreateWindowExA(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
                           "TcToolkitOverlay", NULL,
                           WS_POPUP, 0, 0, 400, ov_height(),
                           NULL, NULL, wc.hInstance, NULL);
    if (!g_ov) return 0;
    SetLayeredWindowAttributes(g_ov, 0, 215, LWA_ALPHA);

    /* 中文标签：微软雅黑优先，缺了退回 Segoe UI（至少英文/ASCII 不炸）。 */
    g_font = CreateFontW(24, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                         DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                         CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei");
    if (!g_font)
        g_font = CreateFontW(24, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    measure_buttons();

    ShowWindow(g_ov, SW_SHOW);
    SetTimer(g_ov, OV_TRACK, OV_TRACK, NULL);

    track_game();

    MSG m;
    while (GetMessageA(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    if (g_font) DeleteObject(g_font);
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
