// CPCSyntaxError GUI — the desktop shell.
//
// A main menu bar across the top carries every option, in fly-out submenus. Every panel
// is its own window in a DockSpace over the main viewport: resizable, dockable, tabbable,
// and able to float out of the main window into an OS window of its own (Dear ImGui's
// docking branch, multi-viewport). The emulated screen is one of those windows too. The
// layout persists in cpcse_layout.ini next to the executable; Window > Reset layout
// rebuilds the default one.
//
// The menu bar and the windows are grouped the same way, by what they are about:
//   Machine     what the machine IS: model, RAM, the video chips (CRTC, Gate Array,
//               monitor set), control, ROMs
//   Media       what is in it: drives, tape (and the deck's options), cartridge, snapshots
//   Video       how the picture is presented: tube, renderer, scaling, CRT effect
//   Audio       sound, and a DAC on the printer port
//   Input       keyboard layout, joystick, mouse, lightgun, the Plus analogue port
//   Expansions  what is plugged into the back: M4, Symbiface, the printer port, GFX9000
//   Tools       CSL scripts, printer output, GFX9000 output, assembler
//   (Settings is one window holding Video, Audio, Input and Expansions)
//   Screen      the picture
//   CPU, Disassembly, Memory, Breakpoints        the debugger (gui_debugger.h)
//   Video/Audio & I/O internals, Assembler (gui_debug_views.cpp, gui_assembler.h)
// The settings sections and the Printer / GFX9000 / CSL windows are in gui_panels.cpp.
#pragma once
#include <functional>
#include <map>
#include <memory>
#include <ostream>
#include <set>
#include <unordered_map>
#include <string>
#include <vector>

#include "emuhost.h"
#include "gui_debugger.h"
#include "gui_theme.h"
#include "gui_widgets.h"
#include "core/cpr_loader.h"
#include "core/profiler.h"

namespace cpcse {

class AssemblerWindow;
class BasicWindow;
class DskEditorWindow;
class CheatsWindow;
class LogicAnalyserWindow;
class ExpansionPortWindow;
class DevServer;

// What the main loop hands the shell each frame.
struct ShellFrameInfo {
    unsigned screenTexture = 0;   // GL texture holding the emulated screen
    int textureWidth = 0, textureHeight = 0;
    float emuSpeedPct = 0.0f;     // emulated frames vs real time
    float uiFramerate = 0.0f;
    bool soundOpen = false;       // an audio device exists
    float soundQueuedMs = 0.0f;
};

class GuiShell {
public:
    explicit GuiShell(EmuHost& host);
    ~GuiShell();

    // The look: Dear ImGui's dark theme, square windows, the orange accent; DejaVu Sans
    // Mono (embedded) at 15 px times uiScale, and room between things.
    void applyStyle();
    float uiScale = 1.0f;
    // The colours (gui_theme.h): the theme in use, and the one it was as chosen or loaded
    // (each colour's Reset goes back to that). cpcse.ini keeps its base and the colours that
    // differ from it; theme files (.cpctheme) are in themeDir (main.cpp: beside cpcse.ini).
    GuiTheme theme = builtInThemes().front();
    GuiTheme themeChosen = builtInThemes().front();
    std::string themeDir = "themes";
    // os_windows in cpcse.ini: ImGui's multi-viewport (windows and tooltips in OS windows of
    // their own). main.cpp reads it at start; changing it takes effect at the next start.
    bool osWindows = true;
    void loadSettings(const std::map<std::string, std::string>& ini);
    void saveSettings(std::ostream& out) const;

    // A source file dropped on the window (or given another way): .asm/.z80/.s/.inc/.mac into
    // the assembler, .c/.h into the C window, .bas into the BASIC window (text or tokenized),
    // each window opened. False for any other file (the host loads it as media).
    bool openSourceFile(const std::string& path);
    // A file dropped on the window (main.cpp), (x, y) the drop point in ImGui's coordinates: a
    // source file into its editor; a disc dropped on the DSK editor into the editor; any other
    // medium into the machine, and the keys then go to the CPC. A .zip or .rar gives up the first
    // medium inside it. The last disc dropped is kept and comes back at the next start.
    bool dropFile(const std::string& path, float x, float y);
    void restoreLastDrop();                    // main.cpp, once the machine is running
    // The keys to the CPC screen from the next frame (after a drop, or leaving fullscreen).
    void focusCpcScreen() { focusWindowNextFrame = "Screen"; toolFocused = false; }

    // The whole UI for one frame: menu bar, dockspace, every open window, status bar.
    void draw(const ShellFrameInfo& info);

    std::function<void()> toggleFullscreen;   // set by main (it owns the SDL window)
    // Set by main (it owns GL): put `rgba` (0xAABBGGRR, w x h) into texture `slot`,
    // creating or resizing it as needed; returns the texture id. Slot 1 GFX9000, 2 printer.
    std::function<unsigned(int slot, const uint32_t* rgba, int w, int h)> uploadTexture;
    // Set by main (it owns GL): a draw callback after which draws ADD their light (the CRT
    // effect's bloom); ImDrawCallback_ResetRenderState puts the usual blending back. Null:
    // the bloom blends as other draws do.
    ImDrawCallback additiveBlend = nullptr;
    // Set by main (it owns GL): the emulated screen through the advanced CRT filter, into a
    // texture of outW x outH pixels; newFrame moves its rolling lines on. 0: not drawn
    // (the plain picture is drawn instead).
    // `screen` 0 is the CPC's, 1 the GFX9000's (each has its own filter, for its rolling lines);
    // `source` is the picture's texture, sourceW x sourceH, each line `rowStep` rows.
    std::function<unsigned(int screen, unsigned source, int sourceW, int sourceH, int rowStep, int outW, int outH,
                           float pixelScale, bool newFrame, const CrtFilterSettings& settings)> crtFilterRender;
    // ...and one after which draws MULTIPLY what is under them (the CRT effect's slot mask).

    bool quitRequested = false;
    std::unique_ptr<class Updater> updater; // new versions from GitHub (main starts the check)
    bool showUpdate = false;                   // its window (gui_update.cpp)
    bool mouseCaptureRequested = false;        // a click on a picture asks main to grab the mouse
    bool screenHovered = false;               // the mouse is over the emulated picture (Symbiface mouse)
    // Keys go to the CPC unless a debugger or assembler window has the focus.
    bool keyboardToCpc() const { return !toolFocused; }
    // A key pressed on the PC (main.cpp, before it goes to the CPC): true when it is one of the
    // shortcuts that works now (gui_shell_tools.cpp), or a new key being set: not the CPC's.
    bool shortcutTakesKey(int imguiKeyChord) const;
    // Input settings > the joystick keys, "press a key": true when it waited for this key
    // (main.cpp, before anything else sees it). Esc stops; a shortcut's key is refused.
    bool takeJoystickKey(SDL_Scancode sc, int imguiKeyChord);
    // Where the Screen window's picture was drawn last (main-viewport coordinates, the
    // picture and a GFX9000 beside it), and whether in the main window: the recorder's
    // "screen" source reads it back after the frame is drawn.
    float screenRect[4] = { 0, 0, 0, 0 };
    bool screenRectMain = false;
    // F11: the GFX9000 screen's full screen while it has the focus, nothing while a tool
    // window has the keys (the assembler's F11 steps a line), else the main window's.
    // The CPU view's TIMING: the machine's clock counted from a zero the user set (the clock
    // itself runs on: the devices keep time by it), in T-states or NOPs (4 T-states, 1 usec).
    long long timingZero = 0;
    bool timingNops = false;
    bool fullscreenPictureOnly = true;
    // The last disc dropped (its own path: a .dsk, or the .zip it came in) and where it went:
    // "screen" (drive A) or "editor" (the DSK editor). Kept in cpcse.ini (lastdrop, lastdrop_to).
    std::string lastDropPath, lastDropTarget;
    // The medium in a dropped file: the file itself, or the first one in a .zip or .rar, unpacked into
    // the settings folder (unzipped/<zip name>/). "" and why when there is none.
    std::string mediumFromDrop(const std::string& path, std::string& why);
    bool gfxScreenFull = false, gfxScreenFocused = false;
    void f11();
    // External development (devserver.h): the GDB server, the command API, file watching.
    // main() polls it every iteration.
    DevServer& devServer() { return *dev; }

private:
    friend struct GuiShellCheck;              // tools/gui_shell_check draws every section headless
    EmuHost& host;
    FileBrowser browser;
    SaveDialog saver;
    Debugger debugger;
    std::unique_ptr<AssemblerWindow> assembler;   // RASM
    std::unique_ptr<AssemblerWindow> cWindow;     // C programs (SDCC, z88dk)
    std::unique_ptr<BasicWindow> basicWindow;
    std::unique_ptr<DskEditorWindow> dskEditor;
    std::unique_ptr<CheatsWindow> cheats;
    std::unique_ptr<LogicAnalyserWindow> logicAnalyser;
    std::unique_ptr<ExpansionPortWindow> expansionPort;
    std::unique_ptr<DevServer> dev;
    void sectionDevelopment(bool asMenu);   // Settings > External debugging (gui_panels.cpp)
    void sectionUpdates(bool asMenu);       // Settings > Updates (gui_update.cpp)
    void sectionTheme(bool asMenu);         // Settings > Colours and themes (gui_shell_theme.cpp)
    // debugger tools (gui_debug_tools.cpp): watches, memory search, export as RASM source
    struct Watch { std::string expr; int type = 0; int last = -1; double changedAt = -10.0; };
    std::vector<Watch> watches;               // watch.N in cpcse.ini
    char watchInput[64] = {};
    int watchType = 0;
    int watchAddress(const std::string& expr) const;
    void windowWatches();
    void memorySearchContent();
    void memorySearch();
    char memSearchText[128] = {};
    int memSearchKind = 0, memSearchScope = 0;
    bool memSearchAnyCase = true;
    std::vector<int> memSearchHits;
    std::string memSearchWhy;
    void disassemblyExportPopup();
    bool exportOpen = false;
    char exportFrom[8] = "4000", exportTo[8] = "40FF";
    // shell tools (gui_shell_tools.cpp): the command palette, the screen to the clipboard, the
    // keyboard shortcuts window
    bool copyScreenToClipboard();
    struct PaletteCommand { std::string name, keys; std::function<void()> run; };
    std::vector<PaletteCommand> paletteCommands();
    std::vector<PaletteCommand> paletteList;  // made when the palette opens
    void commandPalette();
    bool paletteOpen = false;
    char paletteFilter[128] = {};
    int paletteSelected = 0;
    void windowShortcuts();
    bool showShortcuts = false;
    // CUSTOM SHORTCUTS (user 2026-12-05: "a customizable shortcut system for most commands, at
    // least for reset"). The built-in keys below, each with its default, and any command of the
    // palette: a key each. Saved as key.<id>=<chord> and keycmd.<palette name>=<chord>.
    struct ShortcutKey {
        const char* id; const char* label;
        int defaultChord;                       // ImGuiKeyChord; 0 = none
        bool debuggerOnly;                      // only while a tool window has the keys or the machine is stopped
        bool repeat;                            // held: again and again (rewind)
        std::function<void()> run;
    };
    std::vector<ShortcutKey> shortcutKeys();    // the built-in list (made once)
    std::vector<ShortcutKey> builtinKeys;
    std::map<std::string, int> keyChords;       // id -> chord, where it is not the default
    std::map<std::string, int> commandChords;   // palette command name -> chord
    int chordOf(const ShortcutKey& k) const;
    std::string keyCapture;                     // "" or what is being given a key: "key.<id>" / "keycmd.<name>"
    char shortcutFilter[64] = {};
    void shortcutEditor();                      // the part of the shortcuts window that changes them
    bool debuggerKeysNow() const { return toolFocused || host.paused; }
    char themeFilter[64] = {};
    std::vector<std::pair<std::string, std::string>> themeFiles;   // { name, path } in themeDir
    void scanThemeFiles();
    void useTheme(const GuiTheme& t);       // in use and chosen, applied
    // The Cartridge window's PicoGX part (gui_picogx.cpp): its SD card folder, browsed as the
    // cartridge's menu shows it, and the file to launch.
    void picoGxPanel();
    struct PicoGxListing {
        struct Entry {
            std::string relative, label;
            bool hasInfo;
        };
        std::vector<Entry> folders, files;
        std::string card, dir, autoFlash, last;
        bool available = false, hasLast = false;
        int frame = -1;
    } picoGxListing;
    void refreshPicoGxListing();
    std::string picoGxDir;                  // the folder shown, relative to the card
    std::string picoGxPick;                 // the file picked in it, relative to the card
    std::string picoGxInfo;                 // the picked file's .txt beside it
    char devWatchPath[512] = {}, devWatchAddr[32] = {}, devWatchRun[32] = {}, devWatchCommand[128] = {};
    bool devWatchReset = false;
    bool resetLayout = false;
    bool showStatusBar = true;
    bool showAbout = false;
    bool showImGuiDemo = false;
    bool toolFocused = false, toolFocusedNow = false;

    // Every window the shell can show, by its title (which is also its dock identity).
    struct Panel { const char* title; const char* iniKey; bool open; bool byDefault; };
    std::vector<Panel> panels;
    bool& panelOpen(const char* title);
    bool beginTool(const char* title, ImGuiWindowFlags flags = 0);   // Begin() for a debugger window

    // debugger view state
    int disasmTop = 0;
    bool disasmFollow = true;
    int disasmLastPc = -1;
    char disasmGoto[64] = {0};
    int memView = 0;                 // 0 CPU view, 1 physical RAM, 2 ASIC page, 3 lower ROM, 4 upper ROM, 5 cartridge page
    int memRomSlot = 0, memCartPage = 0;   // the upper ROM / cartridge page shown (views 4, 5)
    bool memAsciiEditing = false;    // typing into the text column at memSelected
    int memTop = 0, memSelected = -1, memEditing = -1;
    bool memFollow = false, memScrollTo = false;
    char memGoto[64] = {0};
    int memGotoShown = -1;                 // the address the box shows (gui_debug_views.cpp)
    int memGotoAddress(const std::string& text) const;
    char memEdit[8] = {0};
    char bpAddress[64] = {0}, bpCondition[128] = {0};
    char wpStart[64] = {0}, wpEnd[64] = {0};
    bool wpRead = false, wpWrite = true;

    void drawMenuBar();
    void drawStatusBar(const ShellFrameInfo& info);
    void buildDefaultLayout(unsigned dockspaceId);
    // A window opened for the first time joins its group: the debugging windows to the
    // right of the screen, the tools below it.
    void placeNewlyOpened(unsigned dockspaceId);
    std::vector<std::string> placedThisSession;
    unsigned groupNode[4] = { 0, 0, 0, 0 };   // the dock node each group opened into
    void handleShortcuts();

    // menus
    void menuFile();
    void menuMachine();
    void machineProfileItems();      // Machine > Machine profiles
    void machineProfileFolderQuestion();   // a profile that would change host folders: ask
    void menuMedia();
    void menuSection(const char* title, void (GuiShell::*section)(bool));
    void menuTools();
    void menuDebug();
    void menuWindow();
    void menuHelp();

    // settings windows (gui_shell.cpp)
    void windowScreen(const ShellFrameInfo& info);
    void screenPicture(const ShellFrameInfo& info);   // the Screen window's inside: the picture and its effects
    // Full screen with the picture alone (fullscreenPictureOnly): one borderless window over
    // the whole display, no menus, panels or status bar; F11 or a double-click goes back.
    void drawFullscreenPicture(const ShellFrameInfo& info);
    double fullscreenHintUntil = 0.0;
    bool fullscreenWas = false;
    void windowMachine();
    void driveCombo(int d, const char* id);  // which drive it is
    void sideCombo(int d, const char* id);   // its side switch
    void driveSwitches();                    // the A/B switch and READY held on
    void windowMedia();                 // the media windows (MEDIA_WINDOWS), each dockable on its own
    // What is in the machine: a window each, tabbed together by default where "Media" was.
    static constexpr const char* MEDIA_WINDOWS[] = { "Discs", "Tape", "Cartridge", "Snapshot" };
    void windowSettings();
    void openAllSettings();
    // The settings sections' windows, in windowSettings()'s order.
    static constexpr const char* SETTINGS_WINDOWS[] = {
        "Video settings", "Audio settings", "Input settings", "Expansions", "External debugging", "Colours and themes", "Updates" };
    // A window to bring to the front as soon as it exists (it may be opened this frame).
    const char* focusWindowNextFrame = nullptr;
    void windowAbout();
    void windowUpdate();                    // gui_update.cpp
    void updateControls();
    void checkForUpdates();
    void sectionRoms(bool asMenu);
    // the quick save slots: a grid of their pictures (the Snapshot window), or menu items
    void quickSlots(bool asMenu, bool save);
    unsigned slotTexture[EmuHost::SLOT_COUNT + 1] = {};
    long slotTextureRevision[EmuHost::SLOT_COUNT + 1] = {};
    unsigned slotPicture(int slot);           // its picture's texture, or 0
    void recentFilesMenu();
    void recordMenu();
    void startRecordingDialog(bool video);

    // settings sections and tool windows (gui_panels.cpp)
    void sectionVideo(bool asMenu);
    void crtFilterItems(bool asMenu);   // the advanced CRT filter's settings, in Video
    // The screen whose scaling, CRT effect and filter Video shows: 0 the CPC's, 1 the GFX9000's.
    int lookScreen = 0;
    ScreenLook& editedLook() { return lookScreen == 1 && host.v9990Enabled ? host.gfxLook : host.cpcLook; }
    void sectionAudio(bool asMenu);
    void sectionInput(bool asMenu);
    void joystickDeviceItems(int port, bool asMenu);
    void joystickSettings();
    void joystickKeySettings();
    int joyKeyLine = -1;                        // the line that waits for a key, or -1
    bool joyKeyAdd = false;
    int joyKeyFrame = 0;                        // the last frame that drew the table
    std::string joyKeyNote;                     // why the last key was refused
    void sectionExpansions(bool asMenu);
    void sectionTape(bool asMenu);
    void tapeDeckControls(bool asMenu);       // counter, time, block, motor, transport buttons
    void printerPortItems(bool asMenu);
    void lightgunItems(bool asMenu);
    void windowPrinter();
    void windowSf3Oled();
    void windowGfx9000();
    void windowUltraboost();             // the Ultraboost card's HDMI output (its own V9990)
    // The GFX9000's picture alone, in a window of its own that can float onto another
    // display; its own full screen covers the display it is on, borderless, on top.
    void windowGfxScreen();
    int gfxScreenMonitor = -1;
    // its place and size before full screen, put back when it leaves (once)
    float gfxRestore[4] = { 0, 0, 0, 0 };
    bool gfxRestorePending = false;
public:
    void toggleGfxScreenFull();
private:
    void windowCslScripts();
    // A ROM a device needs and the ROM folder lacks: fetch it (a URL) or choose it.
    void romPrompt();
    std::string romPromptFor;          // "opl4" / "m4" / "sp0256" while the prompt is up
    std::string romChooseStatus;       // a chosen file that would not fit, for the prompt to show
    void romInstalled(const std::string& key);
    char romUrl[512] = {};
    struct RomFetch;
    std::shared_ptr<RomFetch> romFetch;
    // the lightgun: where the mouse is over the picture, in framebuffer pixels
    void lightgunFromScreen(float ox, float oy, float drawW, float drawH, int texW, int texH);

    // printer / GFX9000 textures
    unsigned printerTexture = 0, gfxTexture = 0;
    // made again only for a new emulated frame, a new size or a new setting
    struct MaskKey {
        uint64_t frame = ~0ull; int w = 0, h = 0; float strength = -1; int stripe = 0; bool turned = false; float blur = 0; bool soft = false;
        bool operator==(const MaskKey& o) const {
            return frame == o.frame && w == o.w && h == o.h && strength == o.strength && stripe == o.stripe && turned == o.turned && blur == o.blur
                && soft == o.soft;
        }
    };
    // ONE SCREEN'S PICTURE THROUGH ITS LOOK (drawThroughLook): what each screen keeps between
    // frames: its softened picture (CRT effect, blur), its picture through the slot mask,
    // the textures they are in, and the frame the filter last drew.
    struct LookState {
        LookState(int blur, int mask) : blurSlot(blur), maskSlot(mask) {}
        int blurSlot, maskSlot;                // uploadTexture slots
        unsigned maskTexture = 0;
        std::vector<uint32_t> maskPixels;
        MaskKey maskKey;
        std::vector<uint32_t> blurPixels;
        unsigned blurTexture = 0;
        uint64_t blurFrame = ~0ull;
        float blurAmount = -1;
        uint64_t filterFrame = ~0ull;
    };
    LookState cpcLookState { 10, 11 }, gfxLookState { 12, 13 };
    struct LookPicture {
        int screen = 0;                        // 0 the CPC's, 1 the GFX9000's
        unsigned texture = 0;
        const uint32_t* pixels = nullptr;      // 0xAABBGGRR, width x height (null: no CPU copy)
        int width = 0, height = 0;
        int rowStep = 1;                       // rows a line, for the filter
        int lines = 0;                         // the picture's lines: the scanlines' spacing
        uint64_t frame = 0;                    // a new picture when this changes
        bool colourTube = true;                // "auto" pattern: a slot mask, else scanlines
    };
    void drawThroughLook(ImDrawList* dl, const ScreenLook& look, LookState& st, const LookPicture& pic,
                         float ox, float oy, float drawW, float drawH);
    unsigned logoTexture = 0;        // the logo (logo_png.h, tools/make_logo_png.py), uploaded once
    bool logoFailed = false;         // its PNG did not decode: the name in text instead
    void drawLogo();
    long long gfxTextureFields = -1;
    unsigned hdmiTexture = 0;            // the Ultraboost's HDMI picture (texture slot 22)
    long long hdmiTextureFields = -1;
    unsigned video9000Texture = 0;
    std::vector<uint32_t> video9000Pixels;
    // The GFX9000's last field in gfxTexture (uploaded when a new one is complete); its
    // picture, or null while its monitor has no signal.
    const V9990Picture* gfxPictureTexture();
    // draws the GFX9000 monitor into a box: its picture through the GFX9000 screen's look
    // (fitted as gfxPictureRect says), or "no signal"
    void drawGfxMonitor(ImDrawList* dl, float x, float y, float w, float h);
    // The shape of the GFX9000's picture on its monitor, width over height (gui_panels.cpp).
    static float gfxPictureAspect(const V9990Picture& pic);
    // Where the GFX9000's picture goes in a box, as the GFX9000 screen's scaling says: its
    // shape kept (integer scaling: each row the same whole number of pixels) or the box filled.
    void gfxPictureRect(float x, float y, float w, float h, float out[4]);
    // The GFX9000 screen window follows the picture at this many times its size (0: free).
    int gfxWindowScale = 0;
    int printerTextureRevision = -1;
    std::string printerTabDevice;     // the printer-port device the Printer window last showed
    // CSL scripts window
    std::string cslScript, cslOut = "screenshots", cslDiskDir;
    int cslCrtc = -1;                 // -1 = as the script says
    bool cslChain = true, cslErrata = true;
    struct CslRun;
    std::shared_ptr<CslRun> cslRun;

    // the code profiler (gui_profiler.cpp)
    void windowProfiler();
    CodeProfiler profiler;
    bool profilerRecording = false;
    std::vector<uint32_t> profilerMap;
    unsigned profilerTexture = 0;

    // the on-screen CPC keyboard (gui_keyboard.cpp)
    void windowCpcKeyboard();
    int keyboardLook = 0;                     // 0 as the machine; 1 464, 2 664, 3 6128, 4 Plus
    int keyboardHeld = -1;                    // row << 3 | bit held by the mouse
    std::set<int> keyboardLatched;            // held by a right click

    // the CRO editor and builder, and the CRO group chooser (gui_cro.cpp)
    void windowCroEditor();
    void croEditorBody();
    struct CroEditor {
        std::vector<CroGroup> groups;
        Bytes rootExtraChunks;
        std::string path;                  // the file it came from or was saved to ("" = none yet)
        int group = -1, rom = -1;          // the selected group and ROM (index)
        bool dirty = false;                // changed since it was opened or saved
        std::string message;
    } cro;
    void croOpen(const std::string& path);
    void croSave(const std::string& path);
    void croAddRomFile(const std::string& path, bool cartridgePages);
    void croImportCartridge(const std::string& path);
    void croRun(int index);

    // the graphics finder (gui_gfx_finder.cpp)
    void windowGraphicsFinder();
    struct GfxFinder {
        int source = 0, lastSource = 0, format = 1, palette = 0;
        int address = 0xc000, widthBytes = 80, height = 200, zoom = 2;
        bool screenLayout = true, cpcShape = true, grid = true;
        bool pixelGrid = true;             // lines between the CPC pixels, from 4 screen pixels a pixel
        int selected = -1;
        // drawing (user 2026-11-17, "as in WinAPE"): the pen chosen, Draw on, and the last pixel
        // painted (in picture pixels, -1 none) so a stroke is joined between frames
        bool draw = false;
        int pen = 1;
        int lastX = -1, lastY = -1;
        // the tools (user 2026-11-17, "add em all"): 0 pen, 1 line, 2 box, 3 filled box, 4 fill.
        // A line or a box goes from where the button went down (anchor) to where it comes up.
        int tool = 0;
        int anchorX = -1, anchorY = -1;
    } gfx;
    // a tile copied (Copy tile), its bytes line after line
    std::vector<uint8_t> gfxClip;
    int gfxClipW = 0, gfxClipH = 0;
    int gfxInkPen = -1;                               // the pen whose ink the popup changes
    int gfxLimit() const;                             // the size of the memory shown
    void gfxStrokeByte(int at, int value);            // a byte of the stroke (kept for undo)
    void gfxEndStroke();                              // the stroke made one undo step
    void gfxInkPopup();
public:
    // for the checks and the window: the selected tile's bytes, and the PNG put into it
    bool gfxCopyTile();
    bool gfxPasteTile();
    std::string gfxImportPng(const std::vector<uint8_t>& file);   // what was done, or why not
    void gfxSetInk(int pen, int value);               // a hardware colour (CPC), or &GRB (Plus)
private:
    std::vector<uint32_t> gfxPixels;
    unsigned gfxFinderTexture = 0;
    int gfxRead(int address) const;
    void gfxWrite(int address, int value, int source = -1);   // into the memory the finder shows (or `source`)
    // Undo for drawing (user 2026-11-17): a stroke is one step, each byte it changed with its
    // value before and after. The history goes when the machine is booted or reset.
    struct GfxEdit { int source = 0, address = 0; uint8_t before = 0, after = 0; };
    struct GfxStroke { std::vector<GfxEdit> edits; };
    std::vector<GfxStroke> gfxUndo, gfxRedo;
    GfxStroke gfxStroke;                              // the stroke being drawn
    std::unordered_map<long long, size_t> gfxStrokeIndex;   // (source, address) -> its edit
    const void* gfxUndoMachine = nullptr;
    uint32_t gfxUndoResets = 0;
    void gfxUndoStroke();
    void gfxRedoStroke();
    int gfxPenCount() const;                          // the pens the format has (2, 4 or 16)
    void gfxPens();                                   // the pens, numbered, in their colours
    int gfxAddress(int start, int x, int y) const;
    uint32_t gfxInk(int pen) const;

    // debugger windows (gui_debug_views.cpp)
    void windowDebugger();          // toolbar, registers, disassembly, breakpoints
    void windowChips();             // CRTC, Gate Array, monitor, ASIC, PSG, PPI, keyboard, disc, tape
    void windowMemory();            // hex editor, memory map
    void cpuContent();
    static std::string timingToFrame(long long tStates);   // TIMING: 19968 NOPs less the count
    void disassemblyContent();
    void breakpointsContent();
    void memoryHexContent();
    void chipTabsVideo();
    void chipTabsIo();
    void discTab();                          // the disc controller and its drives
    float debuggerTopH = -1;
    int memTabRequest = -1;         // 0 Hex, 1 Map: brought to the front, then -1
    bool memMapShown = false;       // the Map tab was drawn (it records only then)
    void debugToolbar();
    // Memory map + GFX9000 internals (gui_memory_views.cpp)
    void memoryMapContent();
    void gfxInternalsTabs();
    int memMapChunk = 0;
    bool memMapRecord = true, memMapLive = false, memMapWrittenCode = false;
    std::vector<uint32_t> memMapPixels;
    int gfxVramZoom = 1;
    int gfxInternalsTab = -1;        // a tab to bring to the front (then -1)
    char gfxVramGoto[16] = {0};
    std::vector<uint32_t> gfxVramPixels;
    void showInDisassembly(int address);
    void showInMemory(int address);
    int disasmPrevious(int address);

    // shared widgets
    void modelItems(bool asMenu);
    void crtcItems(bool asMenu);
    void gateArrayItems(bool asMenu);
    void z80Items(bool asMenu);
    void ramItems(bool asMenu);
    void monitorSetItems(bool asMenu);
    void monitorSyncItems();
    void monitorFrontItems();
};

} // namespace cpcse
