#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <mmsystem.h>

#include <string>
#include <vector>
#include <fstream>
#include <sstream>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <ctime>

#include <MidiFile/MidiFile.h>

#pragma comment(linker,"\"/manifestdependency:type='win32' \
name='Microsoft.Windows.Common-Controls' version='6.0.0.0' \
processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "kernel32.lib")
#pragma comment(lib, "winmm.lib")

static constexpr int KEY_COUNT = 36;
static constexpr int BASE_PITCH = 36;

static constexpr UINT_PTR TIMER_PLAYBACK = 1;
static constexpr UINT_PTR TIMER_POLL = 2;

static constexpr int BTN_OPEN = 100;
static constexpr int BTN_PLAY = 101;
static constexpr int BTN_STOP = 102;
static constexpr int BTN_SELECT_WIN = 103;
static constexpr int BTN_REFRESH = 104;
static constexpr int STATIC_WIN = 110;
static constexpr int STATIC_TIME = 111;
static constexpr int STATIC_STATUS = 112;

static int keyList[KEY_COUNT] = {
    188, 76, 190, 186, 191, 73, 57, 79, 48, 80, 189, 219,
     90, 83,  88,  68,  67, 86, 71, 66, 72, 78, 74,  77,
     81, 50,  87,  51,  69, 82, 53, 84, 54, 89, 55,  85
};

enum class NOTEType { NOTE_ON = 1, NOTE_OFF = 0 };

struct NOTE {
    int pitch = 0;
    float time = 0.0f;
    int color = 0;
    NOTEType type = NOTEType::NOTE_ON;
    NOTE() = default;
    NOTE(int p, float t, NOTEType ty, int c) : pitch(p), time(t), type(ty), color(c) {}
};

struct NOTEL {
    int pitch = 0;
    float stime = 0.0f;
    float etime = 0.0f;
    int color = 0;
    NOTEL() = default;
    NOTEL(int p, float s, float e, int c) : pitch(p), stime(s), etime(e), color(c) {}
};

static bool operator==(const NOTE& a, const NOTE& b) {
    return a.pitch == b.pitch && a.time == b.time && a.type == b.type;
}

static void addNote(std::vector<NOTE>& notes, const NOTE& note) {
    for (size_t i = 0; i < notes.size(); i++) {
        if (note.time < notes[i].time) {
            notes.insert(notes.begin() + i, note);
            return;
        }
    }
    notes.push_back(note);
}

static int pitchCorrection(int pitch) {
    if (pitch < BASE_PITCH) return pitch % 12 + BASE_PITCH;
    if (pitch > 71) return pitch % 12 + 60;
    return pitch;
}

static void removeDuplicates(std::vector<NOTE>& vec) {
    for (size_t i = 0; i < vec.size(); ++i)
        for (size_t j = i + 1; j < vec.size(); ++j)
            if (vec[i] == vec[j]) {
                vec.erase(vec.begin() + j);
                --j;
            }
}

struct AppState {
    std::vector<NOTE> notes;
    std::vector<NOTEL> notel;
    float totalTime = 0.0f;

    HWND targetWindow = NULL;
    wchar_t targetWindowName[256] = {};

    wchar_t currentFilePath[1024] = {};
    bool hasFile = false;

    bool isPlaying = false;
    bool isPaused = false;
    int noteIndex = 0;
    long long elapsedMs = 0;
    long long startTick = 0;
    long long pauseElapsed = 0;

    int downKey[KEY_COUNT] = {};
    int KeyColor[KEY_COUNT] = {};

    bool seeking = false;
};

static AppState g_state;
static HWND g_hwndMain = NULL;
static bool g_selectActive = false;
static HWND g_selectedHwnd = NULL;
static bool g_f10WasDown = false;
static bool g_f11WasDown = false;

static LRESULT CALLBACK SelectMouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode >= 0 && g_selectActive &&
        (wParam == WM_LBUTTONDOWN || wParam == WM_RBUTTONDOWN)) {
        MSLLHOOKSTRUCT* hs = (MSLLHOOKSTRUCT*)lParam;
        HWND root = GetAncestor(WindowFromPoint(hs->pt), GA_ROOT);
        if (root && root != g_hwndMain) {
            wchar_t cls[256] = {}, myCls[256] = {};
            GetClassNameW(root, cls, 256);
            GetClassNameW(g_hwndMain, myCls, 256);
            if (wcscmp(cls, myCls) != 0) {
                g_selectedHwnd = root;
                g_selectActive = false;
                PostMessage(g_hwndMain, WM_NULL, 0, 0);
            }
        }
    }
    return CallNextHookEx(NULL, nCode, wParam, lParam);
}

static std::string wideToUtf8(const wchar_t* wstr) {
    int len = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, NULL, 0, NULL, NULL);
    if (len <= 0) return {};
    std::string result(len - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, &result[0], len, NULL, NULL);
    return result;
}

static std::wstring utf8ToWide(const char* str) {
    int len = MultiByteToWideChar(CP_UTF8, 0, str, -1, NULL, 0);
    if (len <= 0) return {};
    std::wstring result(len - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str, -1, &result[0], len);
    return result;
}

static std::wstring getWindowText(HWND hWnd) {
    if (!hWnd || !IsWindow(hWnd)) return {};
    int len = GetWindowTextLengthW(hWnd);
    if (len <= 0) return {};
    std::wstring title(len + 1, L'\0');
    GetWindowTextW(hWnd, &title[0], len + 1);
    title.resize(len);
    return title;
}

static std::wstring getWindowClass(HWND hWnd) {
    wchar_t buf[256] = {};
    GetClassNameW(hWnd, buf, 256);
    return buf;
}

static int pitchToKey(int pitch) {
    if (pitch < BASE_PITCH || pitch > 71) return 0;
    return keyList[pitch - BASE_PITCH];
}

static void sendKeyDown(int key) {
    if (g_state.targetWindow) {
        PostMessage(g_state.targetWindow, WM_KEYUP, key, 0);
        PostMessage(g_state.targetWindow, WM_KEYDOWN, key, 0);
    }
}

static void sendKeyUp(int key) {
    if (g_state.targetWindow) {
        PostMessage(g_state.targetWindow, WM_KEYUP, key, 0);
    }
}

static void releaseAllKeys() {
    for (int i = 0; i < KEY_COUNT; i++) {
        sendKeyUp(pitchToKey(i + BASE_PITCH));
        g_state.downKey[i] = 0;
        g_state.KeyColor[i] = 0;
    }
}

static std::vector<NOTE> parsePlayMidiFile(const wchar_t* filename) {
    std::vector<NOTE> notes;
    smf::MidiFile midifile;
    {
        std::ifstream input(filename, std::ios::binary);
        if (!input.is_open()) return notes;
        midifile.read(input);
    }
    midifile.doTimeAnalysis();
    midifile.linkNotePairs();
    for (int track = 0; track < midifile.getTrackCount(); track++) {
        for (int event = 0; event < midifile.getEventCount(track); event++) {
            auto& ev = midifile.getEvent(track, event);
            if (ev.isNoteOn()) {
                NOTE note;
                note.pitch = pitchCorrection(ev[1] - 12);
                note.time = (float)midifile[track][event].seconds;
                note.type = NOTEType::NOTE_ON;
                note.color = track * 30;
                addNote(notes, note);
            } else if (ev.isNoteOff()) {
                NOTE note;
                note.pitch = pitchCorrection(ev[1] - 12);
                note.time = (float)midifile[track][event].seconds;
                note.type = NOTEType::NOTE_OFF;
                note.color = track * 30;
                addNote(notes, note);
            }
        }
    }
    return notes;
}

static std::vector<NOTEL> linkNotes(const std::vector<NOTE>& notes, float ts = -1, float te = -1) {
    float noteUD[KEY_COUNT];
    for (auto& v : noteUD) v = -1.0f;

    std::vector<NOTEL> notel;
    size_t rangeS = 0;
    size_t rangeE = notes.size();
    if (ts >= 0 && te >= 0) {
        for (size_t i = 0; i < notes.size(); i++)
            if (notes[i].time >= ts - 2) { rangeS = i; break; }
        for (size_t i = notes.size(); i-- > 0; )
            if (notes[i].time <= te + 2) { rangeE = i + 1; break; }
    }

    for (size_t i = rangeS; i < rangeE; i++) {
        const auto& n = notes[i];
        int idx = pitchCorrection(n.pitch) - BASE_PITCH;
        if (idx < 0 || idx >= KEY_COUNT) continue;
        if (n.type == NOTEType::NOTE_ON) {
            if (noteUD[idx] < 0) {
                noteUD[idx] = n.time;
            } else {
                notel.emplace_back(n.pitch, noteUD[idx], n.time, n.color);
                noteUD[idx] = n.time;
            }
        } else if (n.type == NOTEType::NOTE_OFF && noteUD[idx] >= 0) {
            notel.emplace_back(n.pitch, noteUD[idx], n.time, n.color);
            noteUD[idx] = -1.0f;
        }
    }
    return notel;
}

static bool loadMidiFile(const wchar_t* path) {
    g_state.notes = parsePlayMidiFile(path);
    if (g_state.notes.empty()) return false;
    g_state.notel = linkNotes(g_state.notes);
    g_state.totalTime = g_state.notes.back().time;
    g_state.hasFile = true;
    wcscpy_s(g_state.currentFilePath, path);
    g_state.isPlaying = false;
    g_state.isPaused = false;
    g_state.noteIndex = 0;
    g_state.elapsedMs = 0;
    return true;
}

static void startPlayback() {
    if (!g_state.hasFile || !g_state.targetWindow || !g_hwndMain) return;
    releaseAllKeys();
    g_state.noteIndex = 0;
    g_state.elapsedMs = 0;
    g_state.isPlaying = true;
    g_state.isPaused = false;
    g_state.startTick = GetTickCount64();
    timeBeginPeriod(1);
    SetTimer(g_hwndMain, TIMER_PLAYBACK, 10, NULL);
}

static void stopPlayback(HWND hwnd) {
    KillTimer(hwnd, TIMER_PLAYBACK);
    g_state.isPlaying = false;
    g_state.isPaused = false;
    g_state.noteIndex = 0;
    g_state.elapsedMs = 0;
    releaseAllKeys();
    timeEndPeriod(1);
    InvalidateRect(hwnd, NULL, TRUE);
}

static void pausePlayback(HWND hwnd) {
    if (!g_state.isPlaying) return;
    if (!g_state.isPaused) {
        g_state.isPaused = true;
        g_state.pauseElapsed = g_state.elapsedMs;
        KillTimer(hwnd, TIMER_PLAYBACK);
    } else {
        g_state.isPaused = false;
        g_state.startTick = GetTickCount64() - g_state.pauseElapsed;
        g_state.elapsedMs = g_state.pauseElapsed;
        SetTimer(hwnd, TIMER_PLAYBACK, 10, NULL);
    }
}

static bool isBlackKey(int pitch) {
    int n = pitch % 12;
    return n == 1 || n == 3 || n == 6 || n == 8 || n == 10;
}

static int getKeyX(int pitch, int keyboardX, int keyboardW) {
    int oct = (pitch - BASE_PITCH) / 12;
    int k = (pitch - BASE_PITCH) % 12;
    float octW = (float)keyboardW / 3.0f;
    float whiteW = octW / 7.0f;

    if (isBlackKey(pitch)) {
        float blackW = whiteW * 0.6f;
        static const float blackCenters[] = { 1.0f, 2.0f, 4.0f, 5.0f, 6.0f };
        static const int bmap[] = { -1, 0, -1, 1, -1, -1, 2, -1, 3, -1, 4, -1 };
        int bi = bmap[k];
        float cx = (float)keyboardX + oct * octW + blackCenters[bi] * whiteW;
        return (int)(cx - blackW / 2);
    } else {
        static const int wmap[] = { 0, -1, 1, -1, 2, 3, -1, 4, -1, 5, -1, 6 };
        int wi = wmap[k];
        return (int)((float)keyboardX + oct * octW + wi * whiteW);
    }
}

static int getKeyWidth(int pitch, int keyboardW) {
    float octW = (float)keyboardW / 3.0f;
    float whiteW = octW / 7.0f;
    if (isBlackKey(pitch)) return (int)(whiteW * 0.6f);
    return (int)whiteW;
}

struct ThemeColors {
    COLORREF bg = RGB(32, 32, 32);
    COLORREF bgLight = RGB(44, 44, 44);
    COLORREF bgLighter = RGB(56, 56, 56);
    COLORREF text = RGB(220, 220, 220);
    COLORREF textDim = RGB(140, 140, 140);
    COLORREF accent = RGB(0, 120, 212);
    COLORREF accentLight = RGB(0, 150, 255);
    COLORREF border = RGB(60, 60, 60);
    COLORREF whiteKey = RGB(240, 240, 240);
    COLORREF blackKey = RGB(30, 30, 30);
    COLORREF playhead = RGB(255, 80, 80);
    COLORREF progressBg = RGB(60, 60, 60);
    COLORREF progressFg = RGB(0, 150, 255);
    COLORREF timelineBg = RGB(50, 50, 50);
};

static ThemeColors g_clr;

static COLORREF hslToRgb(float h, float s, float l) {
    float c = (1.0f - fabsf(2.0f * l - 1.0f)) * s;
    float x = c * (1.0f - fabsf(fmodf(h / 60.0f, 2) - 1.0f));
    float m = l - c / 2.0f;
    float r, g, b;
    if (h < 60) { r = c; g = x; b = 0; }
    else if (h < 120) { r = x; g = c; b = 0; }
    else if (h < 180) { r = 0; g = c; b = x; }
    else if (h < 240) { r = 0; g = x; b = c; }
    else if (h < 300) { r = x; g = 0; b = c; }
    else { r = c; g = 0; b = x; }
    return RGB((int)((r + m) * 255), (int)((g + m) * 255), (int)((b + m) * 255));
}

struct ButtonTheme {
    COLORREF bg = RGB(56, 56, 56);
    COLORREF bgHover = RGB(70, 70, 70);
    COLORREF bgPressed = RGB(40, 40, 40);
    COLORREF text = RGB(220, 220, 220);
    COLORREF accent = RGB(0, 120, 212);
    COLORREF accentHover = RGB(0, 140, 255);
    COLORREF border = RGB(80, 80, 80);
};

static void drawButton(HDC hdc, int x, int y, int w, int h, const wchar_t* text,
                       bool hover, bool pressed, const ButtonTheme& theme = ButtonTheme()) {
    COLORREF bg = pressed ? theme.bgPressed : (hover ? theme.bgHover : theme.bg);
    HBRUSH brush = CreateSolidBrush(bg);
    HPEN pen = CreatePen(PS_SOLID, 1, theme.border);
    auto oldBrush = SelectObject(hdc, brush);
    auto oldPen = SelectObject(hdc, pen);
    RoundRect(hdc, x, y, x + w, y + h, 4, 4);
    SelectObject(hdc, oldBrush);
    SelectObject(hdc, oldPen);
    DeleteObject(brush);
    DeleteObject(pen);

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, theme.text);
    HFONT hFont = CreateFontW(18, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei");
    auto oldFont = SelectObject(hdc, hFont);
    RECT tr = { x, y, x + w, y + h };
    DrawTextW(hdc, text, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, oldFont);
    DeleteObject(hFont);
}

static void drawPlayhead(HDC hdc, int x, int y, int h, bool hover, bool pressed) {
    const int size = 12;
    int cx = x - size / 2;
    int cy = y + (h - size) / 2;
    COLORREF c = pressed ? g_clr.accent : (hover ? g_clr.accentLight : g_clr.playhead);
    HBRUSH brush = CreateSolidBrush(c);
    HPEN pen = CreatePen(PS_SOLID, 1, c);
    auto oldBrush = SelectObject(hdc, brush);
    auto oldPen = SelectObject(hdc, pen);
    Ellipse(hdc, cx, cy, cx + size, cy + size);
    SelectObject(hdc, oldBrush);
    SelectObject(hdc, oldPen);
    DeleteObject(brush);
    DeleteObject(pen);
}

static RECT g_btnPlayRect = {};
static bool g_hoverPlay = false;
static bool g_pressedPlay = false;

static RECT g_btnStopRect = {};
static bool g_hoverStop = false;
static bool g_pressedStop = false;

static RECT g_btnOpenRect = {};
static bool g_hoverOpen = false;
static bool g_pressedOpen = false;

static RECT g_btnSelWinRect = {};
static bool g_hoverSelWin = false;
static bool g_pressedSelWin = false;

static RECT g_timelineRect = {};
static bool g_hoverTimeline = false;
static bool g_draggingTimeline = false;

static void drawPianoRoll(HDC hdc, int x, int y, int w, int h, long long elapsedMs) {
    HBRUSH bgBrush = CreateSolidBrush(g_clr.bg);
    HPEN nullPen = CreatePen(PS_NULL, 0, 0);
    auto oldBrush = SelectObject(hdc, bgBrush);
    auto oldPen = SelectObject(hdc, nullPen);
    Rectangle(hdc, x, y, x + w, y + h);
    SelectObject(hdc, oldBrush);
    SelectObject(hdc, oldPen);
    DeleteObject(bgBrush);
    DeleteObject(nullPen);

    if (!g_state.hasFile || g_state.notel.empty()) {
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, g_clr.textDim);
        HFONT hFont = CreateFontW(18, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei");
        auto oldFont = SelectObject(hdc, hFont);
        const wchar_t* msg = g_state.hasFile ? L"没有找到音符" : L"请打开一个 MIDI 文件";
        RECT tr = { x, y, x + w, y + h };
        DrawTextW(hdc, msg, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(hdc, oldFont);
        DeleteObject(hFont);
        return;
    }

    float currentTime = elapsedMs / 1000.0f;
    float viewDuration = 4.0f;
    float pixelPerSec = (float)h / viewDuration;

    int baseY = y + h;

    for (const auto& nl : g_state.notel) {
        int idx = pitchCorrection(nl.pitch) - BASE_PITCH;
        if (idx < 0 || idx >= KEY_COUNT) continue;

        float noteStart = nl.stime - currentTime;
        float noteEnd = nl.etime - currentTime;

        if (noteEnd < 0 || noteStart > viewDuration) continue;

        int nx = getKeyX(nl.pitch, x, w);
        int nw = getKeyWidth(nl.pitch, w);
        int ny = baseY - (int)(noteEnd * pixelPerSec);
        int noteBottom = baseY - (int)(noteStart * pixelPerSec);
        if (noteBottom > baseY) noteBottom = baseY;
        int nh = noteBottom - ny;
        if (nh < 1) nh = 1;

        COLORREF nc = hslToRgb((float)(nl.color % 360), 0.6f, 0.5f);
        bool isDown = g_state.downKey[idx] > 0;
        if (isDown) nc = hslToRgb((float)(nl.color % 360), 0.8f, 0.7f);

        HBRUSH nBrush = CreateSolidBrush(nc);
        HPEN nPen = CreatePen(PS_SOLID, 1, RGB(0, 0, 0));
        oldBrush = SelectObject(hdc, nBrush);
        oldPen = SelectObject(hdc, nPen);
        Rectangle(hdc, nx, ny, nx + nw, ny + nh);
        SelectObject(hdc, oldBrush);
        SelectObject(hdc, oldPen);
        DeleteObject(nBrush);
        DeleteObject(nPen);
    }

    if (currentTime >= 0) {
        HPEN playPen = CreatePen(PS_SOLID, 2, g_clr.playhead);
        oldPen = SelectObject(hdc, playPen);
        int playY = baseY - (int)(0 * pixelPerSec);
        MoveToEx(hdc, x, playY, NULL);
        LineTo(hdc, x + w, playY);
        SelectObject(hdc, oldPen);
        DeleteObject(playPen);
    }
}

static void drawKeyboard(HDC hdc, int x, int y, int w, int h) {
    HBRUSH nullBrush = CreateSolidBrush(RGB(20, 20, 20));
    HPEN nullPen = CreatePen(PS_NULL, 0, 0);
    auto oldBrush = SelectObject(hdc, nullBrush);
    auto oldPen = SelectObject(hdc, nullPen);
    Rectangle(hdc, x, y, x + w, y + h);
    SelectObject(hdc, oldBrush);
    SelectObject(hdc, oldPen);
    DeleteObject(nullBrush);
    DeleteObject(nullPen);

    int octW = w / 3;
    int totalOctW = octW * 3;
    int offsetX = x + (w - totalOctW) / 2;
    float whiteW = (float)octW / 7.0f;
    float blackW = whiteW * 0.6f;
    int blackH = h * 3 / 5;

    HPEN whitePen = CreatePen(PS_SOLID, 1, RGB(100, 100, 100));
    static const int whitePitches[] = { 0, 2, 4, 5, 7, 9, 11 };
    for (int oct = 0; oct < 3; oct++) {
        for (int wi = 0; wi < 7; wi++) {
            int pitch = BASE_PITCH + oct * 12 + whitePitches[wi];
            int idx = pitch - BASE_PITCH;
            int kx = (int)(offsetX + oct * octW + wi * whiteW);
            int kw = (int)whiteW;

            bool pressed = g_state.downKey[idx] > 0;
            COLORREF c = pressed ? hslToRgb((float)(g_state.KeyColor[idx] % 360), 0.5f, 0.7f) : g_clr.whiteKey;
            HBRUSH br = CreateSolidBrush(c);
            SelectObject(hdc, br);
            SelectObject(hdc, whitePen);
            Rectangle(hdc, kx, y, kx + kw, y + h);
            SelectObject(hdc, oldBrush);
            DeleteObject(br);
        }
    }

    HPEN blackPen = CreatePen(PS_SOLID, 1, RGB(40, 40, 40));
    static const int blackPitches[] = { 1, 3, 6, 8, 10 };
    static const float blackCenters[] = { 1.0f, 2.0f, 4.0f, 5.0f, 6.0f };
    for (int oct = 0; oct < 3; oct++) {
        for (int bi = 0; bi < 5; bi++) {
            int pitch = BASE_PITCH + oct * 12 + blackPitches[bi];
            int idx = pitch - BASE_PITCH;
            float cx = (float)(offsetX + oct * octW) + blackCenters[bi] * whiteW;
            int kx = (int)(cx - blackW / 2);
            int kw = (int)blackW;

            bool pressed = g_state.downKey[idx] > 0;
            COLORREF c = pressed ? hslToRgb((float)(g_state.KeyColor[idx] % 360), 0.5f, 0.6f) : g_clr.blackKey;
            HBRUSH br = CreateSolidBrush(c);
            SelectObject(hdc, br);
            SelectObject(hdc, blackPen);
            Rectangle(hdc, kx, y, kx + kw, y + blackH);
            SelectObject(hdc, oldBrush);
            DeleteObject(br);
        }
    }

    DeleteObject(whitePen);
    DeleteObject(blackPen);
}

static void drawTimeline(HDC hdc, int x, int y, int w, int h) {
    HBRUSH bgBrush = CreateSolidBrush(g_clr.timelineBg);
    HPEN nullPen = CreatePen(PS_NULL, 0, 0);
    auto oldBrush = SelectObject(hdc, bgBrush);
    auto oldPen = SelectObject(hdc, nullPen);
    RoundRect(hdc, x, y, x + w, y + h, 3, 3);
    SelectObject(hdc, oldBrush);
    SelectObject(hdc, oldPen);
    DeleteObject(bgBrush);
    DeleteObject(nullPen);

    if (!g_state.hasFile || g_state.totalTime <= 0) {
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, g_clr.textDim);
        HFONT hFont = CreateFontW(14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei");
        auto oldFont = SelectObject(hdc, hFont);
        RECT tr = { x, y, x + w, y + h };
        DrawTextW(hdc, L"未加载文件", -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(hdc, oldFont);
        DeleteObject(hFont);
        return;
    }

    float progress = (float)g_state.elapsedMs / 1000.0f / g_state.totalTime;
    if (progress > 1.0f) progress = 1.0f;
    if (progress < 0.0f) progress = 0.0f;

    int progW = (int)((w - 4) * progress);
    if (progW > 0) {
        HBRUSH progBrush = CreateSolidBrush(g_clr.progressFg);
        SelectObject(hdc, progBrush);
        RoundRect(hdc, x + 2, y + 2, x + 2 + progW, y + h - 2, 2, 2);
        SelectObject(hdc, oldBrush);
        DeleteObject(progBrush);
    }

    wchar_t timeText[64];
    int curSec = (int)(g_state.elapsedMs / 1000);
    int totSec = (int)g_state.totalTime;
    swprintf_s(timeText, L"%02d:%02d / %02d:%02d  %d%%",
               curSec / 60, curSec % 60, totSec / 60, totSec % 60,
               (int)(progress * 100));

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, g_clr.text);
        HFONT hFont = CreateFontW(15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei");
        auto oldFont = SelectObject(hdc, hFont);
        RECT tr = { x + 8, y, x + w - 8, y + h };
        DrawTextW(hdc, timeText, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, oldFont);
    DeleteObject(hFont);
}

static void updatePlayButtonText(HWND hwnd) {
    HWND btn = GetDlgItem(hwnd, BTN_PLAY);
    if (btn) {
        if (g_state.isPaused) {
            SetWindowTextW(btn, L"继续");
        } else if (g_state.isPlaying) {
            SetWindowTextW(btn, L"暂停");
        } else {
            SetWindowTextW(btn, L"开始");
        }
    }
    InvalidateRect(hwnd, &g_btnPlayRect, TRUE);
}

static void updateStatusText(HWND hwnd) {
    HWND st = GetDlgItem(hwnd, STATIC_STATUS);
    if (!st) return;
    wchar_t buf[512];
    if (g_state.targetWindow) {
        swprintf_s(buf, L"目标: %s | 文件: %s | %d 个音符",
                   g_state.targetWindowName,
                   g_state.hasFile ? wcsrchr(g_state.currentFilePath, L'\\') + 1 : L"(无)",
                   (int)g_state.notel.size());
    } else {
        swprintf_s(buf, L"目标: (无) | 文件: %s | %d 个音符",
                   g_state.hasFile ? wcsrchr(g_state.currentFilePath, L'\\') + 1 : L"(无)",
                   (int)g_state.notel.size());
    }
    SetWindowTextW(st, buf);
}

static void seekTo(HWND hwnd, int mouseX) {
    float frac = (float)(mouseX - g_timelineRect.left) / (g_timelineRect.right - g_timelineRect.left);
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    long long newElapsed = (long long)(frac * g_state.totalTime * 1000);
    releaseAllKeys();
    g_state.noteIndex = 0;
    for (int i = 0; i < (int)g_state.notes.size(); i++) {
        if (g_state.notes[i].time * 1000 >= newElapsed) {
            for (int j = 0; j < i; j++) {
                if (g_state.notes[j].type == NOTEType::NOTE_ON) {
                    int idx = g_state.notes[j].pitch - BASE_PITCH;
                    if (idx >= 0 && idx < KEY_COUNT) g_state.downKey[idx]++;
                } else {
                    int idx = g_state.notes[j].pitch - BASE_PITCH;
                    if (idx >= 0 && idx < KEY_COUNT) g_state.downKey[idx]--;
                }
            }
            g_state.noteIndex = i;
            break;
        }
    }
    g_state.elapsedMs = newElapsed;
    if (g_state.isPlaying && !g_state.isPaused) {
        g_state.startTick = GetTickCount64() - newElapsed;
    }
    InvalidateRect(hwnd, NULL, TRUE);
}

static LRESULT CALLBACK WindowProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    switch (uMsg) {
    case WM_CREATE: {
        INITCOMMONCONTROLSEX icex = { sizeof(INITCOMMONCONTROLSEX), ICC_STANDARD_CLASSES };
        InitCommonControlsEx(&icex);

        SetTimer(hwnd, TIMER_POLL, 50, NULL);

        HWND btnOpen = CreateWindowW(L"BUTTON", L"打开 MIDI",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            10, 10, 100, 32, hwnd, (HMENU)(INT_PTR)BTN_OPEN, GetModuleHandle(NULL), NULL);

        HWND btnPlay = CreateWindowW(L"BUTTON", L"开始",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            120, 10, 90, 32, hwnd, (HMENU)(INT_PTR)BTN_PLAY, GetModuleHandle(NULL), NULL);

        HWND btnStop = CreateWindowW(L"BUTTON", L"停止",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            220, 10, 90, 32, hwnd, (HMENU)(INT_PTR)BTN_STOP, GetModuleHandle(NULL), NULL);

        HWND btnSelWin = CreateWindowW(L"BUTTON", L"选择窗口",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            320, 10, 120, 32, hwnd, (HMENU)(INT_PTR)BTN_SELECT_WIN, GetModuleHandle(NULL), NULL);

        HWND staticWin = CreateWindowW(L"STATIC", L"窗口: (无)",
            WS_CHILD | WS_VISIBLE | SS_LEFT,
            450, 14, 400, 24, hwnd, (HMENU)(INT_PTR)STATIC_WIN, GetModuleHandle(NULL), NULL);

        HFONT hFont = CreateFontW(18, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei");
        SendMessage(btnOpen, WM_SETFONT, (WPARAM)hFont, TRUE);
        SendMessage(btnPlay, WM_SETFONT, (WPARAM)hFont, TRUE);
        SendMessage(btnStop, WM_SETFONT, (WPARAM)hFont, TRUE);
        SendMessage(btnSelWin, WM_SETFONT, (WPARAM)hFont, TRUE);
        SendMessage(staticWin, WM_SETFONT, (WPARAM)hFont, TRUE);

        BOOL darkMode = TRUE;
        DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkMode, sizeof(darkMode));
        DWM_WINDOW_CORNER_PREFERENCE corner = DWMWCP_ROUND;
        DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));

        return 0;
    }

    case WM_SIZE: {
        int cw = LOWORD(lParam);
        int ch = HIWORD(lParam);

        int toolbarH = 50;
        int keyboardH = 150;
        int timelineH = 36;
        int statusH = 22;
        int rollH = ch - toolbarH - keyboardH - timelineH - statusH - 13;
        if (rollH < 50) rollH = 50;

        int keyboardY = toolbarH + 4 + rollH + 3;
        int timelineY = keyboardY + keyboardH + 3;

        g_timelineRect = { 10, timelineY, cw - 10, timelineY + timelineH };

        HWND staticStatus = GetDlgItem(hwnd, STATIC_WIN);
        if (staticStatus) {
            SetWindowPos(staticStatus, NULL, 480, 14, cw - 490, 24, SWP_NOZORDER);
        }
        return 0;
    }

    case WM_COMMAND: {
        int id = LOWORD(wParam);
        switch (id) {
        case BTN_OPEN: {
            // Stop timer BEFORE opening file dialog to prevent
            // the dialog's modal loop from dispatching WM_TIMER
            KillTimer(hwnd, TIMER_PLAYBACK);
            timeEndPeriod(1);

            wchar_t path[1024] = {};
            OPENFILENAMEW ofn = {};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = hwnd;
            ofn.lpstrFilter = L"MIDI Files (*.mid)\0*.mid\0All Files (*.*)\0*.*\0";
            ofn.lpstrFile = path;
            ofn.nMaxFile = 1024;
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_PATHMUSTEXIST;
            if (GetOpenFileNameW(&ofn)) {
                releaseAllKeys();
                g_state.isPlaying = false;
                g_state.isPaused = false;
                g_state.noteIndex = 0;
                g_state.elapsedMs = 0;
                if (loadMidiFile(path)) {
                    updatePlayButtonText(hwnd);
                    updateStatusText(hwnd);
                    InvalidateRect(hwnd, NULL, TRUE);
                } else {
                    MessageBoxW(hwnd, L"无法加载 MIDI 文件，文件可能为空或已损坏。",
                                L"错误", MB_ICONERROR);
                }
            }
            return 0;
        }

        case BTN_PLAY: {
            if (!g_state.hasFile) {
                MessageBoxW(hwnd, L"请先打开一个 MIDI 文件。", L"提示", MB_OK);
                return 0;
            }
            if (!g_state.targetWindow) {
                MessageBoxW(hwnd, L"请先选择一个目标窗口。", L"提示", MB_OK);
                return 0;
            }
            if (g_state.isPlaying && !g_state.isPaused) {
                pausePlayback(hwnd);
            } else if (g_state.isPaused) {
                pausePlayback(hwnd);
            } else {
                startPlayback();
            }
            updatePlayButtonText(hwnd);
            updateStatusText(hwnd);
            return 0;
        }

        case BTN_STOP:
            stopPlayback(hwnd);
            updatePlayButtonText(hwnd);
            updateStatusText(hwnd);
            InvalidateRect(hwnd, NULL, TRUE);
            return 0;

        case BTN_SELECT_WIN: {
            HHOOK hook = SetWindowsHookExW(WH_MOUSE_LL, SelectMouseProc,
                                           GetModuleHandleW(NULL), 0);
            if (!hook) {
                MessageBoxW(hwnd, L"无法安装鼠标钩子，请重试。",
                            L"错误", MB_ICONERROR);
                return 0;
            }

            g_selectActive = true;
            g_selectedHwnd = NULL;

            SetWindowTextW(hwnd, L"AutoPiano - 点击目标窗口... (Esc 取消)");

            MSG msg;
            while (g_selectActive && GetMessage(&msg, NULL, 0, 0)) {
                if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
                    g_selectActive = false;
                    break;
                }
                TranslateMessage(&msg);
                DispatchMessage(&msg);
            }

            UnhookWindowsHookEx(hook);

            SetWindowTextW(hwnd, L"AutoPiano - Identity V Auto Player");

            if (g_selectedHwnd) {
                g_state.targetWindow = g_selectedHwnd;
                auto name = getWindowText(g_selectedHwnd);
                wcscpy_s(g_state.targetWindowName, name.c_str());
                HWND st = GetDlgItem(hwnd, STATIC_WIN);
                if (st) {
                    std::wstring txt = L"窗口: " + name;
                    SetWindowTextW(st, txt.c_str());
                }
                updateStatusText(hwnd);
            }
            return 0;
        }
        }
        return 0;
    }

    case WM_TIMER: {
        if (wParam == TIMER_POLL) {
            bool f11Down = (GetAsyncKeyState(VK_F11) & 0x8000) != 0;
            bool f10Down = (GetAsyncKeyState(VK_F10) & 0x8000) != 0;

            // F11: edge-triggered stop
            if (f11Down && !g_f11WasDown) {
                g_f11WasDown = true;
                if (g_state.isPlaying) {
                    stopPlayback(hwnd);
                    updatePlayButtonText(hwnd);
                }
            }
            if (!f11Down) g_f11WasDown = false;

            // F10: edge-triggered play/pause/start
            if (f10Down && !g_f10WasDown) {
                g_f10WasDown = true;
                if (g_state.hasFile && g_state.targetWindow) {
                    if (g_state.isPlaying && !g_state.isPaused) {
                        pausePlayback(hwnd);
                    } else if (g_state.isPaused) {
                        pausePlayback(hwnd);
                    } else {
                        startPlayback();
                    }
                    updatePlayButtonText(hwnd);
                }
            }
            if (!f10Down) g_f10WasDown = false;

            return 0;
        }

        if (wParam == TIMER_PLAYBACK) {
            if (!g_state.isPlaying || g_state.isPaused) return 0;
            if (!g_state.hasFile || g_state.notes.empty()) {
                stopPlayback(hwnd);
                updatePlayButtonText(hwnd);
                return 0;
            }

            long long now = GetTickCount64();
            g_state.elapsedMs = now - g_state.startTick;
            if (g_state.elapsedMs < 0) g_state.elapsedMs = 0;

            int notesThisTick = 0;
            while (g_state.noteIndex < (int)g_state.notes.size() && notesThisTick < 4) {
                const auto& note = g_state.notes[g_state.noteIndex];
                if (note.time * 1000.0f > g_state.elapsedMs) break;

                // Check F11 mid-loop like the original console version
                if (GetAsyncKeyState(VK_F11) & 0x8000) {
                    stopPlayback(hwnd);
                    updatePlayButtonText(hwnd);
                    return 0;
                }

                int key = pitchToKey(note.pitch);
                int idx = note.pitch - BASE_PITCH;
                if (idx >= 0 && idx < KEY_COUNT) {
                    if (note.type == NOTEType::NOTE_ON) {
                        sendKeyDown(key);
                        g_state.downKey[idx]++;
                        g_state.KeyColor[idx] = note.color;
                    } else {
                        sendKeyUp(key);
                        g_state.downKey[idx]--;
                    }
                }
                g_state.noteIndex++;
                notesThisTick++;
                if (notesThisTick >= 2 && g_state.noteIndex < (int)g_state.notes.size()) {
                    const auto& nextNote = g_state.notes[g_state.noteIndex];
                    if (nextNote.time * 1000.0f <= g_state.elapsedMs) {
                        Sleep(2 + (rand() % 4));
                    }
                }
            }

            if (g_state.noteIndex >= (int)g_state.notes.size()) {
                stopPlayback(hwnd);
                updatePlayButtonText(hwnd);
                return 0;
            }

            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
        return 0;
    }

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        int cw = rc.right;
        int ch = rc.bottom;

        HDC memDC = CreateCompatibleDC(hdc);
        HBITMAP memBmp = CreateCompatibleBitmap(hdc, cw, ch);
        auto oldBmp = SelectObject(memDC, memBmp);

        HBRUSH bgBrush = CreateSolidBrush(g_clr.bg);
        FillRect(memDC, &rc, bgBrush);
        DeleteObject(bgBrush);

        int toolbarH = 50;
        int keyboardH = 150;
        int timelineH = 36;
        int statusH = 22;
        int rollH = ch - toolbarH - keyboardH - timelineH - statusH - 13;
        if (rollH < 50) rollH = 50;

        int rollY = toolbarH + 4;
        int keyboardY = rollY + rollH + 3;
        int timelineY = keyboardY + keyboardH + 3;
        int statusY = timelineY + timelineH + 3;

        drawPianoRoll(memDC, 10, rollY, cw - 20, rollH, g_state.elapsedMs);
        drawKeyboard(memDC, 10, keyboardY, cw - 20, keyboardH);
        drawTimeline(memDC, 10, timelineY, cw - 20, timelineH);

        HPEN sepPen = CreatePen(PS_SOLID, 1, g_clr.border);
        auto oldPen = SelectObject(memDC, sepPen);
        MoveToEx(memDC, 0, toolbarH, NULL);
        LineTo(memDC, cw, toolbarH);
        MoveToEx(memDC, 0, statusY, NULL);
        LineTo(memDC, cw, statusY);
        SelectObject(memDC, oldPen);
        DeleteObject(sepPen);

        wchar_t statusBuf[512];
        if (g_state.isPlaying && !g_state.isPaused)
            swprintf_s(statusBuf, L"播放中  |  音符: %d/%zd",
                       g_state.noteIndex, g_state.notes.size());
        else if (g_state.isPaused)
            swprintf_s(statusBuf, L"已暂停  |  音符: %d/%zd",
                       g_state.noteIndex, g_state.notes.size());
        else
            swprintf_s(statusBuf, L"已停止  |  文件: %ls",
                       g_state.hasFile ? wcsrchr(g_state.currentFilePath, L'\\') + 1 : L"(无)");

        SetBkMode(memDC, TRANSPARENT);
        SetTextColor(memDC, g_clr.textDim);
        HFONT statusFont = CreateFontW(14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                      DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                      CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei");
        auto oldFont = SelectObject(memDC, statusFont);
        RECT statusRect = { 12, statusY + 2, cw - 12, statusY + statusH - 2 };
        DrawTextW(memDC, statusBuf, -1, &statusRect, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(memDC, oldFont);
        DeleteObject(statusFont);

        BitBlt(hdc, 0, 0, cw, ch, memDC, 0, 0, SRCCOPY);
        SelectObject(memDC, oldBmp);
        DeleteObject(memBmp);
        DeleteDC(memDC);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_LBUTTONDOWN: {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        if (PtInRect(&g_timelineRect, pt) && g_state.hasFile && g_state.totalTime > 0) {
            seekTo(hwnd, pt.x);
            g_draggingTimeline = true;
            SetCapture(hwnd);
        }
        return 0;
    }

    case WM_MOUSEMOVE: {
        if (g_draggingTimeline && g_state.hasFile && g_state.totalTime > 0) {
            seekTo(hwnd, GET_X_LPARAM(lParam));
        }
        return 0;
    }

    case WM_LBUTTONUP: {
        if (g_draggingTimeline) {
            g_draggingTimeline = false;
            ReleaseCapture();
        }
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_DESTROY:
        KillTimer(hwnd, TIMER_PLAYBACK);
        KillTimer(hwnd, TIMER_POLL);
        timeEndPeriod(1);
        releaseAllKeys();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, uMsg, wParam, lParam);
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int nCmdShow) {
    srand((unsigned)time(NULL));
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"AutoPianoWindow";
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(0, L"AutoPianoWindow", L"AutoPiano - Identity V Auto Player",
                                WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                 CW_USEDEFAULT, CW_USEDEFAULT, 860, 800,
                                NULL, NULL, hInstance, NULL);
    if (!hwnd) return 1;
    g_hwndMain = hwnd;

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessage(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return (int)msg.wParam;
}
