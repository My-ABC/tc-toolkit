/* 游戏窗口上的按钮测试覆盖层：切换/点击/子菜单三个自绘按钮（overlay.c v2）。
 *
 * 为什么在 DLL 里做：compile_hook.dll 本来就注入在游戏进程内，窗口/输入天然可用，
 * 不需要外部进程或注入。线程独立跑自己的消息循环，不碰游戏线程。
 *
 * 配置：`opt.ini` 的 `[opt] overlay = on`（默认关 —— 判据环境没有游戏窗口，
 * 开了也只会空等然后退出，关掉则一个字节都不产）。
 */
#ifndef OVERLAY_H
#define OVERLAY_H

/* 幂等：第一次调用起线程，之后再调直接返回。 */
void overlay_maybe_start(void);

#endif
