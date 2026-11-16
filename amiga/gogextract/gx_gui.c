/*
 * gx_gui.c -- GOGExtract's window (see gx_gui.h).
 *
 *   ,- DOOM 64's files from GOG's installer ----------------------.
 *   |  GOG installer [setup_doom_64_20220523_(56385).exe   ] [f]  |
 *   |  Into drawer   [Work:Doom64                          ] [d]  |
 *   `-------------------------------------------------------------'
 *   ,- The music on an mt32-pi -----------------------------------.
 *   |  [x] Make zz_DOOMSND.SF2 (its SoundFont)                     |
 *   |  [x] Upload it to the mt32-pi at [192.168.2.43     ] [Find]  |
 *   `-------------------------------------------------------------'
 *   [==================== 42% =====================]
 *   Unpacking DOOM64.WAD: 6.2 of 14.4 MB, about 1 min left
 *   [Extract]                                        [Cancel]
 *
 * The fields are string gadgets with the system's file and drawer glyphs
 * beside them for ASL requesters (the way HeraldPrefs and PDFPrinter's
 * editor do it); without asl.library the glyph buttons are ghosted, without
 * glyph.image they read "...". The work runs in this task: the progress
 * hook redraws the gauge and the line under it at most five times a second
 * and reads the window's messages, so Stop, the close gadget and Esc answer
 * while it unpacks. Everything but Stop is ghosted meanwhile.
 *
 * The mt32-pi group (checkbox.gadget; without it the group is left out):
 * zz_DOOMSND.SF2 after the files (gx_dls2sf2.c), its upload over the
 * mt32-pi's FTP server (gx_ftp.c, docs/concept-mt32pi-upload.md) -- Upload
 * checks Make, unchecking Make clears Upload; Find looks for the mt32-pi
 * through the gauge and fills the field; an empty field means "look for it"
 * at the upload. Without bsdsocket.library the upload line is ghosted.
 *
 * Copyright (C) 2026 Marcus Gerards. Part of Doom 64 for AmigaOS; licensed
 * like Doom 64 EX+ itself: GNU GPL version 2 or later (see COPYING).
 */

#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <intuition/intuition.h>
#include <intuition/gadgetclass.h>
#include <intuition/icclass.h>
#include <libraries/asl.h>
#include <classes/window.h>
#include <gadgets/layout.h>
#include <gadgets/button.h>
#include <gadgets/string.h>
#include <gadgets/fuelgauge.h>
#include <gadgets/checkbox.h>
#include <images/label.h>
#include <images/glyph.h>
#include <images/bevel.h>

#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/asl.h>
#include <proto/window.h>
#include <proto/layout.h>
#include <proto/button.h>
#include <proto/string.h>
#include <proto/fuelgauge.h>
#include <proto/checkbox.h>
#include <proto/label.h>
#include <proto/glyph.h>
#include <clib/alib_protos.h>

#include <string.h>

#include "gx_gui.h"
#include "gx_dos.h"
#include "gx_ftp.h"

/* every base defined (= NULL): an undefined one would link libnix's
 * auto-opening stub, which guesses the wrong names for ReAction's classes */
struct IntuitionBase *IntuitionBase = NULL;
struct Library *WindowBase = NULL;
struct Library *LayoutBase = NULL;
struct Library *ButtonBase = NULL;
struct Library *StringBase = NULL;
struct Library *FuelGaugeBase = NULL;
struct Library *CheckBoxBase = NULL;	/* optional: the mt32-pi group */
struct Library *LabelBase = NULL;
/* optional: the requesters behind the glyph buttons, and the glyphs */
struct Library *AslBase = NULL;
struct Library *GlyphBase = NULL;

#define CLASS_VERSION 44	/* ReAction as in AmigaOS 3.5 and later */

enum {
	GID_SETUP = 1,
	GID_SETUPPICK,
	GID_DEST,
	GID_DESTPICK,
	GID_GAUGE,
	GID_STATUS,
	GID_EXTRACT,
	GID_CANCEL,
	GID_SF2,
	GID_UPLOAD,
	GID_PIADDR,
	GID_FIND,
	GID_COUNT
};

#define GAUGE_MAX 1000
#define KEY_ESC   0x45

static Object *win_obj;
static struct Window *win;
static Object *gad[GID_COUNT];
static Object *glyphs[2];		/* ours: a button never disposes its GA_Image */
static char status[2][300];		/* GA_Text keeps the pointer: two to alternate */
static int status_cur;
static char setup_path[512], dest_path[512];
static char result_msg[600];
static int running, stop_req, quit_req, extract_req, done_ok, go_mode;
static char pi_addr[96];
static int sf2_on, upload_on, net_ok, find_req, last_phase;
static LONG gui_rc;
static struct DateStamp t0;
static LONG last_ticks;
static LONG last_level;

BOOL gx_gui_open(void)
{
	IntuitionBase = (struct IntuitionBase *) OpenLibrary("intuition.library", 39);
	WindowBase = OpenLibrary("window.class", CLASS_VERSION);
	LayoutBase = OpenLibrary("gadgets/layout.gadget", CLASS_VERSION);
	ButtonBase = OpenLibrary("gadgets/button.gadget", CLASS_VERSION);
	StringBase = OpenLibrary("gadgets/string.gadget", CLASS_VERSION);
	FuelGaugeBase = OpenLibrary("gadgets/fuelgauge.gadget", CLASS_VERSION);
	LabelBase = OpenLibrary("images/label.image", CLASS_VERSION);
	AslBase = OpenLibrary("asl.library", 37);
	GlyphBase = OpenLibrary("images/glyph.image", CLASS_VERSION);
	CheckBoxBase = OpenLibrary("gadgets/checkbox.gadget", CLASS_VERSION);
	if (IntuitionBase == NULL || WindowBase == NULL || LayoutBase == NULL || ButtonBase == NULL ||
	    StringBase == NULL || FuelGaugeBase == NULL || LabelBase == NULL) {
		gx_gui_close();
		return FALSE;
	}
	return TRUE;
}

void gx_gui_close(void)
{
	if (CheckBoxBase != NULL)
		CloseLibrary(CheckBoxBase);
	CheckBoxBase = NULL;
	if (GlyphBase != NULL)
		CloseLibrary(GlyphBase);
	if (AslBase != NULL)
		CloseLibrary(AslBase);
	if (LabelBase != NULL)
		CloseLibrary(LabelBase);
	if (FuelGaugeBase != NULL)
		CloseLibrary(FuelGaugeBase);
	if (StringBase != NULL)
		CloseLibrary(StringBase);
	if (ButtonBase != NULL)
		CloseLibrary(ButtonBase);
	if (LayoutBase != NULL)
		CloseLibrary(LayoutBase);
	if (WindowBase != NULL)
		CloseLibrary(WindowBase);
	if (IntuitionBase != NULL)
		CloseLibrary((struct Library *) IntuitionBase);
	GlyphBase = AslBase = LabelBase = FuelGaugeBase = StringBase = ButtonBase = LayoutBase = WindowBase = NULL;
	IntuitionBase = NULL;
}

/* ---- building the window ---------------------------------------------------------- */

static Object *Label(CONST_STRPTR text)
{
	return NewObject(LABEL_GetClass(), NULL, LABEL_Text, (ULONG) text, TAG_END);
}

static Object *Button(ULONG id, CONST_STRPTR text)
{
	return gad[id] = NewObject(BUTTON_GetClass(), NULL,
		GA_ID, id,
		GA_RelVerify, TRUE,
		GA_Text, (ULONG) text,
		BUTTON_TextPadding, TRUE,
		TAG_END);
}

static Object *Field(ULONG id, CONST_STRPTR text)
{
	return gad[id] = NewObject(STRING_GetClass(), NULL,
		GA_ID, id,
		GA_RelVerify, TRUE,
		GA_TabCycle, TRUE,
		STRINGA_MaxChars, sizeof(setup_path) - 1,
		STRINGA_MinVisible, 30,
		STRINGA_TextVal, (ULONG) text,
		TAG_END);
}

/* the button beside a field: the system's glyph, or "..." without it */
static Object *Picker(ULONG id, ULONG glyph, int slot)
{
	Object *img = NULL;

	if (GlyphBase != NULL)
		img = glyphs[slot] = NewObject(GLYPH_GetClass(), NULL, GLYPH_Glyph, glyph, TAG_END);
	return gad[id] = NewObject(BUTTON_GetClass(), NULL,
		GA_ID, id,
		GA_RelVerify, TRUE,
		GA_Disabled, (ULONG) (AslBase == NULL),
		img != NULL ? GA_Image : GA_Text, img != NULL ? (ULONG) img : (ULONG) "...",
		TAG_END);
}

/* a field and its button in one row */
static Object *Row(Object *field, Object *picker)
{
	return NewObject(LAYOUT_GetClass(), NULL,
		LAYOUT_Orientation, LAYOUT_ORIENT_HORIZ,
		LAYOUT_InnerSpacing, 2,
		LAYOUT_AddChild, (ULONG) field,
		CHILD_WeightedWidth, 100,
		LAYOUT_AddChild, (ULONG) picker,
		CHILD_WeightedWidth, 0,
		TAG_END);
}

static Object *Spacer(void)
{
	return NewObject(LAYOUT_GetClass(), NULL, TAG_END);
}

/* '^' marks the key: "zz_DOOMSND" has an underscore of its own (MEASURED
 * 2026-11-16: with '_' it read "zzDOOMSND", the D underlined) */
static Object *Check(ULONG id, CONST_STRPTR text, int on, BOOL off)
{
	return gad[id] = NewObject(CHECKBOX_GetClass(), NULL,
		GA_ID, id,
		GA_RelVerify, TRUE,
		GA_Underscore, '^',
		GA_Text, (ULONG) text,
		GA_Disabled, (ULONG) off,
		CHECKBOX_Checked, (ULONG) on,
		TAG_END);
}

/* the mt32-pi's address: a name or an IP, ":port" allowed */
static Object *Address(void)
{
	return gad[GID_PIADDR] = NewObject(STRING_GetClass(), NULL,
		GA_ID, GID_PIADDR,
		GA_RelVerify, TRUE,
		GA_TabCycle, TRUE,
		GA_Disabled, (ULONG) !net_ok,
		STRINGA_MaxChars, sizeof(pi_addr) - 1,
		STRINGA_MinVisible, 16,
		STRINGA_TextVal, (ULONG) pi_addr,
		TAG_END);
}

/* the mt32-pi group, or NULL without checkbox.gadget */
static Object *PiGroup(void)
{
	Object *row, *find;

	if (CheckBoxBase == NULL)
		return NULL;
	find = Button(GID_FIND, "_Find");
	if (find != NULL)
		SetAttrs(find, GA_Disabled, (ULONG) !net_ok, TAG_END);
	row = NewObject(LAYOUT_GetClass(), NULL,
		LAYOUT_Orientation, LAYOUT_ORIENT_HORIZ,
		LAYOUT_InnerSpacing, 4,
		LAYOUT_AddChild, (ULONG) Check(GID_UPLOAD, "^Upload it to the mt32-pi at", upload_on, !net_ok),
		CHILD_WeightedWidth, 0,
		LAYOUT_AddChild, (ULONG) Address(),
		CHILD_WeightedWidth, 100,
		LAYOUT_AddChild, (ULONG) find,
		CHILD_WeightedWidth, 0,
		TAG_END);
	return NewObject(LAYOUT_GetClass(), NULL,
		LAYOUT_Orientation, LAYOUT_ORIENT_VERT,
		LAYOUT_BevelStyle, BVS_GROUP,
		LAYOUT_Label, (ULONG) "The music on an mt32-pi",
		LAYOUT_SpaceOuter, TRUE,
		LAYOUT_SpaceInner, TRUE,
		LAYOUT_AddChild, (ULONG) Check(GID_SF2, "^Make zz_DOOMSND.SF2 (its SoundFont)", sf2_on, FALSE),
		LAYOUT_AddChild, (ULONG) row,
		TAG_END);
}

static Object *BuildWindow(void)
{
	Object *section, *buttons, *root, *pigroup;

	section = NewObject(LAYOUT_GetClass(), NULL,
		LAYOUT_Orientation, LAYOUT_ORIENT_VERT,
		LAYOUT_BevelStyle, BVS_GROUP,
		LAYOUT_Label, (ULONG) "DOOM 64's files from GOG's installer",
		LAYOUT_SpaceOuter, TRUE,
		LAYOUT_SpaceInner, TRUE,
		LAYOUT_AddChild, (ULONG) Row(Field(GID_SETUP, setup_path), Picker(GID_SETUPPICK, GLYPH_POPFILE, 0)),
		CHILD_Label, (ULONG) Label("GOG installer"),
		LAYOUT_AddChild, (ULONG) Row(Field(GID_DEST, dest_path), Picker(GID_DESTPICK, GLYPH_POPDRAWER, 1)),
		CHILD_Label, (ULONG) Label("Into drawer"),
		TAG_END);
	pigroup = PiGroup();
	gad[GID_GAUGE] = NewObject(FUELGAUGE_GetClass(), NULL,
		GA_ID, GID_GAUGE,
		FUELGAUGE_Orientation, FGORIENT_HORIZ,
		FUELGAUGE_Min, 0,
		FUELGAUGE_Max, GAUGE_MAX,
		FUELGAUGE_Level, 0,
		FUELGAUGE_Percent, TRUE,
		FUELGAUGE_Justification, FGJ_CENTER,
		TAG_END);
	/* a line of text: a read-only button without a frame. Its first text
	 * sets its width, and every later one is no longer (paths and DOS
	 * errors go to ErrorRequester); no underscore is a key here (file
	 * names have them) */
	gad[GID_STATUS] = NewObject(BUTTON_GetClass(), NULL,
		GA_ID, GID_STATUS,
		GA_ReadOnly, TRUE,
		GA_Text, (ULONG) status[0],
		GA_Underscore, 0,
		BUTTON_BevelStyle, BVS_NONE,
		BUTTON_Transparent, TRUE,
		BUTTON_Justification, BCJ_LEFT,
		TAG_END);
	/* Extract lower left, Cancel lower right */
	buttons = NewObject(LAYOUT_GetClass(), NULL,
		LAYOUT_Orientation, LAYOUT_ORIENT_HORIZ,
		LAYOUT_AddChild, (ULONG) Button(GID_EXTRACT, "_Extract"),
		CHILD_WeightedWidth, 0,
		LAYOUT_AddChild, (ULONG) Spacer(),
		CHILD_WeightedWidth, 100,
		LAYOUT_AddChild, (ULONG) Button(GID_CANCEL, "_Cancel"),
		CHILD_WeightedWidth, 0,
		TAG_END);
	root = NewObject(LAYOUT_GetClass(), NULL,
		LAYOUT_Orientation, LAYOUT_ORIENT_VERT,
		LAYOUT_SpaceOuter, TRUE,
		LAYOUT_SpaceInner, TRUE,
		LAYOUT_AddChild, (ULONG) section,
		CHILD_WeightedHeight, 0,
		pigroup != NULL ? LAYOUT_AddChild : TAG_IGNORE, (ULONG) pigroup,
		pigroup != NULL ? CHILD_WeightedHeight : TAG_IGNORE, 0,
		LAYOUT_AddChild, (ULONG) gad[GID_GAUGE],
		CHILD_WeightedHeight, 0,
		LAYOUT_AddChild, (ULONG) gad[GID_STATUS],
		CHILD_WeightedHeight, 0,
		LAYOUT_AddChild, (ULONG) buttons,
		CHILD_WeightedHeight, 0,
		TAG_END);
	/* a layout that fails disposes of every child offered to it (a NULL
	 * child makes it fail): nothing made above is left to free here */
	if (root == NULL)
		return NULL;
	/* (should the window object fail, the tree is left alone: a leak in a
	 * machine out of memory, where a double dispose would crash it) */
	return NewObject(WINDOW_GetClass(), NULL,
		WA_Title, (ULONG) "GOGExtract",
		WA_Activate, TRUE,
		WA_DragBar, TRUE,
		WA_DepthGadget, TRUE,
		WA_CloseGadget, TRUE,
		WA_SizeGadget, TRUE,
		/* the underlined keys and Esc: window.class hears no key
		 * without it */
		WA_IDCMP, IDCMP_RAWKEY,
		WINDOW_Position, WPOS_CENTERSCREEN,
		WINDOW_Layout, (ULONG) root,
		TAG_END);
}

/* ---- updating it ---------------------------------------------------------------- */

static void SetStatus(const char *text)
{
	status_cur ^= 1;
	strncpy(status[status_cur], text, sizeof(status[0]) - 1);
	status[status_cur][sizeof(status[0]) - 1] = '\0';
	SetGadgetAttrs((struct Gadget *) gad[GID_STATUS], win, NULL, GA_Text, (ULONG) status[status_cur], TAG_END);
}

static void SetLevel(LONG level)
{
	if (level == last_level)
		return;
	last_level = level;
	SetGadgetAttrs((struct Gadget *) gad[GID_GAUGE], win, NULL, FUELGAUGE_Level, level, TAG_END);
}

static void Ghost(int id, BOOL off)
{
	if (gad[id] != NULL)
		SetGadgetAttrs((struct Gadget *) gad[id], win, NULL, GA_Disabled, (ULONG) off, TAG_END);
}

/* a checkbox set from the program: SetGadgetAttrs asks for the redraw by
 * its result (MEASURED 2026-11-16: Find's tick did not show without) */
static void SetCheck(int id, int on)
{
	if (gad[id] != NULL &&
	    SetGadgetAttrs((struct Gadget *) gad[id], win, NULL, CHECKBOX_Checked, (ULONG) on, TAG_END))
		RefreshGList((struct Gadget *) gad[id], win, NULL, 1);
}

/* everything but Cancel/Stop ghosted while it works */
static void Working(BOOL on)
{
	Ghost(GID_SETUP, on);
	Ghost(GID_DEST, on);
	Ghost(GID_SETUPPICK, on || AslBase == NULL);
	Ghost(GID_DESTPICK, on || AslBase == NULL);
	Ghost(GID_EXTRACT, on || done_ok);
	Ghost(GID_SF2, on);
	Ghost(GID_UPLOAD, on || !net_ok);
	Ghost(GID_PIADDR, on || !net_ok);
	Ghost(GID_FIND, on || !net_ok);
	SetGadgetAttrs((struct Gadget *) gad[GID_CANCEL], win, NULL, GA_Text,
		       (ULONG) (on ? "_Stop" : done_ok ? "_Quit" : "_Cancel"), TAG_END);
}

static void FieldText(int id, char *buf, ULONG size)
{
	ULONG val = 0;

	GetAttr(STRINGA_TextVal, gad[id], &val);
	strncpy(buf, val != 0 ? (const char *) val : "", size - 1);
	buf[size - 1] = '\0';
}

/* an ASL requester for the installer (a file) or the drawer */
static void Pick(int field, BOOL drawer)
{
	struct FileRequester *fr;
	char path[512], leaf[108];

	if (AslBase == NULL)
		return;
	FieldText(field, path, sizeof(path));
	leaf[0] = '\0';
	if (!drawer) {
		strncpy(leaf, FilePart(path), sizeof(leaf) - 1);
		leaf[sizeof(leaf) - 1] = '\0';
		*PathPart(path) = '\0';
	}
	fr = AllocAslRequestTags(ASL_FileRequest,
		ASLFR_Window, (ULONG) win,
		ASLFR_SleepWindow, TRUE,
		ASLFR_TitleText, (ULONG) (drawer ? "The drawer for DOOM 64's files" : "GOG's installer of DOOM 64"),
		drawer ? ASLFR_DrawersOnly : ASLFR_DoPatterns, TRUE,
		drawer ? TAG_IGNORE : ASLFR_InitialPattern, (ULONG) "#?.exe",
		path[0] != '\0' ? ASLFR_InitialDrawer : TAG_IGNORE, (ULONG) path,
		leaf[0] != '\0' ? ASLFR_InitialFile : TAG_IGNORE, (ULONG) leaf,
		TAG_END);
	if (fr == NULL)
		return;
	if (AslRequestTags(fr, TAG_END)) {
		strncpy(path, fr->fr_Drawer != NULL ? (const char *) fr->fr_Drawer : "", sizeof(path) - 1);
		path[sizeof(path) - 1] = '\0';
		if (!drawer)
			AddPart(path, fr->fr_File, sizeof(path));
		SetGadgetAttrs((struct Gadget *) gad[field], win, NULL, STRINGA_TextVal, (ULONG) path, TAG_END);
	}
	FreeAslRequest(fr);
}

/* the window's messages, without waiting */
static void HandleInput(void)
{
	ULONG result;
	UWORD code;

	while ((result = DoMethod(win_obj, WM_HANDLEINPUT, (ULONG) &code)) != WMHI_LASTMSG) {
		switch (result & WMHI_CLASSMASK) {
		case WMHI_CLOSEWINDOW:
			stop_req = running;
			quit_req = 1;
			break;
		case WMHI_RAWKEY:
			if ((result & WMHI_KEYMASK) != KEY_ESC)
				break;
			/* Esc: as Cancel/Stop */
			if (running)
				stop_req = 1;
			else
				quit_req = 1;
			break;
		case WMHI_GADGETUP:
			switch (result & WMHI_GADGETMASK) {
			case GID_CANCEL:
				if (running)
					stop_req = 1;
				else
					quit_req = 1;
				break;
			case GID_EXTRACT:
				if (!running && !done_ok)
					extract_req = 1;
				break;
			case GID_SETUPPICK:
				if (!running)
					Pick(GID_SETUP, FALSE);
				break;
			case GID_DESTPICK:
				if (!running)
					Pick(GID_DEST, TRUE);
				break;
			case GID_SF2:
				sf2_on = (code != 0);
				if (!sf2_on && upload_on) {
					upload_on = 0;
					SetCheck(GID_UPLOAD, 0);
				}
				break;
			case GID_UPLOAD:
				upload_on = (code != 0);
				if (upload_on && !sf2_on) {
					sf2_on = 1;
					SetCheck(GID_SF2, 1);
				}
				break;
			case GID_FIND:
				if (!running)
					find_req = 1;
				break;
			}
			break;
		}
	}
}

static LONG Ticks(void)
{
	struct DateStamp now;

	DateStamp(&now);
	return ((now.ds_Days - t0.ds_Days) * 1440 + (now.ds_Minute - t0.ds_Minute)) * 3000 +
	       (now.ds_Tick - t0.ds_Tick);
}

/* gx_job's progress: the gauge, the line in words, the window's messages */
static int Progress(const struct gx_progress *p)
{
	char text[300], mb[24];
	ULONG done_kb, total_kb, secs, left;
	LONG ticks;

	if (SetSignal(0, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C) {
		stop_req = 1;
		quit_req = 1;
	}
	/* the upload's time left from its own start */
	if (p->phase != last_phase) {
		last_phase = p->phase;
		if (p->phase == GX_PH_UPLOAD || p->phase == GX_PH_FIND) {
			DateStamp(&t0);
			last_ticks = -100;
		}
	}
	ticks = Ticks();
	if (p->phase == GX_PH_FIND) {
		if (ticks - last_ticks >= 10) {
			last_ticks = ticks;
			SetLevel((LONG) (p->total ? p->done * GAUGE_MAX / p->total : 0));
			text[0] = '\0';
			gx_cat(text, sizeof(text), "Looking for the mt32-pi: ");
			gx_cat(text, sizeof(text), p->name);
			SetStatus(text);
		}
		HandleInput();
		return stop_req;
	}
	if (ticks - last_ticks >= 10 || p->done >= p->total) {
		last_ticks = ticks;
		done_kb = p->done >> 10;
		total_kb = (p->total >> 10) + 1;
		SetLevel((LONG) (done_kb * GAUGE_MAX / total_kb));
		/* "DOOM64.WAD: 6.2 of 14.4 MB, 2 min left": at most 40
		 * characters, inside the first text's width */
		text[0] = '\0';
		if (p->phase == GX_PH_SKIP) {
			gx_cat(text, sizeof(text), "Reading up to ");
			gx_cat(text, sizeof(text), p->name);
			gx_cat(text, sizeof(text), "...");
		} else {
			gx_cat(text, sizeof(text), p->name);
			gx_cat(text, sizeof(text), ": ");
			gx_megabytes(mb, p->file_done);
			mb[strlen(mb) - 3] = '\0';
			gx_cat(text, sizeof(text), mb);
			gx_cat(text, sizeof(text), " of ");
			gx_megabytes(mb, p->file_size);
			gx_cat(text, sizeof(text), mb);
		}
		/* what is left, from the pace so far, once there is one */
		secs = (ULONG) ticks / 50;
		if (secs >= 5 && done_kb * 50 >= total_kb && done_kb < total_kb) {
			left = secs * (total_kb - done_kb) / done_kb;
			gx_cat(text, sizeof(text), ", ");
			if (left < 60) {
				gx_catnum(text, sizeof(text), left < 5 ? 5 : (left + 4) / 5 * 5);
				gx_cat(text, sizeof(text), " s left");
			} else {
				gx_catnum(text, sizeof(text), (left + 30) / 60);
				gx_cat(text, sizeof(text), " min left");
			}
		}
		SetStatus(text);
	}
	HandleInput();
	return stop_req;
}

/* what went wrong, in a requester of its own: the line under the gauge is
 * too short for a path and a DOS error. Broken into lines of up to 60
 * characters at spaces. */
static void ErrorRequester(const char *text)
{
	static char body[sizeof(result_msg) + 16];
	struct EasyStruct es;
	ULONG n, line, cut;
	APTR args[1];

	strncpy(body, text, sizeof(body) - 1);
	body[sizeof(body) - 1] = '\0';
	line = 0;
	cut = 0;
	for (n = 0; body[n] != '\0'; n++) {
		if (body[n] == ' ')
			cut = n;
		if (n - line >= 60 && cut > line) {
			body[cut] = '\n';
			line = cut + 1;
		}
	}
	es.es_StructSize = sizeof(es);
	es.es_Flags = 0;
	es.es_Title = (UBYTE *) "GOGExtract";
	es.es_TextFormat = (UBYTE *) "%s";
	es.es_GadgetFormat = (UBYTE *) "OK";
	args[0] = body;
	EasyRequestArgs(win, &es, NULL, args);
}

/* gx_ftp.c's search as the job's progress */
static int FindProgress(const struct gx_ftp_progress *fp)
{
	struct gx_progress p;

	p.phase = GX_PH_FIND;
	p.name = fp->where;
	p.done = p.file_done = fp->done;
	p.total = p.file_size = fp->total;
	return Progress(&p);
}

/* Find: the mt32-pi on the network, into the field */
static void Find(void)
{
	char text[160];
	int err;

	running = 1;
	stop_req = 0;
	Working(TRUE);
	SetLevel(0);
	last_phase = 0;
	err = gx_mt32_find(pi_addr, sizeof(pi_addr), FindProgress);
	running = 0;
	Working(FALSE);
	SetLevel(0);
	text[0] = '\0';
	if (err == GX_FTP_OK) {
		SetGadgetAttrs((struct Gadget *) gad[GID_PIADDR], win, NULL, STRINGA_TextVal, (ULONG) pi_addr, TAG_END);
		/* found: the upload is what it was looked for */
		upload_on = sf2_on = 1;
		SetCheck(GID_UPLOAD, 1);
		SetCheck(GID_SF2, 1);
		gx_cat(text, sizeof(text), "The mt32-pi is at ");
		gx_cat(text, sizeof(text), pi_addr);
		gx_cat(text, sizeof(text), ".");
	} else if (err == GX_FTP_STOPPED) {
		gx_cat(text, sizeof(text), "Stopped looking.");
	} else {
		gx_cat(text, sizeof(text), "No mt32-pi answered: type its address.");
	}
	SetStatus(text);
}

static void Extract(void)
{
	char text[80], mb[24];
	int err;

	FieldText(GID_SETUP, setup_path, sizeof(setup_path));
	FieldText(GID_DEST, dest_path, sizeof(dest_path));
	if (gad[GID_PIADDR] != NULL)
		FieldText(GID_PIADDR, pi_addr, sizeof(pi_addr));
	gx_set_sf2(sf2_on);
	gx_set_upload(upload_on ? (pi_addr[0] != '\0' ? pi_addr : "AUTO") : NULL, NULL, NULL);
	last_phase = 0;
	running = 1;
	stop_req = 0;
	Working(TRUE);
	SetLevel(0);
	SetStatus("Reading the installer's headers...");
	DateStamp(&t0);
	last_ticks = -100;
	err = gx_job(setup_path, dest_path, Progress, result_msg, sizeof(result_msg));
	running = 0;
	gui_rc = gx_rc(err);
	done_ok = err == GX_OK;
	SetLevel(done_ok ? GAUGE_MAX : 0);
	Working(FALSE);
	if (err == GX_OK) {
		text[0] = '\0';
		gx_cat(text, sizeof(text), "Done: the three files are there (");
		gx_megabytes(mb, gx_last_bytes());
		gx_cat(text, sizeof(text), mb);
		gx_cat(text, sizeof(text), ").");
		SetStatus(text);
	} else if (err == GX_E_CANCEL) {
		SetStatus("Stopped; nothing was kept.");
	} else if (err == GX_E_NONAME) {
		SetStatus("Choose the installer and the drawer first.");
	} else {
		SetStatus("Not unpacked: see the message.");
		ErrorRequester(result_msg);
	}
	/* the SoundFont's and the upload's sentences need more than the line;
	 * with GO (the Installer) only a failed upload stops the window from
	 * closing itself, so its reason is seen */
	if (done_ok && (upload_on || sf2_on) && (!go_mode || (upload_on && gx_upload_result() != GX_FTP_OK)))
		ErrorRequester(result_msg);
	if (done_ok && go_mode)
		quit_req = 1;
}

LONG gx_gui_run(CONST_STRPTR setup, CONST_STRPTR dest, BOOL go, BOOL sf2, CONST_STRPTR mt32pi)
{
	ULONG sigmask = 0;
	int i;

	upload_on = mt32pi != NULL;
	sf2_on = sf2 || upload_on;
	pi_addr[0] = '\0';
	if (mt32pi != NULL && !((mt32pi[0] | 0x20) == 'a' && (mt32pi[1] | 0x20) == 'u' &&
				(mt32pi[2] | 0x20) == 't' && (mt32pi[3] | 0x20) == 'o' && mt32pi[4] == '\0')) {
		strncpy(pi_addr, (const char *) mt32pi, sizeof(pi_addr) - 1);
		pi_addr[sizeof(pi_addr) - 1] = '\0';
	}
	net_ok = gx_net_open();
	find_req = 0;

	for (i = 0; i < GID_COUNT; i++)
		gad[i] = NULL;
	glyphs[0] = glyphs[1] = NULL;
	strncpy(setup_path, setup != NULL ? (const char *) setup : "", sizeof(setup_path) - 1);
	strncpy(dest_path, dest != NULL ? (const char *) dest : "", sizeof(dest_path) - 1);
	/* the longest line it shows: it sets the line's width */
	strcpy(status[0], "Choose GOG's installer, then press Extract.");
	status_cur = 0;
	running = stop_req = quit_req = extract_req = done_ok = 0;
	go_mode = go;
	gui_rc = RETURN_WARN;
	last_level = -1;

	win_obj = BuildWindow();
	if (win_obj == NULL)
		gui_rc = RETURN_FAIL;
	else if ((win = (struct Window *) DoMethod(win_obj, WM_OPEN, NULL)) == NULL)
		gui_rc = RETURN_FAIL;
	else {
		GetAttr(WINDOW_SigMask, win_obj, &sigmask);
		extract_req = go;
		while (!quit_req) {
			if (extract_req) {
				extract_req = 0;
				Extract();
				continue;
			}
			if (find_req) {
				find_req = 0;
				Find();
				continue;
			}
			if (Wait(sigmask | SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C)
				quit_req = 1;
			HandleInput();
		}
	}
	if (win_obj != NULL)
		DisposeObject(win_obj);	/* closes the window, disposes the gadgets */
	win_obj = NULL;
	win = NULL;
	for (i = 0; i < 2; i++) {
		if (glyphs[i] != NULL)
			DisposeObject(glyphs[i]);
		glyphs[i] = NULL;
	}
	gx_net_close();
	return gui_rc;
}
