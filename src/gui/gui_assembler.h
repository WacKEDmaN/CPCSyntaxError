// CPCSyntaxError GUI — the built-in assembler: RASM (Edouard BERGE, MIT) itself, linked
// in as a library, with an editor window around it. Being RASM, every directive, macro,
// cruncher and expression it has works as it does from the command line; the only
// difference is where the result goes -- into the running machine's memory.
#pragma once
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <ostream>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "asm_highlight.h"
#include "asm_nops.h"
#include "c_build.h"

struct ImFont;
struct ImGuiInputTextCallbackData;

namespace cpcse {

class EmuHost;
class Debugger;
struct FileBrowser;
struct SaveDialog;

class AssemblerWindow {
public:
    // Two windows: the Assembler (RASM) and C (SDCC / z88dk), each with its own programs.
    enum class Language { Asm, C };
    AssemblerWindow(EmuHost& host, Debugger& debugger, FileBrowser& browser, SaveDialog& saver, Language language = Language::Asm);
    Language language() const { return lang; }
    const char* title() const { return lang == Language::C ? "C" : "Assembler"; }

    void draw(bool* open);
    bool focused = false;                       // the window (or its editor) has focus this frame
    std::function<void(int address)> showInDisassembly;

    void assemble(bool thenRun);                // F9 / Ctrl+F9
    // An assembly and a C build each run on a thread, and draw() takes the result in; this
    // waits for them instead (the checks, which draw no frames).
    void waitForBuild() { if (asmRun) finishAsm(); if (cRun) finishCBuild(); }
    bool building() const { return asmRun != nullptr || cRun != nullptr; }
    void setCToolchain(const CToolchain& t) { ctools = t; }
    const CToolchain& cToolchain() const { return ctools; }
    const std::string& buildLog() const { return cLog; }
    void setSource(const std::string& text) {
        source = text; modified = true; sourceRevision++;
        undoSteps.clear(); redoSteps.clear(); undoText = source; undoReady = true; lastEditTime = -1.0;   // a new text: a new history
        // the text box with the keyboard writes its own copy back: the new text goes in through its callback
        if (editorActiveNow) { editPending = true; editText = source; editSelA = editSelB = 0; selectPending = false; }
        selA = selB = cursorPos = 0; findA = findB = -1;
    }
    const std::string& sourceText() const { return source; }
    size_t undoStepCount() const { return undoSteps.size(); }
    size_t redoStepCount() const { return redoSteps.size(); }
    void setSyntax(int s) { syntax = s; }        // RASM_SYNTAX_*
    int syntaxMode() const { return syntax; }
    const std::string& resultSummary() const { return summary; }
    // The Symbols tab's Kind of a name ("label", "local", "EQU", "variable", "RASM"; "" unknown).
    const char* symbolKindOf(const std::string& name) const { return symbolKindName(symbolKind(name)); }
    float& zoom() { return editorZoom; }        // the editor's text size (Ctrl+wheel)
    bool assembledOk() const { return lastOk; }
    int errorCount() const { return (int)messages.size(); }
    bool errorOnLine(int line) const { return errorLines.count(line) != 0; }
    std::string messageLog() const {
        std::string s;
        for (const auto& m : messages) s += "    [" + m.file + ":" + std::to_string(m.line) + "] " + m.text + "\n";
        return s;
    }
    // the open files: every program's main file and the files it links, a tab each
    int fileCount() const { return (int)tabs.size(); }
    int activeFile() const { return activeTab; }
    std::string filePath(int index) const { return index == activeTab ? path : (index >= 0 && index < (int)tabs.size() ? tabs[(size_t)index].path : std::string()); }
    void showFile(int index) { showTab(index); }
    void newFile();
    void openFile(const std::string& path);
    void saveFile(const std::string& path);
    void requestOpen();
    void requestSave(bool saveAs);

    void loadSettings(const std::map<std::string, std::string>& ini);
    void saveSettings(std::ostream& out) const;

private:
    EmuHost& host;
    Debugger& debugger;
    FileBrowser& browser;
    SaveDialog& saver;
    Language lang;
    std::string key(const char* name) const { return std::string(lang == Language::C ? "c_" : "asm_") + name; }

    // RASM on a thread: what it needs is copied in, what it gives is copied out, and draw()
    // (or waitForBuild) takes it in on the UI thread. One assembly at a time (asmLock in
    // gui_assembler.cpp: RASM has global state, and the folder it reads from is the process's).
    struct AsmRun {
        std::thread worker;
        std::mutex lock;
        bool done = false, thenRun = false;
        int program = 0;                        // the program assembled: its messages go to its tabs
        std::string source, path, notSaved;
        int syntax = 0;
        std::string rasmProgram;                // "" = the built-in RASM; else a separate rasm (rasm_external.h)
        std::string programFault;               // what the separate rasm said when it stopped with no error line
        int ret = -1, fatal = 0, run = -1, start = -1;
        std::vector<uint8_t> out;
        struct Error { int line = 0; std::string file, text; };
        std::vector<Error> errors;
        std::vector<std::pair<std::string, int>> symbols;
        std::unordered_map<std::string, int> symbolKinds;   // name -> RASM_SYMBOL_* (the built-in RASM only)
        // file empty: memory, through the RAM configuration; else WinAPE's WRITE / SAVE file,
        // on drive A's disc (direct) or in the source's folder
        ~AsmRun() { if (worker.joinable()) worker.join(); }
    };
    std::shared_ptr<AsmRun> asmRun;
    void finishAsm();
    // A WinAPE WRITE / SAVE file: on drive A's disc (direct, with an AMSDOS header) or beside
    // the source. "" or why not.
    int mainOfProgram(int program) const;       // its main file's tab, -1 if it was closed

    // The open files, one tab each. Several PROGRAMS can be open: each has its main file (the
    // one assembled or built) and the files it links (INCLUDE / READ, found and opened by
    // themselves), in tabs after it. F9 builds the program of the tab on show, and only it.
    // The active tab's text is edited in place in source / path / modified / lineCount
    // below, and put back into its Tab when another tab is shown.
    // UNDO AND REDO (user 2026-11-17). Dear ImGui's own undo forgets everything when the text
    // box loses the focus (F9, a click in the messages), so each tab keeps its own history:
    // the text before each step. Typing in one run (no pause of a second, no space or new
    // line before it, the same kind: typed or deleted) is one step; a paste, a cut, a
    // replaced selection is one step each. Ctrl+Z, Ctrl+Y / Ctrl+Shift+Z, the toolbar, and the
    // right-click menu. At most UNDO_STEPS steps and UNDO_BYTES of text a tab.
    // THE NOP COLUMN (assembler only; asm_nops.h): each line's cost, kept by the line's text.
    bool showNops = true;                        // <key>nops in cpcse.ini
    float editorZoom = 1.0f;                     // the editor's text size (Ctrl+wheel); <key>zoom in cpcse.ini
    std::unordered_map<std::string, LineNops> nopCache;
    const LineNops& nopsOfLine(int line);        // line from 0, after indexLines()
    struct UndoStep { std::string text; int cursor = 0; };
    static constexpr size_t UNDO_STEPS = 500, UNDO_BYTES = 64u << 20;
    std::vector<UndoStep> undoSteps, redoSteps;  // the tab on show (each Tab keeps its own)
    std::string undoText;                        // the text as the last edit left it
    bool undoReady = false;                      // undoText is this tab's (set on the first frame)
    double lastEditTime = -1.0;
    int lastEditKind = 0;                        // +1 a character typed, -1 one deleted, 0 more
    bool lastEditBoundary = false;               // the character typed was a space or a new line
    bool editorActiveNow = false;                // the text box has the keyboard this frame
    bool historyPending = false, historyApplied = false;
    UndoStep historyStep;                        // put in by the text box's callback
    void recordEdit(int cursorBefore);
    void undoEdit();
    void redoEdit();
    void applyHistory(UndoStep step);
    void historyDone(int cursor);
    struct Tab {
        std::string source, path; bool modified = false; int lineCount = 1;
        std::vector<UndoStep> undo, redo;        // its history while another tab is on show
        int program = 0;                        // the program it belongs to
        bool isMain = true;                     // its main file (else a file it links)
        int uid = 0;                            // the tab's own identity in the tab bar
    };
    std::vector<Tab> tabs;
    int activeTab = 0;                          // -1 for a moment, after the shown tab was closed
    int selectTab = -1;                         // show this tab next frame
    int nextProgram = 1, nextUid = 1;
    int closeRequest = -1;                      // the uid of an edited tab whose close waits for an answer
    void storeActive();
    void showTab(int index);
    void activate(int index);                   // shows the tab, whatever was on show
    int insertTab(Tab t, int pos);              // the indices after it move on
    void removeTabs(int program, int uid);      // a program's tabs (uid < 0), or one tab
    void closeTab(int index);
    int mainOf(int index) const;                // the main file's tab of the tab's program
    int mainTab() const { return mainOf(activeTab); }
    int activeProgram() const { return activeTab >= 0 && activeTab < (int)tabs.size() ? tabs[(size_t)activeTab].program : 0; }
    bool programModified(int program) const;
    std::string tabPath(int index) const;       // the active tab's own copy when it is that tab
    std::string tabSource(int index) const;
    bool tabModified(int index) const;
    // the tab of a file rasm or SDCC named, among the program's tabs (-1: the shown one's); -1 = none
    int tabFor(const std::string& file, int program = -1) const;
    std::vector<std::string> linkedFiles(const std::string& text, const std::string& fromPath) const;
    void openLinked(const std::string& text, const std::string& fromPath, int depth);
    void refreshErrorLines();

    std::string source;
    std::string path;                           // "" = never saved
    bool modified = false;
    int syntax = 0;                             // RASM_SYNTAX_*
    bool brkLabels = true;                      // BRK labels become breakpoints, as rasm -eb
    // A SEPARATE RASM PROGRAM (a rasm executable from its GitHub): "" = the built-in RASM. A new
    // RASM release then needs no new build of this program (rasm_external.h).
    std::string rasmProgram;
    std::string rasmProgramVersion;             // its first output line, read when it is chosen
    int lastStart = -1, lastRun = -1, lastLength = 0;
    int lineCount = 1;

    struct Message { int line = 0; std::string file; std::string text; bool inEditor = false; int tab = -1; };
    std::vector<Message> messages;
    std::set<int> errorLines;
    std::vector<std::pair<std::string, int>> symbols;
    // What each symbol is, for the Symbols tab's Kind column: label, local, EQU, variable, or
    // RASM's own (PI, ASSEMBLER_RASM). Empty after a C build or a separate rasm program.
    std::unordered_map<std::string, int> symbolKinds;
    int symbolKind(const std::string& name) const { const auto k = symbolKinds.find(name); return k == symbolKinds.end() ? -1 : k->second; }
    static const char* symbolKindName(int kind) {
        static const char* const names[] = { "label", "local", "EQU", "variable", "RASM" };
        return kind >= 0 && kind < 5 ? names[kind] : "";
    }
    std::string summary = "Nothing assembled yet.";
    bool lastOk = false;
    char symbolFilter[64] = {0};
    // The height of the Messages / Symbols / Build log part under the editor (<key>result_height
    // in cpcse.ini). 0: the start value, 28% of the window. The bar above it changes it.
    float resultHeight = 0.0f;

    // Syntax colouring (asm_highlight.h): the text box draws its text invisibly and the
    // coloured spans are drawn over it, so editing, selection and undo stay ImGui's own.
    bool highlight = true;
    AsmColours colours = defaultAsmColours();
    uint64_t sourceRevision = 0, indexedRevision = ~0ull;
    bool indexedC = false;                      // the line index was made with C's comment rules
    std::vector<int> lineStarts;                // offset of each line in `source`
    std::vector<uint8_t> lineInComment;         // the line starts inside /* */
    void indexLines();
    void drawHighlighted(const char* childName, float lineH, float editorH);
    void coloursPopup();

    // C (c_build.h): a main file ending .c is built with SDCC, and CPCtelera's library when
    // its folder is set, instead of rasm. The build runs on a thread; draw() takes its
    // result in when it is done.
    CToolchain ctools;
    bool cMode() const;
    bool cSyntax() const;                       // colour the shown file as C (.c / .h)
    struct CRun {
        std::thread worker;
        std::mutex lock;
        std::string progress;
        bool done = false, thenRun = false, assetsOnly = false;
        int program = 0;                        // the program built: its messages go to its tabs
        CBuildResult result;
        ~CRun() { if (worker.joinable()) worker.join(); }
    };
    std::shared_ptr<CRun> cRun;
    std::string cLog;                           // the last build's commands and what they printed
    void pageForRun(int start, int length);     // the ROMs over the program paged out before it runs
    void startCBuild(bool thenRun, bool assetsOnly = false);   // assetsOnly: "Convert assets"
    void finishCBuild();
    void insertBuiltDisc(const CBuildResult& res);
    void cSettingsPopup();
    void rasmSettingsPopup();

    // C lines in the debugger (Debugger::sourceLines, from the build's .rst listings): the
    // line at a stopped PC is marked and shown (its file opened in a tab if need be); a
    // click on a line number toggles a breakpoint on that line's first address; F11 / F10 /
    // Shift+F11 step a line, over a line, out of the function.
    std::map<std::pair<std::string, int>, int> lineFirstAddress;   // (canonical file, line) -> address
    std::map<std::string, std::string> lineFileKey;                // table file name -> canonical
    int followPc = -1;                          // the stopped PC last shown
    int scrollToLine = -1;                      // bring this line into view next frame
    void setCLines(const std::vector<CSourceLine>& lines);
    int openFileTab(const std::string& file);   // the file's tab, opened if need be; -1 if unreadable
    void followStoppedLine();

    int gotoLine = -1;                          // move the editor's cursor here next frame
    static int editorCallback(ImGuiInputTextCallbackData* data);

    // EDITING TOOLS (gui_assembler_edit.cpp; user 2026-11-17 "add em all"): find and replace
    // (Ctrl+F, Ctrl+H, F3, Shift+F3), go to a definition (F12, Ctrl+click) and the Labels tab,
    // a comment on or off for the selected lines (Ctrl+/), and Tab / Shift+Tab to move the
    // selected lines in or out. Each change of the text is one undo step.
    bool findOpen = false, replaceOpen = false, findFocus = false;
    char findText[256] = {0}, replaceText[256] = {0};
    bool findCase = false, findWord = false;
    int findA = -1, findB = -1;                 // the match on show (byte offsets in source), -1: none
    std::string findMessage;
    int selA = 0, selB = 0;                     // the editor's selection, as the callback last saw it
    bool editPending = false, editApplied = false, selectPending = false, swallowTab = false;
    std::string editText;                       // a whole-text change for the text box with the keyboard
    int editSelA = 0, editSelB = 0;             // the selection after it (or after selectPending)
    bool focusEditor = false;                   // give the text box the keyboard next frame
    void findBar();
    void editorKeys();                          // Ctrl+/, Tab, Shift+Tab, F12: while the text box has the keyboard
    std::vector<std::pair<int, int>> matches() const;
    void showMatch(int a, int b);
    void select(int a, int b);
    void changeText(std::string text, int a, int b);   // one undo step; then the selection a..b
    std::string wordAt(int pos) const;
    void drawFindMatches(const char* childName, float lineH, float editorH);
    void labelsTab();
    char labelFilter[64] = {0};
    std::string menuWord;                       // the name under the mouse when the right-click menu opened
public:
    struct Definition { std::string name; int line = 0; std::string kind; };
    // the names the shown file defines (labels, EQU, macros; in C functions, #define, globals)
    std::vector<Definition> definitions() const;
    // for the checks and the keys
    void setFind(const std::string& what, const std::string& with, bool matchCase, bool wholeWord);
    bool findNext(bool backward);               // selects the next match after the selection
    bool replaceOne();                          // the match selected replaced, then the next one found
    int replaceAll();                           // how many were replaced (one undo step)
    void toggleComment();                       // the lines of the selection
    void indentLines(bool out);
    bool goToDefinition(const std::string& word);
    void setSelection(int a, int b) { select(a, b); }
    void openFind(bool replace) { findOpen = true; findFocus = true; replaceOpen = replace; }
    int selectionStart() const { return selA; }
    int selectionEnd() const { return selB; }
    int matchStart() const { return findA; }
    const std::string& findStatus() const { return findMessage; }
    const char* findWhat() const { return findText; }
    int pendingLine() const { return gotoLine; }
private:

    // Run to cursor (Ctrl+F10): the machine runs, past every breakpoint, to the first code
    // of the cursor's line (or of the first line after it with code). C: from the line
    // table. Assembly: the main file assembled again aside (nothing loaded) with
    // "__cpcse_cursor__ equ $" before the cursor's line, whose value is the address.
    int cursorPos = 0;                          // the editor's cursor, a byte offset in `source`
    // Mouse-over (once built and in memory): a name under the mouse shows its address and
    // what memory holds there (its size from the listings when known: a byte, a word, a
    // long, or the bytes); in assembly a register shows its value. The right-click menu runs
    // to the line under the mouse.
    std::map<std::string, int> symbolSizes;    // from the C build's listings
    int menuLine = -1;                          // the line the right-click menu is for
    bool wordUnderMouse(const char* childName, float lineH, std::string& word, int& line);
    void symbolTooltip(const std::string& word);
    void runToLine(int line);
public:
    void runToCursor();
    // for the checks: the tooltip's text for a word, as the mouse-over would show it ("" = none)
    std::string hoverText(const std::string& word);
    void setCursorLine(int line);               // for the checks: the cursor to a line's start
private:
    int asmLineAddress(int line, std::string& why);
    // Whether the built program has been started (Build + run, or a Run to cursor that
    // started it) since it was built; else Run to cursor starts it first. The bytes of the
    // last C build, to start it as Build + run does.
    bool programStarted = false;
    std::vector<uint8_t> lastBytes;
    std::string lastCartridge;                  // ...or its .cpr, for a cartridge project
    bool pcInProgram() const;                   // the PC in the program's RAM (no ROM over it)
    std::string startForRun();                  // starts the program as Build + run does; how, or "" if it cannot
    std::string displayName() const;
};

} // namespace cpcse
