/*
 * Bridge functions linking the pure-C++ Engine to the plugin (Linux port).
 * Engine.cpp declares these as extern; this file provides the implementations
 * by routing through cpSendMessage — the same per-view resolution the rest of
 * the plugin uses (LinuxViewBridge.cpp), including the redirect mechanism
 * (setScintillaRedirect lives in the bridge on this port).
 *
 * Linux port by Andrew Letov, 2026 (GPL v3, as upstream).
 */
#include "NppPluginInterfaceLinux.h"
#include "Scintilla.h"

#include <vector>

extern NppData nppData;

static inline intptr_t sci(int viewNum, unsigned int uMsg, uintptr_t wParam = 0, intptr_t lParam = 0)
{
    return cpSendMessage((viewNum == 0) ? nppData._scintillaMainHandle
                                        : nppData._scintillaSecondHandle,
                         uMsg, wParam, lParam);
}

// --- CallScintilla (used by CompareHelpers.h and Engine.cpp) ---

intptr_t CallScintilla(int viewNum, unsigned int uMsg, uintptr_t wParam, intptr_t lParam)
{
    return sci(viewNum, uMsg, wParam, lParam);
}

// --- Functions declared extern in Engine.cpp ---

intptr_t getLineStart(int view, intptr_t line)
{
    return sci(view, SCI_POSITIONFROMLINE, line, 0);
}

intptr_t getLineEnd(int view, intptr_t line)
{
    return sci(view, SCI_GETLINEENDPOSITION, line, 0);
}

intptr_t getLinesCount(int view)
{
    return sci(view, SCI_GETLINECOUNT, 0, 0);
}

bool isLineEmpty(int view, intptr_t line)
{
    return ((sci(view, SCI_GETLINEENDPOSITION, line, 0) -
             sci(view, SCI_POSITIONFROMLINE, line, 0)) == 0);
}

bool isLineHidden(int view, intptr_t line)
{
    return (sci(view, SCI_GETLINEVISIBLE, line, 0) == 0);
}

bool isLineFolded(int view, intptr_t line)
{
    intptr_t foldParent = sci(view, SCI_GETFOLDPARENT, line, 0);
    return (foldParent >= 0 && sci(view, SCI_GETFOLDEXPANDED, foldParent, 0) == 0);
}

bool getNextLineAfterFold(int view, intptr_t* line)
{
    intptr_t foldParent = sci(view, SCI_GETFOLDPARENT, *line, 0);
    if ((foldParent < 0) || (sci(view, SCI_GETFOLDEXPANDED, foldParent, 0) != 0))
        return false;
    *line = sci(view, SCI_GETLASTCHILD, foldParent, -1) + 1;
    return true;
}

intptr_t getUnhiddenLine(int view, intptr_t line)
{
    return sci(view, SCI_DOCLINEFROMVISIBLE,
               sci(view, SCI_VISIBLEFROMDOCLINE, line, 0), 0);
}

// getText, markTextAsChanged, clearChangedIndicator, clearWindow
// are defined in CompareHelpers.cpp (which Engine.cpp also links against)
