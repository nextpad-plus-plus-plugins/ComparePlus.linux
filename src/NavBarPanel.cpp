/*
 * NavBarPanel.cpp — ComparePlus "Navigation Bar" diff minimap (Linux/GTK4).
 * See NavBarPanel.h. Port of the macOS NavBarPanel.mm (itself a port of the
 * Windows src/NavDlg/NavDialog.{h,cpp}).
 *
 * Rendering model (mirrors the Windows/macOS NavBar): for each of the two
 * views, walk every document line, read its diff marker via SCI_MARKERGET, map
 * the marker mask to a color, and resolve one color per panel pixel-row (diff
 * colors win over the background). Draw two side-by-side columns of 1px rows
 * scaled to the panel height. A translucent box marks each view's viewport;
 * click/drag/wheel scroll both editors. The viewport box is refreshed by a
 * light poll timer.
 *
 * Linux port by Andrew Letov, 2026 (GPL v3, as upstream).
 */
#include <gtk/gtk.h>
#include <cairo.h>

#include <vector>
#include <algorithm>
#include <cmath>

#include "NavBarPanel.h"
#include "CompareHelpers.h"   // CallScintilla, MAIN/SUB_VIEW, marker masks, nppData
#include "Scintilla.h"        // SCI_*, STYLE_DEFAULT

namespace
{

const double kMargin = 1.0;   // border inset
const double kGap    = 1.0;   // gap between the two columns

// ── panel state (one instance for the plugin's lifetime, like macOS) ────────
GtkWidget*      gArea    = nullptr;   // GtkDrawingArea
uint64_t        gHandle  = 0;         // NPPM_DMM_REGISTERPANEL handle
bool            gVisible = false;
guint           gTimer   = 0;
intptr_t        gLastFV[2] = { -1, -1 };

NavBar::Colors    gColors  = { 0xC6FFC6, 0xC6C6FF, 0x98E7E7, 0xFFE6CC, 0xFFFFFF };
std::vector<int>  gRows[2];           // resolved Scintilla color per pixel-row, per view
int               gUsedRows[2] = { 0, 0 };
intptr_t          gLineCount[2] = { 0, 0 };
double            gScale = 0.0;       // shared pixels-per-line
int               gBuiltRows = 0;
bool              gDirty = true;

// Scintilla COLORREF (0x00BBGGRR, red in the low byte) → cairo rgb.
inline void setSciColor(cairo_t* cr, int c, double alpha = 1.0)
{
    cairo_set_source_rgba(cr, (c & 0xFF) / 255.0, ((c >> 8) & 0xFF) / 255.0,
                          ((c >> 16) & 0xFF) / 255.0, alpha);
}

inline bool viewExists(int v)
{
    return cpViewSci(v) != nullptr;
}

int contentRows()
{
    int h = gArea ? (int)std::floor(gtk_widget_get_height(gArea) - 2 * kMargin) : 0;
    return (h < 1) ? 1 : h;
}

void rebuild()
{
    const int rows = contentRows();

    // Use the live editor background so the panel matches the current theme.
    int bg = viewExists(MAIN_VIEW)
           ? (int)CallScintilla(MAIN_VIEW, SCI_STYLEGETBACK, STYLE_DEFAULT, 0) : 0xFFFFFF;
    gColors.background = bg;

    gLineCount[MAIN_VIEW] = viewExists(MAIN_VIEW) ? CallScintilla(MAIN_VIEW, SCI_GETLINECOUNT, 0, 0) : 0;
    gLineCount[SUB_VIEW]  = viewExists(SUB_VIEW)  ? CallScintilla(SUB_VIEW,  SCI_GETLINECOUNT, 0, 0) : 0;

    // SHARED pixels-per-line scale (== Windows m_pixelsPerLine = navHeight /
    // max(lines0, lines1), capped at 5). Both columns use the same scale, so
    // each line is plotted by its RAW document line number — the longer file
    // fills the height and the shorter file's column ends early.
    intptr_t maxLines = std::max(gLineCount[MAIN_VIEW], gLineCount[SUB_VIEW]);
    if (maxLines < 1) maxLines = 1;
    double scale = (double)rows / (double)maxLines;
    if (scale > 5.0) scale = 5.0;
    gScale = scale;

    for (int v = 0; v < 2; ++v)
    {
        const intptr_t lc = gLineCount[v];

        int usedRows = (int)std::llround((double)lc * scale);
        if (usedRows > rows) usedRows = rows;
        if (usedRows < 0)    usedRows = 0;
        gUsedRows[v] = usedRows;

        std::vector<int>& col = gRows[v];
        col.assign(usedRows, bg);

        if (lc <= 0 || usedRows <= 0)
            continue;

        for (intptr_t line = 0; line < lc; ++line)
        {
            const int m = logiMask((int)CallScintilla(v, SCI_MARKERGET, line, 0));
            if (!m)
                continue;

            int color;
            if      (m & MARKER_MASK_ADDED)   color = gColors.added;
            else if (m & MARKER_MASK_REMOVED) color = gColors.removed;
            else if (m & MARKER_MASK_MOVED)   color = gColors.moved;
            else if (m & MARKER_MASK_CHANGED) color = gColors.changed;
            else                              continue;

            // A doc line occupies the pixel band [line*scale, (line+1)*scale);
            // for scale < 1 (huge files) the band is a single pixel and diffs win.
            int y0 = (int)std::floor((double)line * scale);
            int y1 = (int)std::floor((double)(line + 1) * scale);
            if (y1 <= y0) y1 = y0 + 1;
            if (y0 < 0)        y0 = 0;
            if (y1 > usedRows) y1 = usedRows;

            for (int y = y0; y < y1; ++y)
                if (col[y] == bg)
                    col[y] = color;
        }
    }

    gBuiltRows = rows;
    gDirty     = false;
}

void draw(GtkDrawingArea*, cairo_t* cr, int width, int height, gpointer)
{
    const int rows = contentRows();
    if (gDirty || gBuiltRows != rows)
        rebuild();

    // Background
    setSciColor(cr, gColors.background);
    cairo_rectangle(cr, 0, 0, width, height);
    cairo_fill(cr);

    double colW = (width - 2 * kMargin - kGap) / 2.0;
    if (colW < 1) colW = 1;
    const double xCol[2] = { kMargin, kMargin + colW + kGap };
    const double top     = kMargin;

    // Grey pen for column borders + viewport box (== Windows RGB(128,128,128)).
    const int grey = 0x808080;
    // Viewport selector fill = inverse of the background, at low alpha.
    const int selFill = gColors.background ^ 0xFFFFFF;

    for (int v = 0; v < 2; ++v)
    {
        const std::vector<int>& col = gRows[v];
        const int n = (int)col.size();

        // 1px diff rows
        for (int y = 0; y < n; ++y)
        {
            const int c = col[y];
            if (c == gColors.background)
                continue;                       // background already filled
            setSciColor(cr, c);
            cairo_rectangle(cr, xCol[v], top + y, colW, 1.0);
            cairo_fill(cr);
        }

        // Grey border around the column's used height (shorter file ends early).
        double usedH = (double)gUsedRows[v];
        if (usedH < 1) usedH = 1;
        setSciColor(cr, grey);
        cairo_set_line_width(cr, 1.0);
        cairo_rectangle(cr, xCol[v] + 0.5, top + 0.5, colW - 1.0, usedH - 1.0);
        cairo_stroke(cr);

        // Per-view viewport box, mapped by this view's own visible range and
        // the SHARED scale — the two boxes can sit at different heights when
        // the panes are annotation-aligned.
        if (viewExists(v) && gLineCount[v] > 0 && gScale > 0.0)
        {
            const intptr_t fv  = CallScintilla(v, SCI_GETFIRSTVISIBLELINE, 0, 0);
            const intptr_t los = CallScintilla(v, SCI_LINESONSCREEN, 0, 0);
            intptr_t docTop = CallScintilla(v, SCI_DOCLINEFROMVISIBLE, fv, 0);
            intptr_t docBot = CallScintilla(v, SCI_DOCLINEFROMVISIBLE, fv + los, 0);
            if (docBot < docTop) docBot = docTop;

            double yTop = top + (double)docTop * gScale;
            double yBot = top + (double)docBot * gScale;
            if (yTop < top)         yTop = top;
            if (yBot > top + usedH) yBot = top + usedH;
            double hgt = yBot - yTop;
            if (hgt < 2) hgt = 2;

            setSciColor(cr, selFill, 0.30);
            cairo_rectangle(cr, xCol[v], yTop, colW, hgt);
            cairo_fill(cr);
            setSciColor(cr, grey);
            cairo_rectangle(cr, xCol[v] + 0.5, yTop + 0.5, colW - 1.0, hgt - 1.0);
            cairo_stroke(cr);
        }
    }
}

// ── interaction: scroll both editors ────────────────────────────────────────
void scrollToY(double y)
{
    if (gScale <= 0.0)
        return;

    // y maps to a raw document line via the shared scale (same line number in
    // both views, matching the Windows raw-line plotting).
    const double lineF = (y - kMargin) / gScale;

    for (int v = 0; v < 2; ++v)
    {
        if (!viewExists(v) || gLineCount[v] <= 0)
            continue;

        intptr_t docLine = (intptr_t)lineF;
        if (docLine < 0)                   docLine = 0;
        else if (docLine >= gLineCount[v]) docLine = gLineCount[v] - 1;

        const intptr_t los     = CallScintilla(v, SCI_LINESONSCREEN, 0, 0);
        intptr_t       visLine = CallScintilla(v, SCI_VISIBLEFROMDOCLINE, docLine, 0) - los / 2;
        if (visLine < 0) visLine = 0;

        CallScintilla(v, SCI_SETFIRSTVISIBLELINE, visLine, 0);
    }
    if (gArea) gtk_widget_queue_draw(gArea);
}

void onClick(GtkGestureClick*, int, double, double y, gpointer)   { scrollToY(y); }
void onDrag(GtkGestureDrag* g, double, double dy, gpointer)
{
    double sx = 0, sy = 0;
    gtk_gesture_drag_get_start_point(GTK_GESTURE_DRAG(g), &sx, &sy);
    scrollToY(sy + dy);
}

gboolean onScroll(GtkEventControllerScroll*, double, double dy, gpointer)
{
    intptr_t lines = (intptr_t)std::llround(dy * 3.0);   // wheel notch ≈ 3 lines
    if (lines == 0)
        lines = (dy > 0) ? 1 : (dy < 0 ? -1 : 0);
    if (lines == 0)
        return FALSE;

    for (int v = 0; v < 2; ++v)
    {
        if (!viewExists(v))
            continue;
        intptr_t fv = CallScintilla(v, SCI_GETFIRSTVISIBLELINE, 0, 0) + lines;
        if (fv < 0) fv = 0;
        CallScintilla(v, SCI_SETFIRSTVISIBLELINE, fv, 0);
    }
    if (gArea) gtk_widget_queue_draw(gArea);
    return TRUE;
}

void ensureArea()
{
    if (gArea) return;
    gArea = gtk_drawing_area_new();
    gtk_widget_set_size_request(gArea, 120, -1);
    gtk_widget_set_hexpand(gArea, TRUE);
    gtk_widget_set_vexpand(gArea, TRUE);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(gArea), draw, nullptr, nullptr);

    GtkGesture* click = gtk_gesture_click_new();
    g_signal_connect(click, "pressed", G_CALLBACK(onClick), nullptr);
    gtk_widget_add_controller(gArea, GTK_EVENT_CONTROLLER(click));

    GtkGesture* drag = gtk_gesture_drag_new();
    g_signal_connect(drag, "drag-update", G_CALLBACK(onDrag), nullptr);
    gtk_widget_add_controller(gArea, GTK_EVENT_CONTROLLER(drag));

    GtkEventController* scroll =
        gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);
    g_signal_connect(scroll, "scroll", G_CALLBACK(onScroll), nullptr);
    gtk_widget_add_controller(gArea, scroll);
}

gboolean pollTick(gpointer)
{
    if (!gVisible || !gArea)
        return G_SOURCE_CONTINUE;
    // Viewport box follows the editors' scroll positions (the panel has no
    // scroll-event feed of its own — same light poll as the macOS port).
    intptr_t fv0 = viewExists(MAIN_VIEW) ? CallScintilla(MAIN_VIEW, SCI_GETFIRSTVISIBLELINE, 0, 0) : -1;
    intptr_t fv1 = viewExists(SUB_VIEW)  ? CallScintilla(SUB_VIEW,  SCI_GETFIRSTVISIBLELINE, 0, 0) : -1;
    if (fv0 != gLastFV[0] || fv1 != gLastFV[1])
    {
        gLastFV[0] = fv0;
        gLastFV[1] = fv1;
        gtk_widget_queue_draw(gArea);
    }
    return G_SOURCE_CONTINUE;
}

void startTimer()
{
    if (!gTimer)
        gTimer = g_timeout_add(120, pollTick, nullptr);
}

void stopTimer()
{
    if (gTimer) { g_source_remove(gTimer); gTimer = 0; }
}

} // anonymous namespace


void NavBar::Show(const Colors& colors)
{
    ensureArea();
    gColors = colors;
    gDirty  = true;

    if (gHandle == 0)
    {
        // Linux ABI: wParam = title, lParam = widget (reversed vs macOS). Sent
        // straight to the host — panel registration has no view semantics.
        intptr_t h = cpSendMessage(nppData._nppHandle, NPPM_DMM_REGISTERPANEL,
                                   (uintptr_t)"ComparePlus NavBar", (intptr_t)gArea);
        if (h > 0) gHandle = (uint64_t)h;
    }

    if (gHandle > 0)
        cpSendMessage(nppData._nppHandle, NPPM_DMM_SHOWPANEL, (uintptr_t)gHandle, 0);

    gVisible   = true;
    gLastFV[0] = gLastFV[1] = -1;
    gtk_widget_queue_draw(gArea);
    startTimer();
}

void NavBar::Hide()
{
    if (gHandle > 0)
        cpSendMessage(nppData._nppHandle, NPPM_DMM_HIDEPANEL, (uintptr_t)gHandle, 0);

    gVisible = false;
    stopTimer();
}

bool NavBar::IsVisible()
{
    return gVisible;
}

void NavBar::Refresh(const Colors& colors)
{
    if (!gVisible || !gArea)
        return;
    gColors = colors;
    gDirty  = true;
    gtk_widget_queue_draw(gArea);
}

void NavBar::Shutdown()
{
    stopTimer();
    if (gHandle > 0)
    {
        cpSendMessage(nppData._nppHandle, NPPM_DMM_UNREGISTERPANEL, (uintptr_t)gHandle, 0);
        gHandle = 0;
    }
    gArea    = nullptr;   // host owns/destroys the widget on unregister
    gVisible = false;
}
