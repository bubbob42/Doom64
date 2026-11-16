/*
 * gx_gui.h -- GOGExtract's window (ReAction): the installer and the drawer,
 * Extract, a fuel gauge with the progress in words, Cancel/Stop.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */
#ifndef GX_GUI_H
#define GX_GUI_H

#include <exec/types.h>

/* intuition and the ReAction classes; FALSE (all closed again) when one
 * is missing -- AmigaOS 3.1 has none */
BOOL gx_gui_open(void);
void gx_gui_close(void);

/* the window, until the user leaves it; go: unpack at once and close the
 * window after a success. The Shell's return code (gx_rc) of the last
 * attempt: 5 when there was none, 20 when the window did not open. */
/* sf2: Make zz_DOOMSND.SF2 checked; mt32pi: Upload checked, its address
 * (or AUTO: the field empty) -- NULL for unchecked */
LONG gx_gui_run(CONST_STRPTR setup, CONST_STRPTR dest, BOOL go, BOOL sf2, CONST_STRPTR mt32pi);

#endif
