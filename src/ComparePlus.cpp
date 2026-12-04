/*
 * This file is part of ComparePlus plugin for Notepad++ (macOS port)
 * Copyright (C)2011 Jean-Sebastien Leroy (jean.sebastien.leroy@gmail.com)
 * Copyright (C)2017-2025 Pavel Nedev (pg.nedev@gmail.com)
 *
 * macOS port by Andrey Letov, 2026
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */


#include "NppPluginInterfaceLinux.h"
#include "Scintilla.h"

#include "CompareHelpers.h"
#include "CompareSettings.h"
#include "NavBarPanel.h"
#include "Engine/Engine.h"
#include "Engine/diff.h"
#include "Engine/diff_types.h"

#include <gtk/gtk.h>

#include <cstring>
#include <string>
#include <vector>
#include <unordered_map>
#include <algorithm>
#include <functional>
#include <sstream>
#include <cstdint>
#include <cassert>


// =====================================================================
//  Plugin identity
// =====================================================================

static const char* PLUGIN_NAME = "ComparePlus";
static const char* PLUGIN_VERSION = "1.0.8";


// =====================================================================
//  Menu item count (including separators)
// =====================================================================

static const int NB_MENU_COMMANDS = 37;

static FuncItem funcItem[NB_MENU_COMMANDS];


// =====================================================================
//  Globals exported for CompareHelpers / Engine
// =====================================================================

NppData nppData;

int nppBookmarkMarker = -1;
int indicatorHighlight = -1;
int marginNum = -1;
int gMarginWidth = 20;

// Globals required by Engine.cpp
CompareColors compareColors;
progress_ptr globalProgress;


// =====================================================================
//  Internal plugin state
// =====================================================================

static UserSettings Settings;

static bool pluginReady = false;
static bool compareMode = false;
static bool scrollSyncEnabled = true;
static bool autoRecompareEnabled = false;
static bool bookmarksAsSyncPoints = false;
static bool navBarVisible = false;
static bool lastDarkMode = false;   // tracks NPPM_ISDARKMODEENABLED; the host sends no
                                    // NPPN_DARKMODECHANGED, so we poll for theme flips.

// Build the NavBar diff colors from the active theme's color settings.
static NavBar::Colors navBarColors()
{
    ColorSettings& c = Settings.colors();
    return NavBar::Colors{ c.added, c.removed, c.changed, c.moved, c._default };
}


// Allocated marker IDs (base offset from NPPM_ALLOCATEMARKER)
/* npplnx-8pu.16 — markerBaseId retired: ids go through physMarker()/
 * physMask() (CompareHelpers.h), table picked by the layout probe. */

// Active compare data
static CompareSummary activeSummary;
static intptr_t compareBuffIds[2] = { -1, -1 }; // [MAIN_VIEW], [SUB_VIEW]

// Pending auto-recompare flag
static bool recompareNeeded = false;

// Reentrancy guard for scroll sync
static bool syncingScroll = false;

// Saved SCI_GETSCROLLWIDTHTRACKING state for [MAIN_VIEW]/[SUB_VIEW], captured at
// compare start and restored on clear (host-regression hardening — see doCompare).
static int savedScrollWidthTracking[2] = { -1, -1 };

// Implemented in LinuxViewBridge.cpp — temporarily routes CallScintilla(view)
// calls straight to a specific ScintillaView widget (so a clear can target the
// tab that actually carries the markers even after the user switches tabs).
// NULL restores the host's default active-tab routing.
extern void setScintillaRedirect(int viewNum, void* sciWidget);



// =====================================================================
//  Keyboard shortcut definitions (static storage)
// =====================================================================

// Ctrl+Alt+C
static ShortcutKey skCompare         = { true, true, false, false, 'C' };
// Ctrl+Alt+N
static ShortcutKey skCompareSel      = { true, true, false, false, 'N' };
// Ctrl+Alt+Shift+C
static ShortcutKey skFindUnique      = { true, true, true, false, 'C' };
// Ctrl+Alt+Shift+N
static ShortcutKey skFindUniqueSel   = { true, true, true, false, 'N' };
// Ctrl+Alt+D
static ShortcutKey skDiffSinceSave   = { true, true, false, false, 'D' };
// Ctrl+Alt+M
static ShortcutKey skCompareClip     = { true, true, false, false, 'M' };
// Ctrl+Alt+V
static ShortcutKey skSVNDiff         = { true, true, false, false, 'V' };
// Ctrl+Alt+G
static ShortcutKey skGitDiff         = { true, true, false, false, 'G' };
// Ctrl+Alt+X
static ShortcutKey skClearActive     = { true, true, false, false, 'X' };
// Alt+PageUp
static ShortcutKey skPrevDiff        = { false, true, false, false, 0x21 }; // NSPageUpFunctionKey mapped to VK_PRIOR
// Alt+PageDown
static ShortcutKey skNextDiff        = { false, true, false, false, 0x22 }; // NSPageDownFunctionKey mapped to VK_NEXT
// Ctrl+Alt+PageUp
static ShortcutKey skFirstDiff       = { true, true, false, false, 0x21 };
// Ctrl+Alt+PageDown
static ShortcutKey skLastDiff        = { true, true, false, false, 0x22 };
// Ctrl+Alt+Shift+PageUp
static ShortcutKey skPrevChangedLine = { true, true, true, false, 0x21 };
// Ctrl+Alt+Shift+PageDown
static ShortcutKey skNextChangedLine = { true, true, true, false, 0x22 };


// =====================================================================
//  Forward declarations  --  menu command callbacks
// =====================================================================

static void cmdCompare();
static void cmdCompareSelections();
static void cmdFindUniqueLines();
static void cmdFindUniqueLinesInSel();
static void cmdDiffSinceLastSave();
static void cmdCompareToClipboard();
static void cmdSVNDiff();
static void cmdGitDiff();
static void cmdClearActiveCompare();
static void cmdClearAllCompares();
static void cmdPrevDiffBlock();
static void cmdNextDiffBlock();
static void cmdFirstDiffBlock();
static void cmdLastDiffBlock();
static void cmdPrevDiffInChangedLine();
static void cmdNextDiffInChangedLine();
static void cmdActiveCompareSummary();
static void cmdCopyVisibleLines();
static void cmdDeleteVisibleLines();
static void cmdBookmarkVisibleLines();
static void cmdCompareOptions();
static void cmdBookmarksAsSyncPoints();
static void cmdDiffsVisualFilters();
static void cmdNavigationBar();
static void cmdAutoRecompare();
static void cmdSettings();
static void cmdHelpAbout();


// =====================================================================
//  Forward declarations  --  internal helpers
// =====================================================================

static void doCompare(bool selectionOnly, bool findUniqueMode, bool skipSetup = false);
static void clearCompare(int view);
static void clearAllCompares();
static void abandonCompare();
static void cmdClearActiveCompare();
static void navigateToDiff(bool forward, bool firstLast);
static void navigateInChangedLine(bool forward);
static void setupMarkers();
static void applyMarkerColors();
static void syncScrollPositions(int changedView);
static void showSettingsDialog();
static void showCompareOptionsDialog();
static void showDiffsVisualFiltersDialog();
static void showAboutDialog();
static void updateMenuChecks();
static intptr_t getBuffIdForView(int view);
static std::string getFilePath(intptr_t buffId);
static void showMessage(const char* title, const char* info);

// GTK host-integration helpers (defined at the bottom; replace the macOS
// getHostController / captureComparedEditors / comparedScintillaView / Cocoa
// clipboard). cpParentWindow gives dialogs a transient parent.
GtkWindow* cpParentWindow();
static void  captureComparedEditors();
static void* comparedScintillaView(int view);
static std::string cpClipboardReadText();
static void        cpClipboardSetText(const std::string& text);


// =====================================================================
//  Marker setup
// =====================================================================

static void setupMarkers()
{
    // npplnx-8pu.16 — adaptive marker layout (decision D2/D4).
    //
    // The logical enum is the macOS/Windows contiguous 0..15; the host
    // layout decides the PHYSICAL ids. Probe: the git-gutter margin mask
    // (SCI_GETMARGINMASKN(3)) is markers 2/3/4 (0x1C) on the shipped
    // legacy layout and 15/16/17 after the Windows-parity remap.
    //   legacy:   physical = {0,1,5..18} — the historical dodge around
    //             the gutter/bookmark/history/fold ids (ARROW = 18
    //             still overlaps hide-lines-end, pre-existing).
    //   remapped: physical = logical 0..15 — 15 overlaps git-added,
    //             accepted (D4): our symbols are only DEFINED while a
    //             compare is live, exactly like shipped macOS (whose
    //             16-marker ALLOCATEMARKER ask is always refused and
    //             falls back to raw 0-15).
    // The courtesy ALLOCATEMARKER call keeps the host's bookkeeping
    // honest for other plugins; its grant cannot cover 16 on any layout,
    // so the result is ignored on refusal — same as macOS.
    cpLegacyLayout =
        (CallScintilla(MAIN_VIEW, SCI_GETMARGINMASKN, 3, 0) & 0x38000) == 0;
    int allocated = -1;
    nppData._sendMessage(nppData._nppHandle, NPPM_ALLOCATEMARKER, 16, (intptr_t)&allocated);

    // Allocate indicator for within-line changes
    allocateIndicator();

    // Allocate margin for symbols
    allocateMarginNum();

    // Read Npp bookmark marker ID
    readNppBookmarkID();

    // NOTE: applyMarkerColors() is deferred to compare-time to avoid
    // corrupting fold markers (25-31) at startup with SCI_MARKERDEFINE calls.
}


static void applyMarkerColors()
{
    // Select light or dark colors based on mode
    if (isDarkModeNPP())
        Settings.useDarkColors();
    else
        Settings.useLightColors();

    ColorSettings& colors = Settings.colors();

    for (int view = 0; view < 2; ++view)
    {
        // Line background markers (SC_MARK_BACKGROUND)
        int lineMarkers[] = {
            MARKER_CHANGED_LINE,
            MARKER_ADDED_LINE,
            MARKER_REMOVED_LINE,
            MARKER_MOVED_LINE,
            MARKER_BLANK
        };
        int lineColors[] = {
            colors.changed,
            colors.added,
            colors.removed,
            colors.moved,
            colors._default
        };

        for (int i = 0; i < 5; ++i)
        {
            int mid = physMarker(lineMarkers[i]);
            CallScintilla(view, SCI_MARKERDEFINE, mid, SC_MARK_BACKGROUND);
            CallScintilla(view, SCI_MARKERSETBACK, mid, lineColors[i]);
            CallScintilla(view, SCI_MARKERSETFORE, mid, lineColors[i]);
        }

        // Symbol markers for the margin
        struct SymbolDef {
            int marker;
            int shape;
            int color;
        };

        SymbolDef symbols[] = {
            { MARKER_CHANGED_SYMBOL,          SC_MARK_FULLRECT,      colors.changed },
            { MARKER_CHANGED_LOCAL_SYMBOL,    SC_MARK_FULLRECT,      colors.changed },
            { MARKER_ADDED_SYMBOL,            SC_MARK_FULLRECT,      colors.added },
            { MARKER_ADDED_LOCAL_SYMBOL,      SC_MARK_FULLRECT,      colors.added },
            { MARKER_REMOVED_SYMBOL,          SC_MARK_FULLRECT,      colors.removed },
            { MARKER_REMOVED_LOCAL_SYMBOL,    SC_MARK_FULLRECT,      colors.removed },
            { MARKER_MOVED_LINE_SYMBOL,       SC_MARK_FULLRECT,      colors.moved },
            { MARKER_MOVED_BLOCK_BEGIN_SYMBOL,SC_MARK_FULLRECT,      colors.moved },
            { MARKER_MOVED_BLOCK_MID_SYMBOL,  SC_MARK_VLINE,         colors.moved },
            { MARKER_MOVED_BLOCK_END_SYMBOL,  SC_MARK_LCORNERCURVE,  colors.moved },
            { MARKER_ARROW_SYMBOL,            SC_MARK_ARROW,         0x000000 },
        };

        for (const auto& s : symbols)
        {
            int mid = physMarker(s.marker);
            CallScintilla(view, SCI_MARKERDEFINE, mid, s.shape);
            CallScintilla(view, SCI_MARKERSETBACK, mid, s.color);
            CallScintilla(view, SCI_MARKERSETFORE, mid, s.color);
        }

        // Configure indicator for within-line highlights
        if (indicatorHighlight >= 0)
        {
            CallScintilla(view, SCI_INDICSETSTYLE, indicatorHighlight, INDIC_ROUNDBOX);
            CallScintilla(view, SCI_INDICSETFORE, indicatorHighlight, colors.added_part);
            CallScintilla(view, SCI_INDICSETALPHA, indicatorHighlight, 100);
            CallScintilla(view, SCI_INDICSETOUTLINEALPHA, indicatorHighlight, 255);
            CallScintilla(view, SCI_INDICSETUNDER, indicatorHighlight, 1);
        }

        // Set up compare margin (symbol column)
        if (marginNum >= 0)
        {
            CallScintilla(view, SCI_SETMARGINTYPEN, marginNum, SC_MARGIN_SYMBOL);
            CallScintilla(view, SCI_SETMARGINWIDTHN, marginNum, Settings.HideMargin ? 0 : gMarginWidth);
            CallScintilla(view, SCI_SETMARGINSENSITIVEN, marginNum, 0);

            // Build a mask of all our marker IDs
            int mask = 0;
            for (int m = 0; m < 16; ++m)
                mask |= (1 << physMarker(m));
            CallScintilla(view, SCI_SETMARGINMASKN, marginNum, mask);
        }
    }
}


// =====================================================================
//  Buffer ID / path helpers
// =====================================================================

static intptr_t getBuffIdForView(int view)
{
    // The macOS plugin host doesn't support NPPM_GETBUFFERIDFROMPOS/NPPM_GETCURRENTDOCINDEX.
    // Instead, we can get the current buffer ID directly — but only for the active view.
    // For the OTHER view, we need to temporarily switch to it.
    int currentView = getCurrentViewId();
    if (view == currentView) {
        return getCurrentBuffId();
    }
    // For the other view, use the scintilla handle to get doc pointer as a buffer ID proxy.
    // The macOS host uses EditorView* pointers as buffer IDs.
    // SCI_GETDOCPOINTER gives us a unique doc identifier for each view.
    return CallScintilla(view, SCI_GETDOCPOINTER, 0, 0);
}


static std::string getFilePath(intptr_t buffId)
{
    char buf[1024] = {};
    nppData._sendMessage(nppData._nppHandle, NPPM_GETFULLPATHFROMBUFFERID, buffId, (intptr_t)buf);
    return std::string(buf);
}


// =====================================================================
//  Message/Alert helper
// =====================================================================

// Non-blocking info alert (macOS NSAlert runModal → GtkAlertDialog show).
static void showMessage(const char* title, const char* info)
{
    GtkAlertDialog* a = gtk_alert_dialog_new("%s", title ? title : "ComparePlus");
    if (info && *info) gtk_alert_dialog_set_detail(a, info);
    gtk_alert_dialog_show(a, cpParentWindow());
    g_object_unref(a);
}

// Modal Yes/No confirmation (spins a nested GMainLoop, like the macOS
// runModal). Returns true on the affirmative (first) button.
static bool confirmDialog(const char* title, const char* info,
                          const char* yesLabel, const char* noLabel)
{
    GtkAlertDialog* a = gtk_alert_dialog_new("%s", title ? title : "ComparePlus");
    if (info && *info) gtk_alert_dialog_set_detail(a, info);
    const char* buttons[] = { yesLabel, noLabel, nullptr };
    gtk_alert_dialog_set_buttons(a, buttons);
    gtk_alert_dialog_set_default_button(a, 0);
    gtk_alert_dialog_set_cancel_button(a, 1);

    struct Ctx { int result; GMainLoop* loop; } ctx { 1, g_main_loop_new(nullptr, FALSE) };
    gtk_alert_dialog_choose(a, cpParentWindow(), nullptr,
        +[](GObject* src, GAsyncResult* res, gpointer u) {
            Ctx* c = (Ctx*)u;
            c->result = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(src), res, nullptr);
            if (g_main_loop_is_running(c->loop)) g_main_loop_quit(c->loop);
        }, &ctx);
    g_main_loop_run(ctx.loop);
    g_main_loop_unref(ctx.loop);
    g_object_unref(a);
    return ctx.result == 0;
}


// =====================================================================
//  Alignment blanks — insert annotation-based blank lines to align diffs
// =====================================================================

static void alignDiffs()
{
    if (activeSummary.alignmentInfo.empty())
        return;

    // Clear any previous alignment annotations
    CallScintilla(MAIN_VIEW, SCI_ANNOTATIONCLEARALL, 0, 0);
    CallScintilla(SUB_VIEW, SCI_ANNOTATIONCLEARALL, 0, 0);

    // Enable annotation display
    CallScintilla(MAIN_VIEW, SCI_ANNOTATIONSETVISIBLE, ANNOTATION_STANDARD, 0);
    CallScintilla(SUB_VIEW, SCI_ANNOTATIONSETVISIBLE, ANNOTATION_STANDARD, 0);

    const auto& align = activeSummary.alignmentInfo;

    for (size_t i = 0; i + 1 < align.size(); ++i)
    {
        const intptr_t mainEnd = align[i + 1].main.line;
        const intptr_t subEnd  = align[i + 1].sub.line;

        const intptr_t mainSpan = mainEnd - align[i].main.line;
        const intptr_t subSpan  = subEnd  - align[i].sub.line;

        if (mainSpan > subSpan)
        {
            // Sub view needs blank lines to match the main view's span
            intptr_t blanks = mainSpan - subSpan;
            // addBlankSection uses getPreviousUnhiddenLine(view, line), so passing
            // subEnd places the annotation after the last line of this sub section.
            if (subEnd > 0 && subEnd <= getLinesCount(SUB_VIEW))
                addBlankSection(SUB_VIEW, subEnd, blanks);
        }
        else if (subSpan > mainSpan)
        {
            // Main view needs blank lines to match the sub view's span
            intptr_t blanks = subSpan - mainSpan;
            if (mainEnd > 0 && mainEnd <= getLinesCount(MAIN_VIEW))
                addBlankSection(MAIN_VIEW, mainEnd, blanks);
        }
    }
}


// =====================================================================
//  IDM constants for NPPM_MENUCOMMAND
// =====================================================================

// =====================================================================
//  Host action helper — get the window controller and call a selector.
// =====================================================================

// Pre-captured selection lines for selection compare (set before doCompare)
static std::pair<intptr_t, intptr_t> savedSelectionMain = {-1, -1};
static std::pair<intptr_t, intptr_t> savedSelectionSub  = {-1, -1};


// =====================================================================
//  Core compare implementation
// =====================================================================

static void doCompare(bool selectionOnly, bool findUniqueMode, bool skipSetup)
{
    if (!skipSetup)
    {
        // Check that at least 2 files are open (primary + vertical split).
        if (cpTotalFileCount() < 2)
        {
            showMessage("ComparePlus", "You should have at least 2 open files to compare.");
            return;
        }

        // Step 1: Ensure a vertical split with one document per view.
        // moveToOtherVerticalView: is a TOGGLE in the host: invoking it when a
        // split already exists moves the active document BACK to primary and
        // empties the sub view. Since host v1.0.7 NPPM_GETNBOPENFILES reports
        // real per-view counts (it used to always return 1), an emptied view
        // makes the guard below fire a bogus "Two files are needed" error.
        // Only perform the split when the sub view is currently empty.
        if (getNumberOfFiles(SUB_VIEW) == 0)
            cpHostMoveToOtherVerticalView();
    }

    // Step 2: Run the compare
    int currentViewId = getCurrentViewId();

    int view1 = MAIN_VIEW;
    int view2 = SUB_VIEW;

    int filesInMain = getNumberOfFiles(MAIN_VIEW);
    int filesInSub  = getNumberOfFiles(SUB_VIEW);

    if (filesInMain == 0 || filesInSub == 0)
    {
        showMessage("ComparePlus", "Two files are needed to compare.");
        return;
    }

    // Verify both views have content
    if (isFileEmpty(view1) && isFileEmpty(view2))
    {
        showMessage("ComparePlus", "Both files are empty, nothing to compare.");
        return;
    }

    // Clear any previous compare
    clearAllCompares();

    // Store buffer IDs for the compare pair
    compareBuffIds[MAIN_VIEW] = getBuffIdForView(MAIN_VIEW);
    compareBuffIds[SUB_VIEW]  = getBuffIdForView(SUB_VIEW);

    // Remember exactly which editors get marked so a later clear can target them
    // directly, even if the user switches tabs in either view first (issues #7/#9).
    captureComparedEditors();

    // Encoding check
    if (Settings.EncodingsCheck)
    {
        int enc1 = getEncoding(compareBuffIds[view1]);
        int enc2 = getEncoding(compareBuffIds[view2]);
        if (enc1 != enc2)
        {
            if (!confirmDialog("Encoding Mismatch",
                    "The two files have different encodings. The comparison "
                    "result may not be meaningful. Continue?", "Continue", "Cancel"))
                return;
        }
    }

    // Build CompareOptions from Settings
    CompareOptions options;
    options.newFileViewId        = Settings.NewFileViewId;
    options.findUniqueMode       = findUniqueMode;
    options.neverMarkIgnored     = Settings.NeverMarkIgnored;
    options.detectMoves          = Settings.DetectMoves;
    options.detectSubBlockDiffs  = Settings.DetectSubBlockDiffs;
    options.detectSubLineMoves   = Settings.DetectSubLineMoves;
    options.detectCharDiffs      = Settings.DetectCharDiffs;
    options.ignoreEmptyLines     = Settings.IgnoreEmptyLines;
    options.ignoreFoldedLines    = Settings.IgnoreFoldedLines;
    options.ignoreHiddenLines    = Settings.IgnoreHiddenLines;
    options.ignoreChangedSpaces  = Settings.IgnoreChangedSpaces;
    options.ignoreAllSpaces      = Settings.IgnoreAllSpaces;
    options.ignoreEOL            = Settings.IgnoreEOL;
    options.ignoreCase           = Settings.IgnoreCase;
    options.bookmarksAsSync      = bookmarksAsSyncPoints;
    options.recompareOnChange    = autoRecompareEnabled;
    options.changedResemblPercent = Settings.ChangedResemblPercent;
    options.selectionCompare     = selectionOnly;

    if (selectionOnly)
    {
        // Use pre-captured selections if available (set by cmdCompareSelections
        // before the tab move), otherwise read from views directly.
        if (savedSelectionMain.first >= 0 && savedSelectionSub.first >= 0)
        {
            options.selections[MAIN_VIEW] = savedSelectionMain;
            options.selections[SUB_VIEW]  = savedSelectionSub;
        }
        else
        {
            options.selections[view1] = getSelectionLines(view1);
            options.selections[view2] = getSelectionLines(view2);
        }
    }

    // Set up ignore regex if configured
    if (Settings.IgnoreRegex && !Settings.IgnoreRegexStr[0].empty())
    {
        options.setIgnoreRegex(Settings.IgnoreRegexStr[0],
            Settings.InvertRegex, Settings.InclRegexNomatchLines,
            Settings.HighlightRegexIgnores, Settings.IgnoreCase);
    }

    // Collect bookmark sync points if enabled
    if (bookmarksAsSyncPoints)
    {
        auto bm1 = getAllBookmarkedLines(view1);
        auto bm2 = getAllBookmarkedLines(view2);

        size_t count = std::min(bm1.size(), bm2.size());
        for (size_t i = 0; i < count; ++i)
            options.syncPoints.push_back(std::make_pair(bm1[i], bm2[i]));

        if (Settings.ManualSyncCheck && bm1.size() != bm2.size())
        {
            char msg[256];
            snprintf(msg, sizeof(msg),
                "Different number of bookmarks in the two views (%zu vs %zu). "
                "Only the first %zu pairs will be used as sync points.",
                bm1.size(), bm2.size(), count);
            if (!confirmDialog("Sync Point Mismatch", msg, "Continue", "Cancel"))
                return;
        }
    }

    // Derive the blank-filler color BEFORE setCompareView consumes it. setStyles()
    // (called a few lines below) is what normally computes Settings.colors().blank
    // from the editor's STYLE_DEFAULT background — but it runs AFTER these
    // setCompareView() calls, so on the first compare of a session the filler
    // annotation gets painted with the still-zero blank color (black). On later
    // compares the value is already cached, hence "black first time, grey after".
    // Compute it up front here (identical derivation to setStyles) so the very
    // first compare is correct; setStyles() recomputes the same value below.
    {
        int bg = static_cast<int>(CallScintilla(MAIN_VIEW, SCI_STYLEGETBACK, STYLE_DEFAULT, 0));
        if (bg == 0) bg = 0xFFFFFF; // fallback to white if unavailable
        constexpr int colorShift = 20;
        int br = bg & 0xFF, bgc = (bg >> 8) & 0xFF, bb = (bg >> 16) & 0xFF;
        br  = (br  > colorShift) ? (br  - colorShift) & 0xFF : 0;
        bgc = (bgc > colorShift) ? (bgc - colorShift) & 0xFF : 0;
        bb  = (bb  > colorShift) ? (bb  - colorShift) & 0xFF : 0;
        Settings.colors().blank = br | (bgc << 8) | (bb << 16);
    }

    // Set up compare view styling
    setCompareView(view1, !Settings.HideMargin, Settings.colors().blank,
                   Settings.colors().caret_line_transparency);
    setCompareView(view2, !Settings.HideMargin, Settings.colors().blank,
                   Settings.colors().caret_line_transparency);

    // Apply marker definitions now (deferred from startup to avoid fold marker corruption)
    applyMarkerColors();

    // Apply current marker styles
    setStyles(Settings);

    // Run the comparison engine
    activeSummary.clear();
    CompareResult result = compareViews(options, "Comparing...", activeSummary);

    if (result == CompareResult::COMPARE_ERROR)
    {
        abandonCompare();
        showMessage("ComparePlus", "An error occurred during comparison.");
        return;
    }

    if (result == CompareResult::COMPARE_CANCELLED)
    {
        abandonCompare();
        return;
    }

    if (result == CompareResult::COMPARE_MATCH)
    {
        if (Settings.PromptToCloseOnMatch)
        {
            if (confirmDialog("Files Match",
                    "The two files are identical. Clear comparison?", "Clear", "Keep"))
            {
                abandonCompare();
                return;
            }
        }
        else
        {
            showMessage("ComparePlus", "The two files are identical.");
            abandonCompare();
            return;
        }
    }

    // Insert alignment blank annotations so diff blocks line up visually
    alignDiffs();

    // Hide lines outside selection range for selection compare
    if (selectionOnly)
    {
        hideLinesOutsideRange(view1, options.selections[view1].first, options.selections[view1].second);
        hideLinesOutsideRange(view2, options.selections[view2].first, options.selections[view2].second);
    }

    // Apply visual filters
    if (Settings.HideMatches)
        hideLines(view1, 0, true);  // hide unmarked = matches

    if (Settings.HideNewLines)
    {
        hideLines(view1, MARKER_MASK_NEW_LINE, false);
        hideLines(view2, MARKER_MASK_NEW_LINE, false);
    }

    if (Settings.HideChangedLines)
    {
        hideLines(view1, MARKER_MASK_CHANGED_LINE, false);
        hideLines(view2, MARKER_MASK_CHANGED_LINE, false);
    }

    if (Settings.HideMovedLines)
    {
        hideLines(view1, MARKER_MASK_MOVED_LINE, false);
        hideLines(view2, MARKER_MASK_MOVED_LINE, false);
    }

    compareMode = true;


    // Show status bar info
    if (Settings.StatusInfo == DIFFS_SUMMARY)
    {
        char statusBuf[256];
        snprintf(statusBuf, sizeof(statusBuf),
            "Diffs: %lld  Added: %lld  Removed: %lld  Changed: %lld  Moved: %lld",
            (long long)activeSummary.diffLines,
            (long long)activeSummary.added,
            (long long)activeSummary.removed,
            (long long)activeSummary.changed,
            (long long)activeSummary.moved);
        nppData._sendMessage(nppData._nppHandle, NPPM_SETSTATUSBAR, STATUSBAR_DOC_TYPE, (intptr_t)statusBuf);
    }

    // Navigate to first diff if enabled
    if (Settings.GotoFirstDiff)
        cmdFirstDiffBlock();

    // Hardening for a host v1.0.7 change: the host turns on
    // SCI_SETSCROLLWIDTHTRACKING for every editor. In compare mode the two panes
    // have very different, alignment-shifted line widths, so scrolling constantly
    // re-triggers Scintilla's scroll-range recompute (SetScrollBars -> Cocoa
    // SetScrollingSize -> SetVerticalScrollPos), which repositions the viewport
    // mid-scroll and snaps both panes to the top when the gesture ends. Turn width
    // tracking off on both compared views for the duration of the compare; the
    // saved state is restored in clearAllCompares().
    for (int v = MAIN_VIEW; v <= SUB_VIEW; ++v) {
        savedScrollWidthTracking[v] = (int)CallScintilla(v, SCI_GETSCROLLWIDTHTRACKING, 0, 0);
        CallScintilla(v, SCI_SETSCROLLWIDTHTRACKING, 0, 0);
    }

    // Step 3: Enable scroll sync AFTER compare and alignment are complete
    scrollSyncEnabled = true;   // plugin-driven (SCN_UPDATEUI); no host sync timer on Linux

    // Sync initial scroll positions
    intptr_t firstLine = getFirstVisibleLine(currentViewId);
    CallScintilla(getOtherViewId(currentViewId), SCI_SETFIRSTVISIBLELINE, firstLine, 0);

    // Show / refresh the Navigation Bar diff map (rebuilds on every (re)compare).
    if (Settings.ShowNavBar)
        NavBar::Show(navBarColors());

}


// =====================================================================
//  Clear compare
// =====================================================================

static void clearCompare(int view)
{
    clearWindow(view, true);
    setNormalView(view);
    unhideAllLines(view);
}


// The compare stopped before compare mode was entered (files match, engine
// error, user cancel), yet the views were already split and styled for it.
// clearAllCompares() and the Clear commands all bail out on !compareMode, so
// calling them here did nothing: the split, the compare margins and the
// scroll sync stayed behind, and Clear Active/All Compares could not remove
// them afterwards. Mark the compare active so the regular Clear path undoes
// all of it, exactly as if the user had chosen Clear.
static void abandonCompare()
{
    compareMode = true;
    cmdClearActiveCompare();
}


static void clearAllCompares()
{
    if (!compareMode)
        return;

    // The host routes CallScintilla(MAIN/SUB_VIEW) to the *currently active* tab
    // of each split view. If the user switched tabs after starting the compare,
    // clearing "the view" would scrub the now-active tab and leave the
    // originating tab still showing diff markers (issues #7/#9). Redirect each
    // view's Scintilla calls straight to the editor that was actually compared so
    // every clear lands on the right tab regardless of what is active now. nil
    // (a since-closed tab) safely falls back to the default routing.
    setScintillaRedirect(MAIN_VIEW, comparedScintillaView(MAIN_VIEW));
    setScintillaRedirect(SUB_VIEW,  comparedScintillaView(SUB_VIEW));

    clearCompare(MAIN_VIEW);
    clearCompare(SUB_VIEW);

    NavBar::Hide();

    // Restore scroll-width tracking disabled in doCompare (host-regression
    // hardening). Still redirected to the compared editors — that is where the
    // state was captured and turned off.
    for (int v = MAIN_VIEW; v <= SUB_VIEW; ++v) {
        if (savedScrollWidthTracking[v] >= 0) {
            CallScintilla(v, SCI_SETSCROLLWIDTHTRACKING, (uintptr_t)savedScrollWidthTracking[v], 0);
            savedScrollWidthTracking[v] = -1;
        }
    }

    // Done touching the compared editors — restore the host's default routing
    // before any further Scintilla use.
    setScintillaRedirect(MAIN_VIEW, nullptr);
    setScintillaRedirect(SUB_VIEW,  nullptr);

    compareMode = false;
    compareBuffIds[0] = -1;
    compareBuffIds[1] = -1;
    activeSummary.clear();
    recompareNeeded = false;

    nppData._sendMessage(nppData._nppHandle, NPPM_SETSTATUSBAR, STATUSBAR_DOC_TYPE, (intptr_t)"");
}


// =====================================================================
//  Navigation
// =====================================================================

// Jump to a diff line in both views: center, move caret, highlight in purple
static void jumpToDiffLine(int view, intptr_t line)
{
    int otherView = getOtherViewId(view);
    intptr_t otherLine = otherViewMatchingLine(view, line);
    if (otherLine < 0)
        otherLine = line; // fallback: same line number

    // Set caret line background to #dec9f8 (purple highlight) in both views,
    // visible even in the unfocused view.
    constexpr int purple = 0x60f8c9de; // #dec9f8 with ~37% alpha
    for (int v = 0; v < 2; ++v)
    {
        CallScintilla(v, SCI_SETELEMENTCOLOUR, SC_ELEMENT_CARET_LINE_BACK, purple);
        CallScintilla(v, SCI_SETCARETLINELAYER, SC_LAYER_UNDER_TEXT, 0);
        CallScintilla(v, SCI_SETCARETLINEVISIBLEALWAYS, 1, 0);
    }

    // Center and move caret in both views
    centerAt(view, line);
    CallScintilla(view, SCI_GOTOLINE, line, 0);

    centerAt(otherView, otherLine);
    CallScintilla(otherView, SCI_GOTOLINE, otherLine, 0);
}


static void navigateToDiff(bool forward, bool firstLast)
{
    if (!compareMode)
    {
        showMessage("ComparePlus", "No active comparison.");
        return;
    }

    int view = getCurrentViewId();
    intptr_t currentLine = getCurrentLine(view);
    intptr_t totalLines = getLinesCount(view);

    int searchMask = MARKER_MASK_LINE | MARKER_MASK_BLANK;

    if (firstLast)
    {
        if (forward)
        {
            // Last diff: search backward from end
            for (intptr_t line = totalLines - 1; line >= 0; --line)
            {
                if (isLineMarked(view, line, searchMask))
                {
                    intptr_t blockStart = line;
                    while (blockStart > 0 && isLineMarked(view, blockStart - 1, searchMask))
                        --blockStart;
                    jumpToDiffLine(view, blockStart);
                    return;
                }
            }
        }
        else
        {
            // First diff: search forward from start
            for (intptr_t line = 0; line < totalLines; ++line)
            {
                if (isLineMarked(view, line, searchMask))
                {
                    jumpToDiffLine(view, line);
                    return;
                }
            }
        }
    }
    else
    {
        if (forward)
        {
            // Skip current block
            intptr_t startLine = currentLine;
            while (startLine < totalLines && isLineMarked(view, startLine, searchMask))
                ++startLine;

            intptr_t nextDiff = CallScintilla(view, SCI_MARKERNEXT, startLine, physMask(searchMask));

            if (nextDiff < 0 && Settings.WrapAround)
                nextDiff = CallScintilla(view, SCI_MARKERNEXT, 0, physMask(searchMask));

            if (nextDiff >= 0)
                jumpToDiffLine(view, nextDiff);
        }
        else
        {
            intptr_t startLine = currentLine;

            while (startLine > 0 && isLineMarked(view, startLine, searchMask))
                --startLine;

            intptr_t prevDiff = CallScintilla(view, SCI_MARKERPREVIOUS, startLine, physMask(searchMask));

            if (prevDiff < 0 && Settings.WrapAround)
                prevDiff = CallScintilla(view, SCI_MARKERPREVIOUS, totalLines - 1, physMask(searchMask));

            if (prevDiff >= 0)
            {
                intptr_t blockStart = prevDiff;
                while (blockStart > 0 && isLineMarked(view, blockStart - 1, searchMask))
                    --blockStart;
                jumpToDiffLine(view, blockStart);
            }
        }
    }
}


static void navigateInChangedLine(bool forward)
{
    if (!compareMode)
    {
        showMessage("ComparePlus", "No active comparison.");
        return;
    }

    if (indicatorHighlight < 0)
        return;

    int view = getCurrentViewId();
    intptr_t currentPos = CallScintilla(view, SCI_GETCURRENTPOS, 0, 0);
    intptr_t docLen = CallScintilla(view, SCI_GETLENGTH, 0, 0);

    CallScintilla(view, SCI_SETINDICATORCURRENT, indicatorHighlight, 0);

    if (forward)
    {
        // Find next indicator range
        intptr_t endOfCurrent = CallScintilla(view, SCI_INDICATOREND, indicatorHighlight, currentPos);
        if (endOfCurrent <= currentPos || endOfCurrent >= docLen)
        {
            if (Settings.WrapAround)
                endOfCurrent = 0;
            else
                return;
        }

        intptr_t nextStart = CallScintilla(view, SCI_INDICATORSTART, indicatorHighlight, endOfCurrent);

        // Check if we are actually at an indicator
        int val = (int)CallScintilla(view, SCI_INDICATORVALUEAT, indicatorHighlight, endOfCurrent);
        if (val)
        {
            CallScintilla(view, SCI_GOTOPOS, endOfCurrent, 0);
        }
        else
        {
            // Search forward for the next indicator region
            intptr_t pos = endOfCurrent;
            while (pos < docLen)
            {
                int v = (int)CallScintilla(view, SCI_INDICATORVALUEAT, indicatorHighlight, pos);
                if (v)
                {
                    CallScintilla(view, SCI_GOTOPOS, pos, 0);
                    return;
                }
                pos = CallScintilla(view, SCI_INDICATOREND, indicatorHighlight, pos);
            }
            if (Settings.WrapAround)
            {
                pos = 0;
                while (pos < currentPos)
                {
                    int v = (int)CallScintilla(view, SCI_INDICATORVALUEAT, indicatorHighlight, pos);
                    if (v)
                    {
                        CallScintilla(view, SCI_GOTOPOS, pos, 0);
                        return;
                    }
                    pos = CallScintilla(view, SCI_INDICATOREND, indicatorHighlight, pos);
                }
            }
        }
    }
    else
    {
        // Previous indicator range
        intptr_t startOfCurrent = CallScintilla(view, SCI_INDICATORSTART, indicatorHighlight, currentPos);
        if (startOfCurrent >= currentPos || startOfCurrent <= 0)
        {
            if (Settings.WrapAround)
                startOfCurrent = docLen;
            else
                return;
        }

        // Go backward
        intptr_t pos = startOfCurrent - 1;
        while (pos >= 0)
        {
            int v = (int)CallScintilla(view, SCI_INDICATORVALUEAT, indicatorHighlight, pos);
            if (v)
            {
                intptr_t regionStart = CallScintilla(view, SCI_INDICATORSTART, indicatorHighlight, pos);
                CallScintilla(view, SCI_GOTOPOS, regionStart, 0);
                return;
            }
            intptr_t prevEnd = CallScintilla(view, SCI_INDICATORSTART, indicatorHighlight, pos);
            if (prevEnd >= pos)
                pos--;
            else
                pos = prevEnd - 1;
        }

        if (Settings.WrapAround)
        {
            pos = docLen - 1;
            while (pos > currentPos)
            {
                int v = (int)CallScintilla(view, SCI_INDICATORVALUEAT, indicatorHighlight, pos);
                if (v)
                {
                    intptr_t regionStart = CallScintilla(view, SCI_INDICATORSTART, indicatorHighlight, pos);
                    CallScintilla(view, SCI_GOTOPOS, regionStart, 0);
                    return;
                }
                intptr_t prevEnd = CallScintilla(view, SCI_INDICATORSTART, indicatorHighlight, pos);
                if (prevEnd >= pos)
                    pos--;
                else
                    pos = prevEnd - 1;
            }
        }
    }
}


// =====================================================================
//  Scroll sync
// =====================================================================

// First-visible-line / x-offset values WE programmatically set on each view
// during a sync. GTK delivers SCN_UPDATEUI asynchronously (at the next paint),
// long after syncScrollPositions() returned and cleared `syncingScroll` — so
// unlike Windows (synchronous SendMessage) the re-entrancy flag alone cannot
// stop the echo: sync A→B, B's UPDATEUI arrives later, sync B→A, A's arrives,
// … and because the alignment mapping is not inverse-consistent the two panes
// never converge — an infinite relayout storm that starves GTK layout (blank
// pane, "layout continuously requested" / "snapshot without allocation").
// handleUpdateUI recognizes and swallows the echo via these markers; the
// equality guards below additionally make a converged sync a no-op.
static intptr_t expectedSyncPos[2] = { -1, -1 };
static intptr_t expectedSyncX[2]   = { -1, -1 };

static void syncScrollPositions(int changedView)
{
    if (!compareMode || !scrollSyncEnabled || syncingScroll)
        return;

    syncingScroll = true;

    int otherView = getOtherViewId(changedView);
    intptr_t firstVisible = getFirstVisibleLine(changedView);

    // Target first-visible line for the other view (alignment-aware if we have
    // alignment info).
    intptr_t target = firstVisible;
    if (!activeSummary.alignmentInfo.empty())
    {
        intptr_t docLine = getDocLineFromVisible(changedView, firstVisible);
        intptr_t matchLine = otherViewMatchingLine(changedView, docLine);
        if (matchLine >= 0)
            target = getVisibleFromDocLine(otherView, matchLine);
    }

    // Only touch the other view when it actually needs to move — a redundant
    // SETFIRSTVISIBLELINE would still fire UPDATEUI machinery for nothing.
    if (getFirstVisibleLine(otherView) != target)
    {
        expectedSyncPos[otherView] = target;
        CallScintilla(otherView, SCI_SETFIRSTVISIBLELINE, target, 0);
    }

    // Also sync horizontal scroll (same guard).
    intptr_t xOffset = CallScintilla(changedView, SCI_GETXOFFSET, 0, 0);
    if (CallScintilla(otherView, SCI_GETXOFFSET, 0, 0) != xOffset)
    {
        expectedSyncX[otherView] = xOffset;
        CallScintilla(otherView, SCI_SETXOFFSET, xOffset, 0);
    }

    syncingScroll = false;
}


// =====================================================================
//  Diff since last save
// =====================================================================

static void doDiffSinceLastSave()
{

    int view = getCurrentViewId();
    intptr_t buffId = getCurrentBuffId();
    std::string filePath = getFilePath(buffId);

    if (filePath.empty())
    {
        showMessage("ComparePlus", "The current file has not been saved yet.");
        return;
    }

    // Read the saved file content (raw bytes; the diff is byte/line based).
    gchar* fileData = nullptr;
    gsize  fileLen  = 0;
    if (!g_file_get_contents(filePath.c_str(), &fileData, &fileLen, nullptr))
    {
        showMessage("ComparePlus", "Cannot read the saved file.");
        return;
    }
    std::string savedStr(fileData, fileLen);
    g_free(fileData);

    // Get the current editor content
    intptr_t docLen = CallScintilla(view, SCI_GETLENGTH, 0, 0);
    std::vector<char> currentBuf(docLen + 1);
    CallScintilla(view, SCI_GETTEXT, docLen + 1, (intptr_t)currentBuf.data());
    std::string currentContent(currentBuf.data());

    if (currentContent == savedStr)
    {
        showMessage("ComparePlus", "No changes since last save.");
        return;
    }

    // Split both into lines
    auto splitLines = [](const std::string& text) -> std::vector<std::string> {
        std::vector<std::string> lines;
        std::istringstream stream(text);
        std::string line;
        while (std::getline(stream, line))
        {
            // Remove \r if present
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            lines.push_back(line);
        }
        return lines;
    };

    std::vector<std::string> savedLines  = splitLines(savedStr);
    std::vector<std::string> currentLines = splitLines(currentContent);

    // Compute hashes for faster comparison
    std::vector<uint64_t> savedHashes(savedLines.size());
    std::vector<uint64_t> currentHashes(currentLines.size());

    auto hashString = [](const std::string& s) -> uint64_t {
        uint64_t h = 14695981039346656037ULL;
        for (char c : s)
        {
            h ^= (uint64_t)(unsigned char)c;
            h *= 1099511628211ULL;
        }
        return h;
    };

    for (size_t i = 0; i < savedLines.size(); ++i)
        savedHashes[i] = hashString(savedLines[i]);
    for (size_t i = 0; i < currentLines.size(); ++i)
        currentHashes[i] = hashString(currentLines[i]);

    // Run diff
    DiffCalc<uint64_t> dc(savedHashes, currentHashes);
    auto diffs = dc(true, true, true);

    if (diffs.empty())
    {
        showMessage("ComparePlus", "No differences found (hash collision check passed).");
        return;
    }

    // Ensure marker definitions are applied before using them
    applyMarkerColors();

    // Clear any previous compare markers
    clearWindow(view, true);

    // Apply markers to current view only (self-diff mode)
    for (const auto& d : diffs)
    {
        if (d.type == diff_type::DIFF_IN_1)
        {
            // Lines removed from saved version (not present in current)
            // Mark the insertion point
            intptr_t line = d.off;
            if (line >= getLinesCount(view))
                line = getLinesCount(view) - 1;
            if (line >= 0)
                CallScintilla(view, SCI_MARKERADDSET, line, physMask((1 << MARKER_REMOVED_LINE) |
                                                                     (1 << MARKER_REMOVED_SYMBOL)));
        }
        else if (d.type == diff_type::DIFF_IN_2)
        {
            // Lines added in current version
            for (intptr_t i = 0; i < d.len; ++i)
            {
                intptr_t line = d.off + i;
                if (line < getLinesCount(view))
                {
                    CallScintilla(view, SCI_MARKERADDSET, line,
                        physMask((1 << MARKER_ADDED_LINE) |
                                 (1 << MARKER_ADDED_SYMBOL)));
                }
            }
        }
    }

    // Set the view to compare mode styling
    setCompareView(view, !Settings.HideMargin, Settings.colors().blank,
                   Settings.colors().caret_line_transparency);

}


// =====================================================================
//  Compare to clipboard
// =====================================================================

static void doCompareToClipboard()
{

    int view = getCurrentViewId();

    // Get clipboard content (GDK clipboard read is async — pump a nested loop).
    std::string clipContent = cpClipboardReadText();
    if (clipContent.empty())
    {
        showMessage("ComparePlus", "The clipboard is empty.");
        return;
    }

    // Get current selection or entire document
    std::string editorContent;
    bool hasSelection = isSelection(view);

    if (hasSelection)
    {
        auto sel = getSelection(view);
        intptr_t selLen = sel.second - sel.first;
        if (selLen > 0)
        {
            auto text = getText(view, sel.first, sel.second);
            editorContent.assign(text.begin(), text.end());
        }
    }
    else
    {
        intptr_t docLen = CallScintilla(view, SCI_GETLENGTH, 0, 0);
        std::vector<char> buf(docLen + 1);
        CallScintilla(view, SCI_GETTEXT, docLen + 1, (intptr_t)buf.data());
        editorContent.assign(buf.data());
    }

    if (editorContent == clipContent)
    {
        showMessage("ComparePlus", "Content matches the clipboard exactly.");
        return;
    }

    // Split into lines and compare using diff
    auto splitLines = [](const std::string& text) -> std::vector<std::string> {
        std::vector<std::string> lines;
        std::istringstream stream(text);
        std::string line;
        while (std::getline(stream, line))
        {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            lines.push_back(line);
        }
        return lines;
    };

    auto editorLines = splitLines(editorContent);
    auto clipLines   = splitLines(clipContent);

    auto hashString = [](const std::string& s) -> uint64_t {
        uint64_t h = 14695981039346656037ULL;
        for (char c : s)
        {
            h ^= (uint64_t)(unsigned char)c;
            h *= 1099511628211ULL;
        }
        return h;
    };

    std::vector<uint64_t> editorHashes(editorLines.size());
    std::vector<uint64_t> clipHashes(clipLines.size());

    for (size_t i = 0; i < editorLines.size(); ++i)
        editorHashes[i] = hashString(editorLines[i]);
    for (size_t i = 0; i < clipLines.size(); ++i)
        clipHashes[i] = hashString(clipLines[i]);

    DiffCalc<uint64_t> dc(editorHashes, clipHashes);
    auto diffs = dc(true, true, true);

    // Build summary message
    intptr_t added = 0, removed = 0, changed = 0;
    for (size_t i = 0; i < diffs.size(); ++i)
    {
        if (diffs[i].type == diff_type::DIFF_IN_1)
        {
            if (i + 1 < diffs.size() && diffs[i + 1].type == diff_type::DIFF_IN_2)
            {
                changed += std::min(diffs[i].len, diffs[i + 1].len);
                ++i;
            }
            else
            {
                removed += diffs[i].len;
            }
        }
        else if (diffs[i].type == diff_type::DIFF_IN_2)
        {
            added += diffs[i].len;
        }
    }

    // Ensure marker definitions are applied before using them
    applyMarkerColors();

    // Mark lines in editor
    clearWindow(view, true);

    intptr_t baseLineOffset = 0;
    if (hasSelection)
    {
        auto sel = getSelection(view);
        baseLineOffset = CallScintilla(view, SCI_LINEFROMPOSITION, sel.first, 0);
    }

    for (const auto& d : diffs)
    {
        if (d.type == diff_type::DIFF_IN_1)
        {
            // Lines in editor not in clipboard (will show as "removed from clipboard perspective")
            for (intptr_t i = 0; i < d.len; ++i)
            {
                intptr_t line = baseLineOffset + d.off + i;
                if (line < getLinesCount(view))
                {
                    CallScintilla(view, SCI_MARKERADDSET, line,
                        physMask((1 << MARKER_REMOVED_LINE) |
                                 (1 << MARKER_REMOVED_SYMBOL)));
                }
            }
        }
        else if (d.type == diff_type::DIFF_IN_2)
        {
            // Lines in clipboard not in editor (show at insertion point)
            intptr_t line = baseLineOffset + d.off;
            if (line >= getLinesCount(view))
                line = getLinesCount(view) - 1;
            if (line >= 0)
            {
                CallScintilla(view, SCI_MARKERADDSET, line,
                    physMask((1 << MARKER_ADDED_LINE) |
                             (1 << MARKER_ADDED_SYMBOL)));
            }
        }
    }

    setCompareView(view, !Settings.HideMargin, Settings.colors().blank,
                   Settings.colors().caret_line_transparency);

    {
        char msg[256];
        snprintf(msg, sizeof(msg),
            "Comparison with Clipboard:\n\n"
            "Changed lines: %lld\n"
            "Lines only in file: %lld\n"
            "Lines only in clipboard: %lld",
            (long long)changed, (long long)removed, (long long)added);
        showMessage("ComparePlus", msg);
    }
}


// =====================================================================
//  Menu command callbacks
// =====================================================================



static void cmdCompare()
{
    doCompare(false, false);
}


static void cmdCompareSelections()
{
    // The active tab has a selection. Capture LINE NUMBERS before the move.
    int view = getCurrentViewId();

    if (!isSelection(view))
    {
        showMessage("ComparePlus", "Please select text in both files to compare selections.");
        return;
    }

    // Capture active tab's selection as line numbers (this tab will become SUB_VIEW)
    auto movedSel = getSelectionLines(view);

    // Move active tab to split view
    cpHostMoveToOtherVerticalView();

    // Now the other file is active in MAIN_VIEW. Check it has a selection.
    if (!isSelection(MAIN_VIEW))
    {
        showMessage("ComparePlus", "Please select text in both files to compare selections.");
        cpHostResetView();
        return;
    }

    // Capture the remaining tab's selection (now in MAIN_VIEW)
    auto mainSel = getSelectionLines(MAIN_VIEW);

    // Store pre-captured selections so doCompare uses them instead of re-reading
    savedSelectionMain = mainSel;
    savedSelectionSub  = movedSel;

    // Run compare in selection mode — skip the move (already done above)
    // Sync scrolling is enabled by doCompare after alignment completes
    doCompare(true, false, true);

    // Clear saved selections
    savedSelectionMain = {-1, -1};
    savedSelectionSub  = {-1, -1};
}


static void cmdFindUniqueLines()
{
    doCompare(false, true);
}


static void cmdFindUniqueLinesInSel()
{
    int view = getCurrentViewId();
    int otherView = getOtherViewId(view);

    if (!isSelection(view) || !isSelection(otherView))
    {
        showMessage("ComparePlus", "Please select text in both views to find unique lines.");
        return;
    }
    doCompare(true, true);
}


static void cmdDiffSinceLastSave()
{
    doDiffSinceLastSave();
}


static void cmdCompareToClipboard()
{
    doCompareToClipboard();
}


static void cmdSVNDiff()
{
    showMessage("ComparePlus", "SVN Diff is not yet available in the macOS version.");
}


static void cmdGitDiff()
{
    showMessage("ComparePlus", "Git Diff is not yet available in the macOS version.");
}


static void cmdClearActiveCompare()
{
    if (!compareMode)
        return;

    // Step 1: Clear all compare markers and annotations
    clearAllCompares();

    // Step 2: Turn off scroll sync explicitly (before reset collapses the split)
    scrollSyncEnabled = false;

    // Step 3: Reset View — moves all secondary tabs back, collapses split
    cpHostResetView();
}


static void cmdClearAllCompares()
{
    cmdClearActiveCompare();
}


static void cmdPrevDiffBlock()
{
    navigateToDiff(false, false);
}


static void cmdNextDiffBlock()
{
    navigateToDiff(true, false);
}


static void cmdFirstDiffBlock()
{
    navigateToDiff(false, true);
}


static void cmdLastDiffBlock()
{
    navigateToDiff(true, true);
}


static void cmdPrevDiffInChangedLine()
{
    navigateInChangedLine(false);
}


static void cmdNextDiffInChangedLine()
{
    navigateInChangedLine(true);
}


static void cmdActiveCompareSummary()
{
    if (!compareMode)
    {
        showMessage("ComparePlus", "No active comparison.");
        return;
    }

    char summary[384];
    snprintf(summary, sizeof(summary),
        "Total diff lines: %lld\n"
        "Added: %lld\n"
        "Removed: %lld\n"
        "Changed: %lld\n"
        "Moved: %lld\n"
        "Matching: %lld",
        (long long)activeSummary.diffLines,
        (long long)activeSummary.added,
        (long long)activeSummary.removed,
        (long long)activeSummary.changed,
        (long long)activeSummary.moved,
        (long long)activeSummary.match);

    showMessage("Active Compare Summary", summary);
}


static void cmdCopyVisibleLines()
{

    if (!compareMode)
    {
        showMessage("ComparePlus", "No active comparison.");
        return;
    }

    int view = getCurrentViewId();
    std::vector<intptr_t> visibleLines = getVisibleLines(view);

    std::string result;
    for (intptr_t line : visibleLines)
    {
        auto text = getLineText(view, line, true);
        result.append(text.begin(), text.end());
    }

    cpClipboardSetText(result);

}


static void cmdDeleteVisibleLines()
{
    if (!compareMode)
    {
        showMessage("ComparePlus", "No active comparison.");
        return;
    }

    int view = getCurrentViewId();
    std::vector<intptr_t> visibleLines = getVisibleLines(view);

    if (visibleLines.empty())
        return;

    ScopedViewUndoAction undoAction(view);

    // Delete from bottom to top to preserve line numbers
    for (auto it = visibleLines.rbegin(); it != visibleLines.rend(); ++it)
    {
        intptr_t line = *it;
        if (line < getLinesCount(view))
            deleteLine(view, line);
    }
}


static void cmdBookmarkVisibleLines()
{
    if (!compareMode)
    {
        showMessage("ComparePlus", "No active comparison.");
        return;
    }

    int view = getCurrentViewId();
    int markMask = MARKER_MASK_LINE;
    bookmarkMarkedLines(view, markMask);
}


static void cmdCompareOptions()
{
    showCompareOptionsDialog();
}


static void cmdBookmarksAsSyncPoints()
{
    bookmarksAsSyncPoints = !bookmarksAsSyncPoints;
    Settings.BookmarksAsSync = bookmarksAsSyncPoints;
    Settings.markAsDirty();
    updateMenuChecks();
}


static void cmdDiffsVisualFilters()
{
    showDiffsVisualFiltersDialog();
}


static void cmdNavigationBar()
{
    navBarVisible = !navBarVisible;
    Settings.ShowNavBar = navBarVisible;
    Settings.markAsDirty();

    if (navBarVisible)
    {
        // Only meaningful during an active compare (two aligned views).
        if (compareMode)
            NavBar::Show(navBarColors());
    }
    else
    {
        NavBar::Hide();
    }

    updateMenuChecks();
}


static void cmdAutoRecompare()
{
    autoRecompareEnabled = !autoRecompareEnabled;
    Settings.RecompareOnChange = autoRecompareEnabled;
    Settings.markAsDirty();
    updateMenuChecks();
}


static void cmdSettings()
{
    showSettingsDialog();
}


static void cmdHelpAbout()
{
    showAboutDialog();
}


// =====================================================================
//  Menu check state management
// =====================================================================

static void updateMenuChecks()
{
    // Menu item indices for checkmark items
    //   28 = Use Bookmarks as Manual Sync Points   (real item)
    //   31 = Navigation Bar                        (currently a SEPARATOR)
    //   32 = Auto Re-Compare on Change             (currently a SEPARATOR)
    //
    // Indices 31 and 32 are MAKE_SEPARATOR placeholders right now because
    // the Navigation Bar and Auto Re-Compare features are hidden until
    // they land. When they become real menu items again, the calls below
    // will start sending again automatically thanks to the _pFunc guard.
    //
    // Never call NPPM_SETMENUITEMCHECK with a separator slot's _cmdID —
    // the host doesn't allocate cmdIDs to separators (they stay at 0),
    // and on the host side findMenuItemWithTag:0 would previously walk
    // the entire plugins menu and match the first NSMenuItem with the
    // default-zero tag (typically "MIME Tools"), causing a spurious
    // checkmark to appear on an unrelated static submenu.
    auto setCheck = [&](int idx, bool checked) {
        if (idx < 0 || idx >= NB_MENU_COMMANDS) return;
        if (!funcItem[idx]._pFunc) return;     // separator — no cmdID allocated
        if (funcItem[idx]._cmdID == 0) return; // defensive: unallocated slot
        nppData._sendMessage(nppData._nppHandle, NPPM_SETMENUITEMCHECK,
                             (uintptr_t)funcItem[idx]._cmdID,
                             checked ? 1 : 0);
    };

    setCheck(28, bookmarksAsSyncPoints);
    setCheck(31, navBarVisible);
    setCheck(32, autoRecompareEnabled);
}




// =====================================================================
//  Notification handling
// =====================================================================

static void handleReady()
{
    pluginReady = true;

    // Linux subscribes to SCN_UPDATEUI (the WINDOWS model): the plugin drives
    // scroll sync between the compared panes itself via handleUpdateUI →
    // syncScrollPositions. (macOS opted OUT because its host had a 60 Hz timer
    // sync; this host has no compare-time sync timer, so the plugin owns it —
    // exactly like the Windows original.) SCN_PAINTED is not wanted. The Linux
    // host already defaults UPDATEUI on; this makes the intent explicit and
    // also turns PAINTED off.
    nppData._sendMessage(nppData._nppHandle,
                         NPPM_SETPLUGINSUBSCRIPTIONS,
                         NPPPLUGIN_WANTS_UPDATEUI,   // wParam: UPDATEUI on, PAINTED off
                         (intptr_t)PLUGIN_NAME);     // lParam: module name (getName())

    // Load settings
    Settings.load();

    // Set up initial state from settings
    autoRecompareEnabled = Settings.RecompareOnChange;
    bookmarksAsSyncPoints = Settings.BookmarksAsSync;
    navBarVisible = Settings.ShowNavBar;

    // Select color scheme
    if (isDarkModeNPP())
        Settings.useDarkColors();
    else
        Settings.useLightColors();
    lastDarkMode = isDarkModeNPP();

    // Set up markers
    setupMarkers();

    // Update menu checkmarks
    updateMenuChecks();
}


static void registerToolbarIcon(int funcIdx, const char *iconFile)
{
    // The Linux host takes lParam as a FULL path to the PNG (it g_file_tests
    // the string literally and loads a "<stem>_dark.png" sibling in dark mode —
    // it does NOT resolve bare names against the plugin dir). Build
    // <NPPM_GETPLUGINHOMEPATH>/ComparePlus/<iconFile>.
    static std::string pluginDir;
    if (pluginDir.empty())
    {
        char buf[2048] = { 0 };
        if (nppData._sendMessage(nppData._nppHandle, NPPM_GETPLUGINHOMEPATH,
                                 sizeof(buf), (intptr_t)buf) && buf[0])
            pluginDir = std::string(buf) + "/ComparePlus/";
    }

    const std::string iconPath = pluginDir + iconFile;
    nppData._sendMessage(nppData._nppHandle,
                         NPPM_ADDTOOLBARICON_FORDARKMODE,
                         (uintptr_t)funcItem[funcIdx]._cmdID,
                         (intptr_t)iconPath.c_str());   // host strdups the path
}

static void handleToolbarModification()
{
    if (Settings.EnableToolbar) {
        if (Settings.CompareTB)       registerToolbarIcon(1,  "Compare.png");         // Compare
        if (Settings.CompareSelTB)    registerToolbarIcon(2,  "CompareLines.png");    // Compare Selections
        if (Settings.ClearCompareTB)  registerToolbarIcon(11, "ClearCompare.png");    // Clear Active
        if (Settings.NavigationTB) {
            registerToolbarIcon(14, "Previous.png");   // Previous Diff
            registerToolbarIcon(15, "Next.png");       // Next Diff
            registerToolbarIcon(16, "First.png");      // First Diff
            registerToolbarIcon(17, "Last.png");       // Last Diff
        }
        if (Settings.DiffsFilterTB)   registerToolbarIcon(29, "DiffsFilters.png");   // Visual Filters
        if (Settings.NavBarTB)        registerToolbarIcon(31, "NavBar.png");        // Navigation Bar
    }
}


static void handleShutdown()
{
    NavBar::Shutdown();
    Settings.save();
    pluginReady = false;
}


static void handleBufferActivated(intptr_t buffId)
{
    if (!pluginReady)
        return;

    // If we are in compare mode, check if the activated buffer is part of the compare
    if (compareMode)
    {
        // Sync scroll when switching between paired buffers
        if (buffId == compareBuffIds[MAIN_VIEW] || buffId == compareBuffIds[SUB_VIEW])
        {
            int view = getCurrentViewId();
            syncScrollPositions(view);
        }
    }
}


static void handleFileBeforeClose(intptr_t buffId)
{
    if (!compareMode)
        return;

    // If one of the compared files is closing, clear the compare
    if (buffId == compareBuffIds[MAIN_VIEW] || buffId == compareBuffIds[SUB_VIEW])
    {
        clearAllCompares();
    }
}


static void handleFileSaved(intptr_t buffId)
{
    if (!compareMode || !autoRecompareEnabled)
        return;

    // If the saved file is part of the active compare, trigger recompare
    if (buffId == compareBuffIds[MAIN_VIEW] || buffId == compareBuffIds[SUB_VIEW])
    {
        recompareNeeded = true;
    }
}


static void handleUpdateUI(NppHandle viewHandle, int updated)
{
    if (!compareMode || !scrollSyncEnabled)
        return;

    // Only scroll changes participate in sync — caret moves, content and
    // styling updates also fire SCN_UPDATEUI (the Windows original filters
    // exactly the same way).
    if (!(updated & (SC_UPDATE_V_SCROLL | SC_UPDATE_H_SCROLL)))
        return;

    int view = getViewIdSafe(viewHandle);
    if (view < 0)
        return;

    // Swallow the echo of our own programmatic scroll on this view.
    bool echo = false;
    if (expectedSyncPos[view] >= 0 &&
        getFirstVisibleLine(view) == expectedSyncPos[view])
    {
        expectedSyncPos[view] = -1;
        echo = true;
    }
    if (expectedSyncX[view] >= 0 &&
        CallScintilla(view, SCI_GETXOFFSET, 0, 0) == expectedSyncX[view])
    {
        expectedSyncX[view] = -1;
        echo = true;
    }
    if (echo)
        return;

    syncScrollPositions(view);
}


static void handleModified(NppHandle viewHandle, int modificationType)
{
    if (!compareMode || !autoRecompareEnabled)
        return;

    // Only real text edits should schedule a recompare. Re-applying editor
    // settings (e.g. changing a Preference) fires SCN_MODIFIED with style/marker
    // flags only; recompiling on those is wrong and — while the Preferences
    // window is frontmost — surfaces a spurious "2 open files" dialog.
    if (!(modificationType & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT)))
        return;

    int view = getViewIdSafe(viewHandle);
    if (view < 0)
        return;

    // Defer recompare to avoid doing it on every keystroke
    recompareNeeded = true;
}


static void handleDarkModeChanged()
{
    if (isDarkModeNPP())
        Settings.useDarkColors();
    else
        Settings.useLightColors();

    // Re-applying marker definitions is only needed/safe during an active
    // compare (outside compare it can disturb the fold markers, which is why
    // applyMarkerColors is normally deferred to compare time).
    if (compareMode)
    {
        applyMarkerColors();
        setStyles(Settings);
    }

    // Re-render the NavBar with the new theme colors.
    if (NavBar::IsVisible())
        NavBar::Refresh(navBarColors());
}


// =====================================================================
//  Auto-recompare timer (invoked periodically via dispatch)
// =====================================================================

static gboolean recompareTick(gpointer)
{
    if (!pluginReady)
        return G_SOURCE_REMOVE;   // shutdown — stop the timer

    // NPPN_DARKMODECHANGED IS fired by the Linux host, so a poll isn't strictly
    // needed — kept as a cheap safety net for appearance flips that might
    // arrive without the notification.
    bool dm = isDarkModeNPP();
    if (dm != lastDarkMode)
    {
        lastDarkMode = dm;
        handleDarkModeChanged();
    }

    if (recompareNeeded && compareMode && autoRecompareEnabled && pluginReady)
    {
        recompareNeeded = false;

        intptr_t savedBuffs[2] = { compareBuffIds[0], compareBuffIds[1] };
        clearAllCompares();
        if (savedBuffs[0] >= 0)
            activateBufferID(savedBuffs[0]);
        if (savedBuffs[1] >= 0)
            activateBufferID(savedBuffs[1]);
        // skipSetup: the split already exists; skip the 2-open-files check and
        // the move-to-other-view toggle.
        doCompare(false, false, /*skipSetup=*/true);
    }

    return G_SOURCE_CONTINUE;
}

static void scheduleRecompareCheck()
{
    static guint s_timer = 0;
    if (s_timer == 0)
        s_timer = g_timeout_add(500, recompareTick, nullptr);
}


// =====================================================================
//  Required plugin exports
// =====================================================================

extern "C" NPP_EXPORT void setInfo(LinuxHostNppData data)
{
    // The host hands us its NppData (real GtkWidget handles + hostMsg). Prime
    // the view bridge with it, then store OUR macOS-shaped NppData: opaque
    // sentinel handles + the routing cpSendMessage. From here the whole plugin
    // (and the diff engine) talks the macOS SDK, resolved to live tabs by the
    // bridge — no host changes.
    cpBridgeInit(&data);
    nppData._nppHandle             = kHandleNpp;
    nppData._scintillaMainHandle   = kHandleScintillaMain;
    nppData._scintillaSecondHandle = kHandleScintillaSub;
    nppData._sendMessage           = cpSendMessage;

    // Build the FuncItem array
    int idx = 0;

    // Helper macro for menu items
    #define MAKE_ITEM(name, func, shortcut, check) do { \
        strlcpy(funcItem[idx]._itemName, name, NPP_MENU_ITEM_SIZE); \
        funcItem[idx]._pFunc = func; \
        funcItem[idx]._init2Check = check; \
        idx++; \
    } while(0)

    #define MAKE_SEPARATOR() do { \
        strlcpy(funcItem[idx]._itemName, "-", NPP_MENU_ITEM_SIZE); \
        funcItem[idx]._pFunc = nullptr; \
        funcItem[idx]._init2Check = false; \
        idx++; \
    } while(0)

    // 0: (placeholder — keeps toolbar button indices stable)
    MAKE_SEPARATOR();
    // 1: Compare
    MAKE_ITEM("Compare", cmdCompare, &skCompare, false);
    // 2: Compare Selections
    MAKE_ITEM("Compare Selections", cmdCompareSelections, &skCompareSel, false);
    // --- Hidden for now (uncomment to re-enable) ---
    // 3: Find Unique Lines
    MAKE_SEPARATOR(); // was: MAKE_ITEM("Find Unique Lines", cmdFindUniqueLines, &skFindUnique, false);
    // 4: Find Unique Lines in Selections
    MAKE_SEPARATOR(); // was: MAKE_ITEM("Find Unique Lines in Selections", cmdFindUniqueLinesInSel, &skFindUniqueSel, false);
    // 5: separator
    MAKE_SEPARATOR();
    // 6: Diff since last Save
    MAKE_SEPARATOR(); // was: MAKE_ITEM("Diff since last Save", cmdDiffSinceLastSave, &skDiffSinceSave, false);
    // 7: Compare to Clipboard
    MAKE_SEPARATOR(); // was: MAKE_ITEM("Compare file/selection to Clipboard", cmdCompareToClipboard, &skCompareClip, false);
    // 8: SVN Diff
    MAKE_SEPARATOR(); // was: MAKE_ITEM("SVN Diff", cmdSVNDiff, &skSVNDiff, false);
    // 9: Git Diff
    MAKE_SEPARATOR(); // was: MAKE_ITEM("Git Diff", cmdGitDiff, &skGitDiff, false);
    // 10: separator
    MAKE_SEPARATOR();
    // --- End hidden ---
    // 11: Clear Active Compare
    MAKE_ITEM("Clear Active Compare", cmdClearActiveCompare, &skClearActive, false);
    // 12: Clear All Compares
    MAKE_ITEM("Clear All Compares", cmdClearAllCompares, nullptr, false);
    // 13: separator
    MAKE_SEPARATOR();
    // 14: Previous Diff Block
    MAKE_ITEM("Previous Diff Block", cmdPrevDiffBlock, &skPrevDiff, false);
    // 15: Next Diff Block
    MAKE_ITEM("Next Diff Block", cmdNextDiffBlock, &skNextDiff, false);
    // 16: First Diff Block
    MAKE_ITEM("First Diff Block", cmdFirstDiffBlock, &skFirstDiff, false);
    // 17: Last Diff Block
    MAKE_ITEM("Last Diff Block", cmdLastDiffBlock, &skLastDiff, false);
    // 18: Previous Diff in Changed Line
    MAKE_ITEM("Previous Diff in Changed Line", cmdPrevDiffInChangedLine, &skPrevChangedLine, false);
    // 19: Next Diff in Changed Line
    MAKE_ITEM("Next Diff in Changed Line", cmdNextDiffInChangedLine, &skNextChangedLine, false);
    // 20: separator
    MAKE_SEPARATOR();
    // 21: Active Compare Summary
    MAKE_ITEM("Active Compare Summary", cmdActiveCompareSummary, nullptr, false);
    // 22: separator
    MAKE_SEPARATOR();
    // 23: Copy all/selected visible lines
    MAKE_ITEM("Copy Visible Lines", cmdCopyVisibleLines, nullptr, false);
    // 24: Delete all/selected visible lines
    MAKE_ITEM("Delete Visible Lines", cmdDeleteVisibleLines, nullptr, false);
    // 25: Bookmark all/selected visible lines
    MAKE_ITEM("Bookmark Visible Lines", cmdBookmarkVisibleLines, nullptr, false);
    // 26: separator
    MAKE_SEPARATOR();
    // 27: Compare Options
    MAKE_ITEM("Compare Options...", cmdCompareOptions, nullptr, false);
    // 28: Use Bookmarks as Manual Sync Points
    MAKE_ITEM("Use Bookmarks as Manual Sync Points", cmdBookmarksAsSyncPoints, nullptr, false);
    // 29: Diffs Visual Filters
    MAKE_ITEM("Diffs Visual Filters...", cmdDiffsVisualFilters, nullptr, false);
    // 30: separator
    MAKE_SEPARATOR();
    // 31: Navigation Bar
    MAKE_ITEM("Navigation Bar", cmdNavigationBar, nullptr, false);
    // 32: Auto Re-Compare on Change (hidden for now — uncomment to re-enable)
    MAKE_SEPARATOR(); // was: MAKE_ITEM("Auto Re-Compare on Change", cmdAutoRecompare, nullptr, false);
    // 33: separator
    MAKE_SEPARATOR();
    // 34: Settings
    MAKE_ITEM("Settings...", cmdSettings, nullptr, false);
    // 35: separator
    MAKE_SEPARATOR();
    // 36: Help / About
    MAKE_ITEM("Help / About...", cmdHelpAbout, nullptr, false);

    #undef MAKE_ITEM
    #undef MAKE_SEPARATOR

    assert(idx == NB_MENU_COMMANDS);
}


extern "C" NPP_EXPORT const char* getName()
{
    return PLUGIN_NAME;
}


extern "C" NPP_EXPORT FuncItem* getFuncsArray(int* nbF)
{
    *nbF = NB_MENU_COMMANDS;
    return funcItem;
}


extern "C" NPP_EXPORT void beNotified(SCNotification* notifyCode)
{
    if (!notifyCode)
        return;

    unsigned int code = notifyCode->nmhdr.code;
    NppHandle hwndFrom = (NppHandle)(uintptr_t)notifyCode->nmhdr.hwndFrom;

    switch (code)
    {
        case NPPN_READY:
            handleReady();
            // Start the recompare check timer
            scheduleRecompareCheck();
            break;

        case NPPN_TBMODIFICATION:
            handleToolbarModification();
            break;

        case NPPN_SHUTDOWN:
            handleShutdown();
            break;

        case NPPN_BUFFERACTIVATED:
        {
            intptr_t buffId = (intptr_t)notifyCode->nmhdr.idFrom;
            handleBufferActivated(buffId);
            break;
        }

        case NPPN_FILEBEFORECLOSE:
        {
            intptr_t buffId = (intptr_t)notifyCode->nmhdr.idFrom;
            handleFileBeforeClose(buffId);
            break;
        }

        case NPPN_FILESAVED:
        {
            intptr_t buffId = (intptr_t)notifyCode->nmhdr.idFrom;
            handleFileSaved(buffId);
            break;
        }

        case NPPN_DARKMODECHANGED:
            handleDarkModeChanged();
            break;

        case SCN_UPDATEUI:
            handleUpdateUI(hwndFrom, (int)notifyCode->updated);
            break;

        case SCN_MODIFIED:
            handleModified(hwndFrom, (int)notifyCode->modificationType);
            break;

        default:
            break;
    }
}


extern "C" NPP_EXPORT intptr_t messageProc(uint32_t msg, uintptr_t wParam, intptr_t lParam)
{
    // Handle inter-plugin messages if needed
    return 1;
}


extern "C" NPP_EXPORT int isUnicode()
{
    return 1;
}


// =====================================================================
//  GTK host-integration helpers (replace the macOS Cocoa versions)
// =====================================================================

// Transient parent for dialogs — the host toplevel window.
GtkWindow* cpParentWindow()
{
    GtkWidget* w = (GtkWidget*)cpHostWindow();   // the REAL window, not the sentinel
    return (w && GTK_IS_WINDOW(w)) ? GTK_WINDOW(w) : nullptr;
}

// On this host a document keeps its ScintillaView for life (single-view model),
// so compareBuffIds already pins the compared editors — nothing to snapshot.
static void captureComparedEditors()
{
}

// The ScintillaView widget that owns the compared buffer for `view`, or NULL if
// that buffer was since closed (then callers fall back to default routing —
// harmless, a closed tab has nothing to clear). Mirrors the macOS crash-safe
// resolution (pointer matched against the live editor set before use).
static void* comparedScintillaView(int view)
{
    if (view != MAIN_VIEW && view != SUB_VIEW)
        return nullptr;
    intptr_t buffId = compareBuffIds[view];
    if (buffId < 0)
        return nullptr;
    return cpBufferSci(buffId);
}

// ── clipboard (GDK; the read is async so pump a nested loop) ────────────────
static std::string cpClipboardReadText()
{
    GtkWidget* w = (GtkWidget*)cpHostWindow();
    GdkClipboard* cb = w ? gtk_widget_get_clipboard(w)
                         : gdk_display_get_clipboard(gdk_display_get_default());
    struct Ctx { std::string text; GMainLoop* loop; } ctx { "", g_main_loop_new(nullptr, FALSE) };
    gdk_clipboard_read_text_async(cb, nullptr,
        +[](GObject* src, GAsyncResult* res, gpointer u) {
            Ctx* c = (Ctx*)u;
            char* t = gdk_clipboard_read_text_finish(GDK_CLIPBOARD(src), res, nullptr);
            if (t) { c->text = t; g_free(t); }
            if (g_main_loop_is_running(c->loop)) g_main_loop_quit(c->loop);
        }, &ctx);
    g_main_loop_run(ctx.loop);
    g_main_loop_unref(ctx.loop);
    return ctx.text;
}

static void cpClipboardSetText(const std::string& text)
{
    GtkWidget* w = (GtkWidget*)cpHostWindow();
    GdkClipboard* cb = w ? gtk_widget_get_clipboard(w)
                         : gdk_display_get_clipboard(gdk_display_get_default());
    gdk_clipboard_set_text(cb, text.c_str());
}


// =====================================================================
//  Small GTK dialog builders
// =====================================================================

// A checkbox with an initial state.
static GtkWidget* dlgCheck(const char* label, bool active)
{
    GtkWidget* c = gtk_check_button_new_with_label(label);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(c), active);
    return c;
}

// A radio button joined to an optional group leader.
static GtkWidget* dlgRadio(const char* label, GtkWidget* group, bool active)
{
    GtkWidget* r = gtk_check_button_new_with_label(label);
    if (group) gtk_check_button_set_group(GTK_CHECK_BUTTON(r), GTK_CHECK_BUTTON(group));
    gtk_check_button_set_active(GTK_CHECK_BUTTON(r), active);
    return r;
}

static bool dlgActive(GtkWidget* w) { return gtk_check_button_get_active(GTK_CHECK_BUTTON(w)); }

// An integer spin row (label + spin button 0..max).
static GtkWidget* dlgSpin(int value, int max)
{
    GtkWidget* s = gtk_spin_button_new_with_range(0, max, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), value);
    return s;
}
static int dlgSpinVal(GtkWidget* s) { return (int)gtk_spin_button_get_value(GTK_SPIN_BUTTON(s)); }

// A colour button seeded from a Scintilla BGR value.
static GtkWidget* dlgColor(int bgr)
{
    GdkRGBA c;
    c.red   = (bgr & 0xFF) / 255.0;
    c.green = ((bgr >> 8) & 0xFF) / 255.0;
    c.blue  = ((bgr >> 16) & 0xFF) / 255.0;
    c.alpha = 1.0;
    GtkWidget* b = gtk_color_button_new_with_rgba(&c);
    return b;
}
static int dlgColorVal(GtkWidget* b)
{
    GdkRGBA c;
    gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(b), &c);
    int r = (int)(c.red * 255.0 + 0.5);
    int g = (int)(c.green * 255.0 + 0.5);
    int bl = (int)(c.blue * 255.0 + 0.5);
    return (bl << 16) | (g << 8) | r;
}

// Run a built dialog modally (nested GMainLoop). `onOk` is called with the
// content area's user data when OK is pressed. Returns true if OK.
struct DlgCtx { GtkWidget* win; GMainLoop* loop; bool ok; };
static void dlgClose(DlgCtx* d, bool ok) { d->ok = ok; gtk_window_close(GTK_WINDOW(d->win)); }

static GtkWidget* dlgNew(const char* title, GtkWidget** contentOut, DlgCtx* d)
{
    d->win  = gtk_window_new();
    d->ok   = false;
    gtk_window_set_title(GTK_WINDOW(d->win), title);
    gtk_window_set_modal(GTK_WINDOW(d->win), TRUE);
    if (cpParentWindow()) gtk_window_set_transient_for(GTK_WINDOW(d->win), cpParentWindow());
    gtk_window_set_resizable(GTK_WINDOW(d->win), FALSE);
    // CRITICAL: gtk_window_close() would otherwise DESTROY the window, making
    // every widget read after dlgRun() a use-after-free (crashed live in
    // NextZip; same pattern here). Close only hides; callers destroy via
    // dlgDestroy() after reading the values.
    gtk_window_set_hide_on_close(GTK_WINDOW(d->win), TRUE);

    GtkWidget* outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(outer, 14); gtk_widget_set_margin_end(outer, 14);
    gtk_widget_set_margin_top(outer, 14);   gtk_widget_set_margin_bottom(outer, 14);
    gtk_window_set_child(GTK_WINDOW(d->win), outer);
    *contentOut = outer;
    return outer;
}

static void dlgDestroy(DlgCtx* d)
{
    if (d && d->win) { gtk_window_destroy(GTK_WINDOW(d->win)); d->win = nullptr; }
}

static void dlgRun(DlgCtx* d)
{
    d->loop = g_main_loop_new(nullptr, FALSE);
    g_signal_connect(d->win, "close-request",
        G_CALLBACK(+[](GtkWindow*, gpointer u) -> gboolean {
            DlgCtx* d = (DlgCtx*)u;
            if (g_main_loop_is_running(d->loop)) g_main_loop_quit(d->loop);
            return FALSE;
        }), d);
    gtk_window_present(GTK_WINDOW(d->win));
    g_main_loop_run(d->loop);
    g_main_loop_unref(d->loop);
}

// OK/Cancel button row appended to `outer`; wires the two buttons to dlgClose.
static void dlgButtons(GtkWidget* outer, DlgCtx* d, const char* okLabel = "OK")
{
    GtkWidget* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(row, GTK_ALIGN_END);
    GtkWidget* cancel = gtk_button_new_with_label("Cancel");
    GtkWidget* ok = gtk_button_new_with_label(okLabel);
    gtk_widget_add_css_class(ok, "suggested-action");
    g_object_set_data(G_OBJECT(cancel), "dlg", d);
    g_object_set_data(G_OBJECT(ok), "dlg", d);
    g_signal_connect(cancel, "clicked",
        G_CALLBACK(+[](GtkButton* b, gpointer){ dlgClose((DlgCtx*)g_object_get_data(G_OBJECT(b), "dlg"), false); }), nullptr);
    g_signal_connect(ok, "clicked",
        G_CALLBACK(+[](GtkButton* b, gpointer){ dlgClose((DlgCtx*)g_object_get_data(G_OBJECT(b), "dlg"), true); }), nullptr);
    gtk_box_append(GTK_BOX(row), cancel);
    gtk_box_append(GTK_BOX(row), ok);
    gtk_box_append(GTK_BOX(outer), row);
}

static GtkWidget* dlgFrame(GtkWidget* parent, const char* title, GtkWidget** bodyOut)
{
    GtkWidget* frame = gtk_frame_new(title);
    GtkWidget* body = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_margin_start(body, 8); gtk_widget_set_margin_end(body, 8);
    gtk_widget_set_margin_top(body, 6);   gtk_widget_set_margin_bottom(body, 6);
    gtk_frame_set_child(GTK_FRAME(frame), body);
    gtk_box_append(GTK_BOX(parent), frame);
    *bodyOut = body;
    return frame;
}


// =====================================================================
//  Settings Dialog  (macOS three-column NSPanel → GTK grid of frames)
// =====================================================================

static void showSettingsDialog()
{
    ColorSettings& colors = Settings.colors();

    DlgCtx d; GtkWidget* outer;
    dlgNew("ComparePlus Settings", &outer, &d);

    GtkWidget* cols = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_append(GTK_BOX(outer), cols);

    // ── LEFT: Main Settings ──
    GtkWidget* leftCol = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_box_append(GTK_BOX(cols), leftCol);
    GtkWidget* mainBody; dlgFrame(leftCol, "Main Settings", &mainBody);

    gtk_box_append(GTK_BOX(mainBody), gtk_label_new("Set as First to Compare:"));
    GtkWidget* rFirstNew = dlgRadio("New file", nullptr, Settings.FirstFileIsNew);
    GtkWidget* rFirstOld = dlgRadio("Old file", rFirstNew, !Settings.FirstFileIsNew);
    gtk_box_append(GTK_BOX(mainBody), rFirstNew);
    gtk_box_append(GTK_BOX(mainBody), rFirstOld);

    gtk_box_append(GTK_BOX(mainBody), gtk_label_new("Files Position:"));
    GtkWidget* rPosMain = dlgRadio("New in Main", nullptr, Settings.NewFileViewId == MAIN_VIEW);
    GtkWidget* rPosSub  = dlgRadio("New in Sub",  rPosMain, Settings.NewFileViewId == SUB_VIEW);
    gtk_box_append(GTK_BOX(mainBody), rPosMain);
    gtk_box_append(GTK_BOX(mainBody), rPosSub);

    gtk_box_append(GTK_BOX(mainBody), gtk_label_new("Default Compare in Single-View:"));
    GtkWidget* rPrev = dlgRadio("Previous", nullptr, Settings.CompareToPrev);
    GtkWidget* rNext = dlgRadio("Next",     rPrev, !Settings.CompareToPrev);
    gtk_box_append(GTK_BOX(mainBody), rPrev);
    gtk_box_append(GTK_BOX(mainBody), rNext);

    gtk_box_append(GTK_BOX(mainBody), gtk_label_new("Compare StatusBar Info:"));
    GtkWidget* rStatSummary = dlgRadio("Diffs Summary",   nullptr,      Settings.StatusInfo == DIFFS_SUMMARY);
    GtkWidget* rStatOptions = dlgRadio("Compare Options", rStatSummary, Settings.StatusInfo == COMPARE_OPTIONS);
    GtkWidget* rStatNone    = dlgRadio("Disabled",        rStatSummary, Settings.StatusInfo == STATUS_DISABLED);
    gtk_box_append(GTK_BOX(mainBody), rStatSummary);
    gtk_box_append(GTK_BOX(mainBody), rStatOptions);
    gtk_box_append(GTK_BOX(mainBody), rStatNone);

    // ── MIDDLE: Misc. ──
    GtkWidget* midCol = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_box_append(GTK_BOX(cols), midCol);
    GtkWidget* miscBody; dlgFrame(midCol, "Misc.", &miscBody);
    GtkWidget* cEnc      = dlgCheck("Warn about encoding mismatch",      Settings.EncodingsCheck);
    GtkWidget* cSize     = dlgCheck("Warn about big files",              Settings.SizesCheck);
    GtkWidget* cSync     = dlgCheck("Warn about sync point mismatch",    Settings.ManualSyncCheck);
    GtkWidget* cClose    = dlgCheck("Prompt to close on match",          Settings.PromptToCloseOnMatch);
    GtkWidget* cHideMarg = dlgCheck("Hide compare margin",              Settings.HideMargin);
    GtkWidget* cNeverCol = dlgCheck("Never colorize ignored lines",     Settings.NeverMarkIgnored);
    GtkWidget* cFollow   = dlgCheck("Follow caret",                     Settings.FollowingCaret);
    GtkWidget* cWrap     = dlgCheck("Wrap around",                      Settings.WrapAround);
    GtkWidget* cGoto     = dlgCheck("Go to first diff on recompare",    Settings.GotoFirstDiff);
    for (GtkWidget* w : { cEnc, cSize, cSync, cClose, cHideMarg, cNeverCol, cFollow, cWrap, cGoto })
        gtk_box_append(GTK_BOX(miscBody), w);

    // ── RIGHT: Colors ──
    GtkWidget* rightCol = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_box_append(GTK_BOX(cols), rightCol);
    GtkWidget* colorBody; dlgFrame(rightCol, "Color and Highlight Settings", &colorBody);
    GtkWidget* colorGrid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(colorGrid), 4);
    gtk_grid_set_column_spacing(GTK_GRID(colorGrid), 8);
    gtk_box_append(GTK_BOX(colorBody), colorGrid);

    struct { const char* label; int* ref; } citems[] = {
        { "Added line",        &colors.added },
        { "Removed line",      &colors.removed },
        { "Moved line",        &colors.moved },
        { "Changed line",      &colors.changed },
        { "Added highlight",   &colors.added_part },
        { "Removed highlight", &colors.removed_part },
        { "Moved highlight",   &colors.moved_part },
    };
    GtkWidget* colorBtns[7];
    for (int i = 0; i < 7; ++i)
    {
        GtkWidget* l = gtk_label_new(citems[i].label);
        gtk_label_set_xalign(GTK_LABEL(l), 0.0f);
        gtk_grid_attach(GTK_GRID(colorGrid), l, 0, i, 1, 1);
        colorBtns[i] = dlgColor(*citems[i].ref);
        gtk_grid_attach(GTK_GRID(colorGrid), colorBtns[i], 1, i, 1, 1);
    }
    int row = 7;
    gtk_grid_attach(GTK_GRID(colorGrid), gtk_label_new("Highlight transparency:"), 0, row, 1, 1);
    GtkWidget* sPartTransp = dlgSpin(colors.part_transparency, 255);
    gtk_grid_attach(GTK_GRID(colorGrid), sPartTransp, 1, row++, 1, 1);
    gtk_grid_attach(GTK_GRID(colorGrid), gtk_label_new("Caret line transparency:"), 0, row, 1, 1);
    GtkWidget* sCaretTransp = dlgSpin(colors.caret_line_transparency, 255);
    gtk_grid_attach(GTK_GRID(colorGrid), sCaretTransp, 1, row++, 1, 1);
    gtk_grid_attach(GTK_GRID(colorGrid), gtk_label_new("Resemblance %:"), 0, row, 1, 1);
    GtkWidget* sResembl = dlgSpin(Settings.ChangedResemblPercent, 100);
    gtk_grid_attach(GTK_GRID(colorGrid), sResembl, 1, row++, 1, 1);

    // ── BOTTOM: Toolbar Settings ──
    GtkWidget* tbBody; dlgFrame(outer, "Toolbar Settings", &tbBody);
    GtkWidget* tbRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_append(GTK_BOX(tbBody), tbRow);
    GtkWidget* cTbEnable  = dlgCheck("Enable Toolbar", Settings.EnableToolbar);
    GtkWidget* cTbFirst   = dlgCheck("Set as First",   Settings.SetAsFirstTB);
    GtkWidget* cTbCompare = dlgCheck("Compare",        Settings.CompareTB);
    GtkWidget* cTbSel     = dlgCheck("Sel Compare",    Settings.CompareSelTB);
    GtkWidget* cTbClear   = dlgCheck("Clear",          Settings.ClearCompareTB);
    GtkWidget* cTbNav     = dlgCheck("Navigation",     Settings.NavigationTB);
    GtkWidget* cTbFilter  = dlgCheck("Diffs Filter",   Settings.DiffsFilterTB);
    for (GtkWidget* w : { cTbEnable, cTbFirst, cTbCompare, cTbSel, cTbClear, cTbNav, cTbFilter })
        gtk_box_append(GTK_BOX(tbRow), w);

    dlgButtons(outer, &d);
    dlgRun(&d);

    if (d.ok)
    {
        Settings.FirstFileIsNew       = dlgActive(rFirstNew);
        Settings.NewFileViewId        = dlgActive(rPosMain) ? MAIN_VIEW : SUB_VIEW;
        Settings.CompareToPrev        = dlgActive(rPrev);
        Settings.StatusInfo           = dlgActive(rStatSummary) ? DIFFS_SUMMARY
                                       : dlgActive(rStatOptions) ? COMPARE_OPTIONS : STATUS_DISABLED;
        Settings.EncodingsCheck       = dlgActive(cEnc);
        Settings.SizesCheck           = dlgActive(cSize);
        Settings.ManualSyncCheck      = dlgActive(cSync);
        Settings.PromptToCloseOnMatch = dlgActive(cClose);
        Settings.HideMargin           = dlgActive(cHideMarg);
        Settings.NeverMarkIgnored     = dlgActive(cNeverCol);
        Settings.FollowingCaret       = dlgActive(cFollow);
        Settings.WrapAround           = dlgActive(cWrap);
        Settings.GotoFirstDiff        = dlgActive(cGoto);

        for (int i = 0; i < 7; ++i)
            *citems[i].ref = dlgColorVal(colorBtns[i]);
        colors.part_transparency       = dlgSpinVal(sPartTransp);
        colors.caret_line_transparency = dlgSpinVal(sCaretTransp);
        Settings.ChangedResemblPercent = dlgSpinVal(sResembl);

        Settings.EnableToolbar  = dlgActive(cTbEnable);
        Settings.SetAsFirstTB   = dlgActive(cTbFirst);
        Settings.CompareTB      = dlgActive(cTbCompare);
        Settings.CompareSelTB   = dlgActive(cTbSel);
        Settings.ClearCompareTB = dlgActive(cTbClear);
        Settings.NavigationTB   = dlgActive(cTbNav);
        Settings.DiffsFilterTB  = dlgActive(cTbFilter);

        Settings.markAsDirty();
        Settings.save();

        if (compareMode)
        {
            applyMarkerColors();
            setStyles(Settings);
        }
    }
    dlgDestroy(&d);
}


// =====================================================================
//  Compare Options Dialog
// =====================================================================

static void showCompareOptionsDialog()
{
    DlgCtx d; GtkWidget* outer;
    dlgNew("Compare Options", &outer, &d);

    GtkWidget* topRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_append(GTK_BOX(outer), topRow);

    GtkWidget* detectBody; dlgFrame(topRow, "Detect", &detectBody);
    GtkWidget* cMoves    = dlgCheck("Moves",           Settings.DetectMoves);
    GtkWidget* cSubBlock = dlgCheck("Sub-block diffs", Settings.DetectSubBlockDiffs);
    GtkWidget* cSubLine  = dlgCheck("Sub-line moves",  Settings.DetectSubLineMoves);
    GtkWidget* cCharDiff = dlgCheck("Character diffs", Settings.DetectCharDiffs);
    for (GtkWidget* w : { cMoves, cSubBlock, cSubLine, cCharDiff })
        gtk_box_append(GTK_BOX(detectBody), w);

    GtkWidget* ignoreBody; dlgFrame(topRow, "Ignore", &ignoreBody);
    GtkWidget* cEmpty    = dlgCheck("Empty lines",    Settings.IgnoreEmptyLines);
    GtkWidget* cFolded   = dlgCheck("Folded lines",   Settings.IgnoreFoldedLines);
    GtkWidget* cHidden   = dlgCheck("Hidden lines",   Settings.IgnoreHiddenLines);
    GtkWidget* cChgSpc   = dlgCheck("Changed spaces", Settings.IgnoreChangedSpaces);
    GtkWidget* cAllSpc   = dlgCheck("All spaces",     Settings.IgnoreAllSpaces);
    GtkWidget* cEOL      = dlgCheck("End of line",    Settings.IgnoreEOL);
    GtkWidget* cCase     = dlgCheck("Case",           Settings.IgnoreCase);
    for (GtkWidget* w : { cEmpty, cFolded, cHidden, cChgSpc, cAllSpc, cEOL, cCase })
        gtk_box_append(GTK_BOX(ignoreBody), w);

    GtkWidget* regexBody; dlgFrame(outer, "Ignore Regex", &regexBody);
    GtkWidget* cRegex     = dlgCheck("Enable regex ignore",      Settings.IgnoreRegex);
    GtkWidget* cInvert    = dlgCheck("Invert regex",             Settings.InvertRegex);
    GtkWidget* cInclNom   = dlgCheck("Include non-match lines",  Settings.InclRegexNomatchLines);
    GtkWidget* cHlReg     = dlgCheck("Highlight regex ignores",  Settings.HighlightRegexIgnores);
    for (GtkWidget* w : { cRegex, cInvert, cInclNom, cHlReg })
        gtk_box_append(GTK_BOX(regexBody), w);
    GtkWidget* rxRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_append(GTK_BOX(rxRow), gtk_label_new("Regex:"));
    GtkWidget* rxEntry = gtk_entry_new();
    gtk_editable_set_text(GTK_EDITABLE(rxEntry), Settings.IgnoreRegexStr[0].c_str());
    gtk_widget_set_hexpand(rxEntry, TRUE);
    gtk_entry_set_max_length(GTK_ENTRY(rxEntry), UserSettings::cMaxRegexLen);
    gtk_box_append(GTK_BOX(rxRow), rxEntry);
    gtk_box_append(GTK_BOX(regexBody), rxRow);

    dlgButtons(outer, &d);
    dlgRun(&d);

    if (d.ok)
    {
        Settings.DetectMoves          = dlgActive(cMoves);
        Settings.DetectSubBlockDiffs  = dlgActive(cSubBlock);
        Settings.DetectSubLineMoves   = dlgActive(cSubLine);
        Settings.DetectCharDiffs      = dlgActive(cCharDiff);
        Settings.IgnoreEmptyLines     = dlgActive(cEmpty);
        Settings.IgnoreFoldedLines    = dlgActive(cFolded);
        Settings.IgnoreHiddenLines    = dlgActive(cHidden);
        Settings.IgnoreChangedSpaces  = dlgActive(cChgSpc);
        Settings.IgnoreAllSpaces      = dlgActive(cAllSpc);
        Settings.IgnoreEOL            = dlgActive(cEOL);
        Settings.IgnoreCase           = dlgActive(cCase);
        Settings.IgnoreRegex          = dlgActive(cRegex);
        Settings.InvertRegex          = dlgActive(cInvert);
        Settings.InclRegexNomatchLines= dlgActive(cInclNom);
        Settings.HighlightRegexIgnores= dlgActive(cHlReg);

        const char* rx = gtk_editable_get_text(GTK_EDITABLE(rxEntry));
        std::string newRx = rx ? rx : "";
        if (!newRx.empty() && newRx != Settings.IgnoreRegexStr[0])
            Settings.moveRegexToHistory(std::move(newRx));
        else
            Settings.IgnoreRegexStr[0] = newRx;

        Settings.markAsDirty();
        Settings.save();

        if (compareMode)
        {
            applyMarkerColors();
            setStyles(Settings);
        }
    }
    dlgDestroy(&d);
}


// =====================================================================
//  Diffs Visual Filters Dialog
// =====================================================================

static void showDiffsVisualFiltersDialog()
{
    DlgCtx d; GtkWidget* outer;
    dlgNew("Diffs Visual Filters", &outer, &d);

    GtkWidget* cHideMatches = dlgCheck("Hide matches",             Settings.HideMatches);
    GtkWidget* cHideNew     = dlgCheck("Hide added/removed lines", Settings.HideNewLines);
    GtkWidget* cHideChanged = dlgCheck("Hide changed lines",       Settings.HideChangedLines);
    GtkWidget* cHideMoved   = dlgCheck("Hide moved lines",         Settings.HideMovedLines);
    GtkWidget* cShowOnlySel = dlgCheck("Show only selections",     Settings.ShowOnlySelections);
    for (GtkWidget* w : { cHideMatches, cHideNew, cHideChanged, cHideMoved, cShowOnlySel })
        gtk_box_append(GTK_BOX(outer), w);

    dlgButtons(outer, &d);
    dlgRun(&d);

    if (d.ok)
    {
        Settings.HideMatches       = dlgActive(cHideMatches);
        Settings.HideNewLines      = dlgActive(cHideNew);
        Settings.HideChangedLines  = dlgActive(cHideChanged);
        Settings.HideMovedLines    = dlgActive(cHideMoved);
        Settings.ShowOnlySelections= dlgActive(cShowOnlySel);
        Settings.markAsDirty();
        Settings.save();

        // Re-run the active compare so the new visual filters take effect.
        if (compareMode)
        {
            intptr_t savedBuffs[2] = { compareBuffIds[0], compareBuffIds[1] };
            clearAllCompares();
            if (savedBuffs[0] >= 0) activateBufferID(savedBuffs[0]);
            if (savedBuffs[1] >= 0) activateBufferID(savedBuffs[1]);
            doCompare(false, false, /*skipSetup=*/true);
        }
    }
    dlgDestroy(&d);
}


// =====================================================================
//  Help / About
// =====================================================================

static void showAboutDialog()
{
    char info[512];
    snprintf(info, sizeof(info),
        "Version %s\n\n"
        "A file comparison plugin for Nextpad++ (GTK4 Linux).\n\n"
        "Based on ComparePlus by Pavel Nedev\n"
        "Original authors: Pavel Nedev, Jean-Sebastien Leroy,\n"
        "Ty Landercasper, Jean-Francois Roux\n\n"
        "Linux port by Andrew Letov\n\n"
        "Licensed under the GNU GPL v3",
        PLUGIN_VERSION);
    showMessage("ComparePlus", info);
}
