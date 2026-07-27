/*
 * This file is part of ComparePlus plugin for Notepad++ (Linux port)
 * Copyright (C)2017-2025 Pavel Nedev (pg.nedev@gmail.com)
 *
 * macOS port by Andrey Letov, 2026
 * Linux (GTK4) port by Andrew Letov, 2026
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 *
 * Config storage mirrors the macOS port byte-for-byte in spirit: the SAME
 * JSON structure, keys and filename — <NPPM_GETPLUGINSCONFIGDIR>/ComparePlus.json
 * — just written with json-glib instead of NSJSONSerialization.
 */

#include "CompareSettings.h"
#include "CompareHelpers.h"

#include <glib.h>
#include <glib/gstdio.h>
#include <json-glib/json-glib.h>


// =====================================================================
//  JSON key constants  (match the Windows INI key names — same as macOS)
// =====================================================================

// --- main_settings ---
static const char* kFirstIsNew           = "set_first_as_new";
static const char* kNewFileView          = "new_in_sub_view";
static const char* kCompareToPrev        = "default_compare_to_prev";
static const char* kEncodingsCheck       = "check_encodings";
static const char* kSizesCheck           = "check_sizes";
static const char* kManualSyncCheck      = "check_manual_sync";
static const char* kPromptCloseOnMatch   = "prompt_to_close_on_match";
static const char* kHideMargin           = "hide_margin";
static const char* kNeverMarkIgnored     = "never_colorize_ignored_lines";
static const char* kFollowingCaret       = "following_caret";
static const char* kWrapAround           = "wrap_around";
static const char* kGotoFirstDiff        = "go_to_first_on_recompare";

static const char* kDetectMoves          = "detect_moves";
static const char* kDetectSubBlockDiffs  = "detect_sub_block_diffs";
static const char* kDetectSubLineMoves   = "detect_sub_line_moves";
static const char* kDetectCharDiffs      = "detect_character_diffs";
static const char* kIgnoreEmptyLines     = "ignore_empty_lines";
static const char* kIgnoreFoldedLines    = "ignore_folded_lines";
static const char* kIgnoreHiddenLines    = "ignore_hidden_lines";
static const char* kIgnoreChangedSpaces  = "ignore_changed_spaces";
static const char* kIgnoreAllSpaces      = "ignore_all_spaces";
static const char* kIgnoreEOL            = "ignore_eol";
static const char* kIgnoreCase           = "ignore_case";
static const char* kIgnoreRegex          = "ignore_regex";
static const char* kInvertRegex          = "invert_regex";
static const char* kInclRegexNomatch     = "incl_regex_nomatch_lines";
static const char* kHighlightRegexIgn    = "highlight_regex_ignores";
static const char* kIgnoreRegexStr       = "ignore_regex_strings";

static const char* kHideMatches          = "hide_matches";
static const char* kHideNewLines         = "hide_added_removed_lines";
static const char* kHideChangedLines     = "hide_changed_lines";
static const char* kHideMovedLines       = "hide_moved_lines";
static const char* kShowOnlySel          = "show_only_selections";
static const char* kNavBar               = "navigation_bar";

static const char* kBookmarksAsSync      = "bookmarks_as_sync";
static const char* kRecompareOnChange    = "recompare_on_change";
static const char* kStatusInfo           = "status_info";

// --- color_settings ---
static const char* kAddedColor           = "added";
static const char* kRemovedColor         = "removed";
static const char* kMovedColor           = "moved";
static const char* kChangedColor         = "changed";
static const char* kAddedPartColor       = "added_part";
static const char* kRemovedPartColor     = "removed_part";
static const char* kMovedPartColor       = "moved_part";
static const char* kPartTransp           = "part_transparency";
static const char* kCaretLineTransp      = "caret_line_transparency";

static const char* kAddedColorDark       = "added_dark";
static const char* kRemovedColorDark     = "removed_dark";
static const char* kMovedColorDark       = "moved_dark";
static const char* kChangedColorDark     = "changed_dark";
static const char* kAddedPartColorDark   = "added_part_dark";
static const char* kRemovedPartColorDark = "removed_part_dark";
static const char* kMovedPartColorDark   = "moved_part_dark";
static const char* kPartTranspDark       = "part_transparency_dark";
static const char* kCaretLineTranspDark  = "caret_line_transparency_dark";

static const char* kChangedResembl       = "changed_resemblance";

// --- toolbar_settings ---
static const char* kEnableToolbar        = "enable_toolbar";
static const char* kSetAsFirstTB         = "set_as_first_tb";
static const char* kCompareTB            = "compare_tb";
static const char* kCompareSelTB         = "compare_selection_tb";
static const char* kClearCompareTB       = "clear_compare_tb";
static const char* kNavigationTB         = "navigation_tb";
static const char* kDiffsFilterTB        = "diffs_filter_tb";
static const char* kNavBarTB             = "nav_bar_tb";


// =====================================================================
//  Helpers: read a bool/int from a JsonObject with a default value
// =====================================================================

static bool readBool(JsonObject* obj, const char* key, int defaultVal)
{
    if (!obj || !json_object_has_member(obj, key))
        return (defaultVal != 0);
    return json_object_get_boolean_member(obj, key);
}

static int readInt(JsonObject* obj, const char* key, int defaultVal)
{
    if (!obj || !json_object_has_member(obj, key))
        return defaultVal;
    return (int)json_object_get_int_member(obj, key);
}


// =====================================================================
//  Config file path
// =====================================================================

static std::string configFilePath()
{
    std::string path = getPluginsConfigDir();
    if (path.empty())
    {
        // Fallback only if the host returns empty (it does not on shipped
        // versions). Use the XDG data base the host itself uses.
        path = std::string(g_get_user_data_dir()) + "/nextpad++/plugins/Config";
    }
    path += "/ComparePlus.json";
    return path;
}


// =====================================================================
//  UserSettings::load()
// =====================================================================

void UserSettings::load()
{
    dirty = false;

    // --- Set all defaults first (identical to the macOS port) ---
    FirstFileIsNew       = (DEFAULT_FIRST_IS_NEW != 0);
    NewFileViewId        = DEFAULT_NEW_IN_SUB_VIEW ? SUB_VIEW : MAIN_VIEW;
    CompareToPrev        = (DEFAULT_COMPARE_TO_PREV != 0);
    EncodingsCheck       = (DEFAULT_ENCODINGS_CHECK != 0);
    SizesCheck           = (DEFAULT_SIZES_CHECK != 0);
    ManualSyncCheck      = (DEFAULT_MANUAL_SYNC_CHECK != 0);
    PromptToCloseOnMatch = (DEFAULT_PROMPT_CLOSE_ON_MATCH != 0);
    HideMargin           = (DEFAULT_HIDE_MARGIN != 0);
    NeverMarkIgnored     = (DEFAULT_NEVER_MARK_IGNORED != 0);
    FollowingCaret       = (DEFAULT_FOLLOWING_CARET != 0);
    WrapAround           = (DEFAULT_WRAP_AROUND != 0);
    GotoFirstDiff        = (DEFAULT_GOTO_FIRST_DIFF != 0);

    DetectMoves          = true;
    DetectSubBlockDiffs  = true;
    DetectSubLineMoves   = true;
    DetectCharDiffs      = false;
    IgnoreEmptyLines     = false;
    IgnoreFoldedLines    = false;
    IgnoreHiddenLines    = false;
    IgnoreChangedSpaces  = false;
    IgnoreAllSpaces      = false;
    IgnoreEOL            = false;
    IgnoreCase           = false;
    IgnoreRegex          = false;
    InvertRegex          = false;
    InclRegexNomatchLines= false;
    HighlightRegexIgnores= false;

    for (int i = 0; i < cMaxRegexHistory; ++i)
        IgnoreRegexStr[i].clear();

    HideMatches          = false;
    HideNewLines         = false;
    HideChangedLines     = false;
    HideMovedLines       = false;
    ShowOnlySelections   = true;
    ShowNavBar           = true;

    BookmarksAsSync      = false;
    RecompareOnChange    = true;
    StatusInfo           = static_cast<StatusType>(DEFAULT_STATUS_INFO);

    ChangedResemblPercent = DEFAULT_CHANGED_RESEMBLANCE;

    colorsLight.added                = DEFAULT_ADDED_COLOR;
    colorsLight.removed              = DEFAULT_REMOVED_COLOR;
    colorsLight.moved                = DEFAULT_MOVED_COLOR;
    colorsLight.changed              = DEFAULT_CHANGED_COLOR;
    colorsLight.added_part           = DEFAULT_PART_COLOR;
    colorsLight.removed_part         = DEFAULT_PART_COLOR;
    colorsLight.moved_part           = DEFAULT_MOVED_PART_COLOR;
    colorsLight.part_transparency    = DEFAULT_PART_TRANSP;
    colorsLight.caret_line_transparency = DEFAULT_CARET_LINE_TRANSP;

    colorsDark.added                 = DEFAULT_ADDED_COLOR_DARK;
    colorsDark.removed               = DEFAULT_REMOVED_COLOR_DARK;
    colorsDark.moved                 = DEFAULT_MOVED_COLOR_DARK;
    colorsDark.changed               = DEFAULT_CHANGED_COLOR_DARK;
    colorsDark.added_part            = DEFAULT_PART_COLOR_DARK;
    colorsDark.removed_part          = DEFAULT_PART_COLOR_DARK;
    colorsDark.moved_part            = DEFAULT_MOVED_PART_COLOR_DARK;
    colorsDark.part_transparency     = DEFAULT_PART_TRANSP_DARK;
    colorsDark.caret_line_transparency = DEFAULT_CARET_LINE_TRANSP_DARK;

    EnableToolbar   = (DEFAULT_ENABLE_TOOLBAR_TB != 0);
    SetAsFirstTB    = (DEFAULT_SET_AS_FIRST_TB != 0);
    CompareTB       = (DEFAULT_COMPARE_TB != 0);
    CompareSelTB    = (DEFAULT_COMPARE_SEL_TB != 0);
    ClearCompareTB  = (DEFAULT_CLEAR_COMPARE_TB != 0);
    NavigationTB    = (DEFAULT_NAVIGATION_TB != 0);
    DiffsFilterTB   = (DEFAULT_DIFFS_FILTER_TB != 0);
    NavBarTB        = (DEFAULT_NAV_BAR_TB != 0);

    // --- Read JSON config file ---
    JsonParser* parser = json_parser_new();
    if (!json_parser_load_from_file(parser, configFilePath().c_str(), nullptr))
    {
        g_object_unref(parser);
        return;
    }

    JsonNode* rootNode = json_parser_get_root(parser);
    if (!rootNode || !JSON_NODE_HOLDS_OBJECT(rootNode))
    {
        g_object_unref(parser);
        return;
    }

    JsonObject* root = json_node_get_object(rootNode);
    JsonObject* main = json_object_has_member(root, "main_settings")
                     ? json_object_get_object_member(root, "main_settings") : nullptr;
    JsonObject* colorsSec = json_object_has_member(root, "color_settings")
                     ? json_object_get_object_member(root, "color_settings") : nullptr;
    JsonObject* toolbar = json_object_has_member(root, "toolbar_settings")
                     ? json_object_get_object_member(root, "toolbar_settings") : nullptr;

    if (main)
    {
        FirstFileIsNew       = readBool(main, kFirstIsNew,         DEFAULT_FIRST_IS_NEW);
        NewFileViewId        = readBool(main, kNewFileView,        DEFAULT_NEW_IN_SUB_VIEW) ? SUB_VIEW : MAIN_VIEW;
        CompareToPrev        = readBool(main, kCompareToPrev,      DEFAULT_COMPARE_TO_PREV);
        EncodingsCheck       = readBool(main, kEncodingsCheck,     DEFAULT_ENCODINGS_CHECK);
        SizesCheck           = readBool(main, kSizesCheck,         DEFAULT_SIZES_CHECK);
        ManualSyncCheck      = readBool(main, kManualSyncCheck,    DEFAULT_MANUAL_SYNC_CHECK);
        PromptToCloseOnMatch = readBool(main, kPromptCloseOnMatch, DEFAULT_PROMPT_CLOSE_ON_MATCH);
        HideMargin           = readBool(main, kHideMargin,         DEFAULT_HIDE_MARGIN);
        NeverMarkIgnored     = readBool(main, kNeverMarkIgnored,   DEFAULT_NEVER_MARK_IGNORED);
        FollowingCaret       = readBool(main, kFollowingCaret,     DEFAULT_FOLLOWING_CARET);
        WrapAround           = readBool(main, kWrapAround,         DEFAULT_WRAP_AROUND);
        GotoFirstDiff        = readBool(main, kGotoFirstDiff,      DEFAULT_GOTO_FIRST_DIFF);

        DetectMoves          = readBool(main, kDetectMoves,         1);
        DetectSubBlockDiffs  = readBool(main, kDetectSubBlockDiffs, 1);
        DetectSubLineMoves   = readBool(main, kDetectSubLineMoves,  1);
        DetectCharDiffs      = readBool(main, kDetectCharDiffs,     0);
        IgnoreEmptyLines     = readBool(main, kIgnoreEmptyLines,    0);
        IgnoreFoldedLines    = readBool(main, kIgnoreFoldedLines,   0);
        IgnoreHiddenLines    = readBool(main, kIgnoreHiddenLines,   0);
        IgnoreChangedSpaces  = readBool(main, kIgnoreChangedSpaces, 0);
        IgnoreAllSpaces      = readBool(main, kIgnoreAllSpaces,     0);
        IgnoreEOL            = readBool(main, kIgnoreEOL,           0);
        IgnoreCase           = readBool(main, kIgnoreCase,          0);
        IgnoreRegex          = readBool(main, kIgnoreRegex,         0);
        InvertRegex          = readBool(main, kInvertRegex,         0);
        InclRegexNomatchLines= readBool(main, kInclRegexNomatch,    0);
        HighlightRegexIgnores= readBool(main, kHighlightRegexIgn,   0);

        // Regex history is stored as a JSON array of strings
        if (json_object_has_member(main, kIgnoreRegexStr))
        {
            JsonArray* arr = json_object_get_array_member(main, kIgnoreRegexStr);
            if (arr)
            {
                guint n = json_array_get_length(arr);
                for (guint i = 0; i < n && i < (guint)cMaxRegexHistory; ++i)
                {
                    const char* s = json_array_get_string_element(arr, i);
                    if (s)
                        IgnoreRegexStr[i] = s;
                }
            }
        }

        HideMatches          = readBool(main, kHideMatches,        0);
        HideNewLines         = readBool(main, kHideNewLines,       0);
        HideChangedLines     = readBool(main, kHideChangedLines,   0);
        HideMovedLines       = readBool(main, kHideMovedLines,     0);
        ShowOnlySelections   = readBool(main, kShowOnlySel,        1);
        ShowNavBar           = readBool(main, kNavBar,             1);

        BookmarksAsSync      = readBool(main, kBookmarksAsSync,    0);
        RecompareOnChange    = readBool(main, kRecompareOnChange,  1);

        int si = readInt(main, kStatusInfo, DEFAULT_STATUS_INFO);
        StatusInfo = (si >= 0 && si < STATUS_TYPE_END) ? static_cast<StatusType>(si)
                                                       : static_cast<StatusType>(DEFAULT_STATUS_INFO);
    }

    if (colorsSec)
    {
        colorsLight.added                = readInt(colorsSec, kAddedColor,       DEFAULT_ADDED_COLOR);
        colorsLight.removed              = readInt(colorsSec, kRemovedColor,     DEFAULT_REMOVED_COLOR);
        colorsLight.moved                = readInt(colorsSec, kMovedColor,       DEFAULT_MOVED_COLOR);
        colorsLight.changed              = readInt(colorsSec, kChangedColor,     DEFAULT_CHANGED_COLOR);
        colorsLight.added_part           = readInt(colorsSec, kAddedPartColor,   DEFAULT_PART_COLOR);
        colorsLight.removed_part         = readInt(colorsSec, kRemovedPartColor, DEFAULT_PART_COLOR);
        colorsLight.moved_part           = readInt(colorsSec, kMovedPartColor,   DEFAULT_MOVED_PART_COLOR);
        colorsLight.part_transparency    = readInt(colorsSec, kPartTransp,       DEFAULT_PART_TRANSP);
        colorsLight.caret_line_transparency = readInt(colorsSec, kCaretLineTransp, DEFAULT_CARET_LINE_TRANSP);

        colorsDark.added                 = readInt(colorsSec, kAddedColorDark,       DEFAULT_ADDED_COLOR_DARK);
        colorsDark.removed               = readInt(colorsSec, kRemovedColorDark,     DEFAULT_REMOVED_COLOR_DARK);
        colorsDark.moved                 = readInt(colorsSec, kMovedColorDark,       DEFAULT_MOVED_COLOR_DARK);
        colorsDark.changed               = readInt(colorsSec, kChangedColorDark,     DEFAULT_CHANGED_COLOR_DARK);
        colorsDark.added_part            = readInt(colorsSec, kAddedPartColorDark,   DEFAULT_PART_COLOR_DARK);
        colorsDark.removed_part          = readInt(colorsSec, kRemovedPartColorDark, DEFAULT_PART_COLOR_DARK);
        colorsDark.moved_part            = readInt(colorsSec, kMovedPartColorDark,   DEFAULT_MOVED_PART_COLOR_DARK);
        colorsDark.part_transparency     = readInt(colorsSec, kPartTranspDark,       DEFAULT_PART_TRANSP_DARK);
        colorsDark.caret_line_transparency = readInt(colorsSec, kCaretLineTranspDark, DEFAULT_CARET_LINE_TRANSP_DARK);

        ChangedResemblPercent = readInt(colorsSec, kChangedResembl, DEFAULT_CHANGED_RESEMBLANCE);
    }

    if (toolbar)
    {
        EnableToolbar  = readBool(toolbar, kEnableToolbar,  DEFAULT_ENABLE_TOOLBAR_TB);
        SetAsFirstTB   = readBool(toolbar, kSetAsFirstTB,   DEFAULT_SET_AS_FIRST_TB);
        CompareTB      = readBool(toolbar, kCompareTB,      DEFAULT_COMPARE_TB);
        CompareSelTB   = readBool(toolbar, kCompareSelTB,   DEFAULT_COMPARE_SEL_TB);
        ClearCompareTB = readBool(toolbar, kClearCompareTB, DEFAULT_CLEAR_COMPARE_TB);
        NavigationTB   = readBool(toolbar, kNavigationTB,   DEFAULT_NAVIGATION_TB);
        DiffsFilterTB  = readBool(toolbar, kDiffsFilterTB,  DEFAULT_DIFFS_FILTER_TB);
        NavBarTB       = readBool(toolbar, kNavBarTB,       DEFAULT_NAV_BAR_TB);
    }

    g_object_unref(parser);
}


// =====================================================================
//  UserSettings::save()
// =====================================================================

void UserSettings::save()
{
    if (!dirty)
        return;

    const std::string path = configFilePath();

    // Ensure parent directory exists
    const std::string dir = path.substr(0, path.rfind('/'));
    g_mkdir_with_parents(dir.c_str(), 0755);

    JsonBuilder* b = json_builder_new();
    json_builder_begin_object(b);

    auto setB = [&](const char* k, bool v)
    { json_builder_set_member_name(b, k); json_builder_add_boolean_value(b, v); };
    auto setI = [&](const char* k, int v)
    { json_builder_set_member_name(b, k); json_builder_add_int_value(b, v); };

    // --- main_settings ---
    json_builder_set_member_name(b, "main_settings");
    json_builder_begin_object(b);
    setB(kFirstIsNew,          FirstFileIsNew);
    setB(kNewFileView,         NewFileViewId == SUB_VIEW);
    setB(kCompareToPrev,       CompareToPrev);
    setB(kEncodingsCheck,      EncodingsCheck);
    setB(kSizesCheck,          SizesCheck);
    setB(kManualSyncCheck,     ManualSyncCheck);
    setB(kPromptCloseOnMatch,  PromptToCloseOnMatch);
    setB(kHideMargin,          HideMargin);
    setB(kNeverMarkIgnored,    NeverMarkIgnored);
    setB(kFollowingCaret,      FollowingCaret);
    setB(kWrapAround,          WrapAround);
    setB(kGotoFirstDiff,       GotoFirstDiff);

    setB(kDetectMoves,         DetectMoves);
    setB(kDetectSubBlockDiffs, DetectSubBlockDiffs);
    setB(kDetectSubLineMoves,  DetectSubLineMoves);
    setB(kDetectCharDiffs,     DetectCharDiffs);
    setB(kIgnoreEmptyLines,    IgnoreEmptyLines);
    setB(kIgnoreFoldedLines,   IgnoreFoldedLines);
    setB(kIgnoreHiddenLines,   IgnoreHiddenLines);
    setB(kIgnoreChangedSpaces, IgnoreChangedSpaces);
    setB(kIgnoreAllSpaces,     IgnoreAllSpaces);
    setB(kIgnoreEOL,           IgnoreEOL);
    setB(kIgnoreCase,          IgnoreCase);
    setB(kIgnoreRegex,         IgnoreRegex);
    setB(kInvertRegex,         InvertRegex);
    setB(kInclRegexNomatch,    InclRegexNomatchLines);
    setB(kHighlightRegexIgn,   HighlightRegexIgnores);

    json_builder_set_member_name(b, kIgnoreRegexStr);
    json_builder_begin_array(b);
    for (int i = 0; i < cMaxRegexHistory && !IgnoreRegexStr[i].empty(); ++i)
        json_builder_add_string_value(b, IgnoreRegexStr[i].c_str());
    json_builder_end_array(b);

    setB(kHideMatches,         HideMatches);
    setB(kHideNewLines,        HideNewLines);
    setB(kHideChangedLines,    HideChangedLines);
    setB(kHideMovedLines,      HideMovedLines);
    setB(kShowOnlySel,         ShowOnlySelections);
    setB(kNavBar,              ShowNavBar);

    setB(kBookmarksAsSync,     BookmarksAsSync);
    setB(kRecompareOnChange,   RecompareOnChange);
    setI(kStatusInfo,          static_cast<int>(StatusInfo));
    json_builder_end_object(b);

    // --- color_settings ---
    json_builder_set_member_name(b, "color_settings");
    json_builder_begin_object(b);
    setI(kAddedColor,          colorsLight.added);
    setI(kRemovedColor,        colorsLight.removed);
    setI(kMovedColor,          colorsLight.moved);
    setI(kChangedColor,        colorsLight.changed);
    setI(kAddedPartColor,      colorsLight.added_part);
    setI(kRemovedPartColor,    colorsLight.removed_part);
    setI(kMovedPartColor,      colorsLight.moved_part);
    setI(kPartTransp,          colorsLight.part_transparency);
    setI(kCaretLineTransp,     colorsLight.caret_line_transparency);

    setI(kAddedColorDark,      colorsDark.added);
    setI(kRemovedColorDark,    colorsDark.removed);
    setI(kMovedColorDark,      colorsDark.moved);
    setI(kChangedColorDark,    colorsDark.changed);
    setI(kAddedPartColorDark,  colorsDark.added_part);
    setI(kRemovedPartColorDark,colorsDark.removed_part);
    setI(kMovedPartColorDark,  colorsDark.moved_part);
    setI(kPartTranspDark,      colorsDark.part_transparency);
    setI(kCaretLineTranspDark, colorsDark.caret_line_transparency);

    setI(kChangedResembl,      ChangedResemblPercent);
    json_builder_end_object(b);

    // --- toolbar_settings ---
    json_builder_set_member_name(b, "toolbar_settings");
    json_builder_begin_object(b);
    setB(kEnableToolbar,  EnableToolbar);
    setB(kSetAsFirstTB,   SetAsFirstTB);
    setB(kCompareTB,      CompareTB);
    setB(kCompareSelTB,   CompareSelTB);
    setB(kClearCompareTB, ClearCompareTB);
    setB(kNavigationTB,   NavigationTB);
    setB(kDiffsFilterTB,  DiffsFilterTB);
    setB(kNavBarTB,       NavBarTB);
    json_builder_end_object(b);

    json_builder_end_object(b);

    JsonGenerator* gen = json_generator_new();
    JsonNode* rootNode = json_builder_get_root(b);
    json_generator_set_root(gen, rootNode);
    json_generator_set_pretty(gen, TRUE);
    json_generator_to_file(gen, path.c_str(), nullptr);
    json_node_free(rootNode);
    g_object_unref(gen);
    g_object_unref(b);

    dirty = false;
}


// =====================================================================
//  UserSettings::moveRegexToHistory()  (identical to macOS)
// =====================================================================

void UserSettings::moveRegexToHistory(std::string&& newRegex)
{
    int i = 0;
    for (; i < cMaxRegexHistory && !IgnoreRegexStr[i].empty() && IgnoreRegexStr[i] != newRegex; ++i)
        ;

    if (i < cMaxRegexHistory)
        --i;
    else
        i = cMaxRegexHistory - 2;

    for (; i >= 0; --i)
        IgnoreRegexStr[i + 1] = std::move(IgnoreRegexStr[i]);

    IgnoreRegexStr[0] = std::move(newRegex);
}
