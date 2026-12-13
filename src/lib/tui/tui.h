/**
 * @file tui.h
 * @brief Unified include header for the protoduino TUI subsystem.
 *
 * Include <lib/tui/tui.h> for layout, scroll buffers and the damage
 * renderer. Build with -DTUI_RENDER_MODE=TUI_RENDER_BUFFERED to use
 * the optional row compositor and its UTF-8 width rules.
 *
 * Copyright (c) 2026 protoduino contributors.
 */

#ifndef __TUI_H__
#define __TUI_H__

#include "tui_layout.h"
#include "tui_render.h"
#ifndef TUI_CONF_MOUSE
#define TUI_CONF_MOUSE 0
#endif
#if TUI_CONF_MOUSE
#  include "tui_mouse.h"
#endif
#include "tui_scroll.h"
#if TUI_RENDER_MODE == TUI_RENDER_BUFFERED
#  include "tui_screen.h"
#endif

/* =========================================================================
 * Declarative layout API
 * =========================================================================
 *
 * There is a single, canonical way to declare a frame (defined in
 * tui_layout.h):
 *
 *     tui_begin_layout(&ctx);
 *     TUI_CTX(&ctx) {
 *         TUI(TUI_ID("root"), &(tui_layout_config_t){ ... },
 *                             &(tui_style_config_t){ ... }) {
 *             TUI_TEXT("hello", MCURSES_ATTR_NORMAL);
 *             TUI_SCROLL(&sb, MCURSES_ATTR_NORMAL);
 *         }
 *     }
 *     tui_end_layout(&ctx);
 *     tui_compute_layout(&ctx);
 *     tui_render_frame(&ctx, &rq, &scr);
 *
 * For buffered output, replace the last call with one
 * tui_screen_step(&screen, &ctx, &scr) per turn until TUI_SCREEN_DONE.
 * See docs/tui.md for handling TX pressure and errors.
 */

#endif /* __TUI_H__ */
