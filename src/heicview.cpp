// HeicView - Total Commander Lister plugin (WLX) for HEIC/HEIF.
// Decodes through Windows Imaging Component, i.e. the codec already installed in Windows.
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define _WIN32_WINNT 0x0601
#include <windows.h>
#include <windowsx.h>
#include <objbase.h>
#include <wincodec.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define API extern "C" __declspec(dllexport)
static const wchar_t* CLS = L"HeicViewWlx";
static HINSTANCE g_inst;

// Czech when Total Commander runs in Czech (or in Czech Windows when that is unknown), else English.
static bool IsCzech() {
    static int cz = -1;
    if (cz < 0) {
        WCHAR ini[MAX_PATH*2], lng[MAX_PATH];
        DWORD n = GetEnvironmentVariableW(L"COMMANDER_INI", ini, MAX_PATH*2);
        if (n && n < MAX_PATH*2) {
            GetPrivateProfileStringW(L"Configuration", L"LanguageIni", L"", lng, MAX_PATH, ini);
            cz = StrStrIW(lng, L"_cz") != nullptr;
        } else cz = PRIMARYLANGID(GetUserDefaultUILanguage()) == 0x05;
    }
    return cz != 0;
}
#define TR(en, cs) (IsCzech() ? cs : en)

template <class T> struct Ptr {
    T* p = nullptr;
    ~Ptr() { if (p) p->Release(); }
    T** operator&() { return &p; }
    T* operator->() const { return p; }
    operator T*() const { return p; }
};
struct Com {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ~Com() { if (SUCCEEDED(hr)) CoUninitialize(); }
};

struct Image { int w = 0, h = 0; HBITMAP bmp = nullptr; DWORD* px = nullptr; };

static void FreeImage(Image& i) { if (i.bmp) DeleteObject(i.bmp); i = Image(); }

static bool AllocImage(Image& i, int w, int h) {
    BITMAPINFO b = {};
    b.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    b.bmiHeader.biWidth = w; b.bmiHeader.biHeight = -h;
    b.bmiHeader.biPlanes = 1; b.bmiHeader.biBitCount = 32;
    i.bmp = CreateDIBSection(nullptr, &b, DIB_RGB_COLORS, (void**)&i.px, nullptr, 0);
    i.w = w; i.h = h;
    return i.bmp != nullptr;
}

// Source pixel for (x,y) of the oriented picture; o = EXIF orientation, w/h = source size.
static inline void MapBack(int o, int w, int h, int x, int y, int& sx, int& sy) {
    switch (o) {
    case 2: sx = w-1-x; sy = y;     break;
    case 3: sx = w-1-x; sy = h-1-y; break;
    case 4: sx = x;     sy = h-1-y; break;
    case 5: sx = y;     sy = x;     break;
    case 6: sx = y;     sy = h-1-x; break;
    case 7: sx = w-1-y; sy = h-1-x; break;
    case 8: sx = w-1-y; sy = x;     break;
    default: sx = x; sy = y;
    }
}

static bool Orient(Image& im, int o) {
    if (o < 2 || o > 8) return true;
    Image d;
    bool swap = o >= 5;
    if (!AllocImage(d, swap ? im.h : im.w, swap ? im.w : im.h)) return false;
    for (int by = 0; by < d.h; by += 64) for (int bx = 0; bx < d.w; bx += 64)
        for (int y = by; y < d.h && y < by+64; y++) for (int x = bx; x < d.w && x < bx+64; x++) {
            int sx, sy; MapBack(o, im.w, im.h, x, y, sx, sy);
            d.px[(size_t)y*d.w + x] = im.px[(size_t)sy*im.w + sx];
        }
    FreeImage(im); im = d;
    return true;
}

// Difference between the picture turned by o and a reference thumbnail (lower = better).
static double Mismatch(const Image& im, int o, const Image& ref) {
    const int N = 32;
    int dw = o >= 5 ? im.h : im.w, dh = o >= 5 ? im.w : im.h;
    double sum = 0;
    for (int gy = 0; gy < N; gy++) for (int gx = 0; gx < N; gx++) {
        int a[3] = {}, b[3] = {};
        for (int k = 0; k < 16; k++) {
            double fx = (gx + (k%4 + .5)/4)/N, fy = (gy + (k/4 + .5)/4)/N;
            int sx, sy; MapBack(o, im.w, im.h, (int)(fx*dw), (int)(fy*dh), sx, sy);
            DWORD p = im.px[(size_t)sy*im.w + sx], q = ref.px[(size_t)(int)(fy*ref.h)*ref.w + (int)(fx*ref.w)];
            for (int c = 0; c < 3; c++) { a[c] += (p >> (8*c)) & 255; b[c] += (q >> (8*c)) & 255; }
        }
        for (int c = 0; c < 3; c++) sum += abs(a[c]-b[c])/16.0;
    }
    double r1 = (double)dw/dh, r2 = (double)ref.w/ref.h;
    if (r1/r2 > 1.1 || r2/r1 > 1.1) sum += 1e9;
    return sum;
}

// The thumbnail Explorer shows; it is always upright.
static bool ShellThumb(const wchar_t* file, Image& out, int size, int flags) {
    Ptr<IShellItemImageFactory> f;
    typedef HRESULT (WINAPI *PFN)(PCWSTR, IBindCtx*, REFIID, void**);
    HMODULE sh = LoadLibraryW(L"shell32.dll");
    PFN create = sh ? (PFN)(void*)GetProcAddress(sh, "SHCreateItemFromParsingName") : nullptr;
    bool ok = false;
    HBITMAP hb = nullptr;
    if (create && SUCCEEDED(create(file, nullptr, IID_IShellItemImageFactory, (void**)&f)) &&
        SUCCEEDED(f->GetImage(SIZE{size, size}, (SIIGBF)flags, &hb)) && hb) {
        BITMAP b;
        if (GetObjectW(hb, sizeof b, &b) && b.bmWidth > 0 && b.bmHeight > 0 && AllocImage(out, b.bmWidth, b.bmHeight)) {
            BITMAPINFO bi = {};
            bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth = out.w; bi.bmiHeader.biHeight = -out.h;
            bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
            HDC dc = GetDC(nullptr);
            ok = GetDIBits(dc, hb, 0, out.h, out.px, &bi, DIB_RGB_COLORS) == out.h;
            ReleaseDC(nullptr, dc);
        }
        DeleteObject(hb);
    }
    return ok;
}

static int HeifOrientation(IWICMetadataQueryReader* q) {
    PROPVARIANT v; PropVariantInit(&v);
    int o = 0;
    if (q && SUCCEEDED(q->GetMetadataByName(L"/heifProps/{ushort=1}", &v)) && v.vt == VT_UI2) o = v.uiVal;
    PropVariantClear(&v);
    return o >= 1 && o <= 8 ? o : 0;
}

struct Meta { wchar_t date[40] = L"", camera[80] = L""; };

static bool MetaText(IWICMetadataQueryReader* q, const wchar_t* name, wchar_t* out, int cap) {
    PROPVARIANT v; PropVariantInit(&v);
    out[0] = 0;
    if (SUCCEEDED(q->GetMetadataByName(name, &v))) {
        if (v.vt == VT_LPSTR && v.pszVal) {
            char a[128]; lstrcpynA(a, v.pszVal, sizeof a);
            if (!MultiByteToWideChar(CP_UTF8, 0, a, -1, out, cap)) out[0] = 0;
        } else if (v.vt == VT_LPWSTR && v.pwszVal) lstrcpynW(out, v.pwszVal, cap);
    }
    PropVariantClear(&v);
    return out[0] != 0;
}

static void ReadMeta(IWICMetadataQueryReader* q, Meta& m) {
    wchar_t d[40];
    if (MetaText(q, L"/ifd/exif/{ushort=36867}", d, 40) || MetaText(q, L"/app1/ifd/exif/{ushort=36867}", d, 40)) {
        int Y, M, D, h, n;   // "2026:12:31 13:05:00"
        if (swscanf(d, L"%d:%d:%d %d:%d", &Y, &M, &D, &h, &n) == 5 && Y > 0)
{
            SYSTEMTIME t = {};
            t.wYear = Y; t.wMonth = M; t.wDay = D; t.wHour = h; t.wMinute = n;
            wchar_t a[20], b[16];
            if (GetDateFormatW(LOCALE_USER_DEFAULT, DATE_SHORTDATE, &t, nullptr, a, 20) &&
                GetTimeFormatW(LOCALE_USER_DEFAULT, TIME_NOSECONDS, &t, nullptr, b, 16))
                _snwprintf(m.date, 39, L"%ls %ls", a, b);
        }
    }
    if (!MetaText(q, L"/ifd/{ushort=272}", m.camera, 80) && !MetaText(q, L"/app1/ifd/{ushort=272}", m.camera, 80))
        MetaText(q, L"System.Photo.CameraModel", m.camera, 80);
}

static int ExifOrientation(IWICMetadataQueryReader* q) {
    PROPVARIANT v; PropVariantInit(&v);
    int o = 1;
    if (SUCCEEDED(q->GetMetadataByName(L"/app1/ifd/{ushort=274}", &v)) && v.vt == VT_UI2) o = v.uiVal;
    PropVariantClear(&v);
    return o;
}

static bool IsHeic(const wchar_t* name) {
    const wchar_t* e = PathFindExtensionW(name);
    return !lstrcmpiW(e, L".heic") || !lstrcmpiW(e, L".heif") || !lstrcmpiW(e, L".hif");
}

static HRESULT Decode(const wchar_t* file, Image& im, Meta& meta) {
    Ptr<IWICImagingFactory> fac;
    Ptr<IWICBitmapDecoder> dec;
    Ptr<IWICBitmapFrameDecode> fr;
    Ptr<IWICFormatConverter> conv;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory, (void**)&fac);
    if (FAILED(hr)) return hr;
    if (FAILED(hr = fac->CreateDecoderFromFilename(file, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec))) return hr;
    if (FAILED(hr = dec->GetFrame(0, &fr))) return hr;
    UINT w, h;
    if (FAILED(hr = fr->GetSize(&w, &h))) return hr;
    if (!w || !h || w > 65535 || h > 65535 || (ULONGLONG)w*h > 400000000ull) return E_OUTOFMEMORY;
    if (FAILED(hr = fac->CreateFormatConverter(&conv))) return hr;
    if (FAILED(hr = conv->Initialize(fr, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return hr;
    if (!AllocImage(im, w, h)) return E_OUTOFMEMORY;

    // Colour profile (iPhone uses Display P3) -> sRGB; without it colours look dull.
    bool done = false;
    {
        Ptr<IWICColorContext> src, dst; Ptr<IWICColorTransform> tr; UINT n = 0;
        if (SUCCEEDED(fac->CreateColorContext(&src)) && SUCCEEDED(fac->CreateColorContext(&dst)) &&
            SUCCEEDED(fr->GetColorContexts(1, &src.p, &n)) && n > 0 &&
            SUCCEEDED(dst->InitializeFromExifColorSpace(1)) && SUCCEEDED(fac->CreateColorTransformer(&tr)) &&
            SUCCEEDED(tr->Initialize(conv, src, dst, GUID_WICPixelFormat32bppBGRA)))
            done = SUCCEEDED(tr->CopyPixels(nullptr, w*4, w*4*h, (BYTE*)im.px));
    }
    if (!done && FAILED(hr = conv->CopyPixels(nullptr, w*4, w*4*h, (BYTE*)im.px))) return hr;

    if (!IsHeic(file)) {
        Ptr<IWICMetadataQueryReader> q; int e = 1;
        if (SUCCEEDED(fr->GetMetadataQueryReader(&q))) { e = ExifOrientation(q); ReadMeta(q, meta); }
        return Orient(im, e) ? S_OK : E_OUTOFMEMORY;
    }

    // Codecs differ in whether they already rotate the pixels, so ask Explorer's thumbnail.
    int o = 0;
    { Ptr<IWICMetadataQueryReader> q; if (SUCCEEDED(fr->GetMetadataQueryReader(&q))) { o = HeifOrientation(q); ReadMeta(q, meta); } }
    if (!o) { Ptr<IWICMetadataQueryReader> q; if (SUCCEEDED(dec->GetMetadataQueryReader(&q))) o = HeifOrientation(q); }
    if (o > 1) {
        Image th;
        if (ShellThumb(file, th, 256, SIIGBF_THUMBNAILONLY) && Mismatch(im, 1, th) <= Mismatch(im, o, th)) o = 1;
        FreeImage(th);
        if (!Orient(im, o)) return E_OUTOFMEMORY;
    }
    return S_OK;
}

// One background thread per window. Shared by the window and the thread, the last one frees it.
#define WM_LOADED (WM_APP + 71)
#define WM_FIXTITLE (WM_APP + 72)
struct Worker {
    CRITICAL_SECTION cs;
    HANDLE wake = nullptr;
    LONG refs = 1;
    HWND wnd = nullptr;
    bool quit = false;
    wchar_t* todo = nullptr;     // newest request; older ones are dropped
    int id = 0;                  // id of the newest request
    Image prev, im;              // results waiting for the window
    bool done = false;
    HRESULT hr = S_OK;
    Meta meta;
    Worker() { InitializeCriticalSection(&cs); wake = CreateEventW(nullptr, FALSE, FALSE, nullptr); }
    ~Worker() { FreeImage(prev); FreeImage(im); free(todo); if (wake) CloseHandle(wake); DeleteCriticalSection(&cs); }
    void Release() { if (!InterlockedDecrement(&refs)) delete this; }
};

static void WorkerLoop(Worker* w) {
    Com com;
    for (;;) {
        WaitForSingleObject(w->wake, INFINITE);
        for (;;) {
            EnterCriticalSection(&w->cs);
            bool quit = w->quit; wchar_t* file = w->todo; int id = w->id;
            w->todo = nullptr;
            LeaveCriticalSection(&w->cs);
            if (quit) { free(file); return; }
            if (!file) break;

            // Quick preview from Explorer's thumbnail cache, if there is one.
            Image th;
            const int INCACHEONLY = 0x10;
            bool ok = ShellThumb(file, th, 1024, SIIGBF_THUMBNAILONLY | INCACHEONLY);
            EnterCriticalSection(&w->cs);
            bool current = !w->quit && w->id == id;
            if (ok && current) { FreeImage(w->prev); w->prev = th; th = Image(); PostMessageW(w->wnd, WM_LOADED, 0, 0); }
            LeaveCriticalSection(&w->cs);
            FreeImage(th);

            if (current) {
                Image im; Meta meta;
                HRESULT hr = Decode(file, im, meta);
                if (FAILED(hr)) FreeImage(im);
                EnterCriticalSection(&w->cs);
                if (!w->quit && w->id == id) {
                    FreeImage(w->im); w->im = im; im = Image();
                    w->meta = meta; w->hr = hr; w->done = true;
                    PostMessageW(w->wnd, WM_LOADED, 0, 0);
                }
                LeaveCriticalSection(&w->cs);
                FreeImage(im);
            }
            free(file);
        }
    }
}

static DWORD WINAPI WorkerMain(void* p) {
    WorkerLoop((Worker*)p);
    ((Worker*)p)->Release();
    FreeLibraryAndExitThread(g_inst, 0);   // reference taken in StartWorker
}

static Worker* StartWorker(HWND wnd) {
    Worker* w = new Worker;
    w->wnd = wnd;
    HMODULE self;
    if (!w->wake || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)(void*)&WorkerMain, &self)) { w->Release(); return nullptr; }
    w->refs = 2;
    HANDLE t = CreateThread(nullptr, 0, WorkerMain, w, 0, nullptr);
    if (!t) { FreeLibrary(self); w->refs = 1; w->Release(); return nullptr; }
    CloseHandle(t);
    return w;
}

struct View {
    Worker* work = nullptr;
    bool loading = false;
    LARGE_INTEGER t0 = {};
    Image prev;                  // small preview shown until the picture is decoded
    Image im, cache;             // full picture; picture scaled to the current zoom
    bool fit = true, drag = false;
    double zoom = 1, cx = 0, cy = 0;   // cx,cy = picture point in the window centre
    POINT last = {};
    wchar_t err[600] = L"";
    Meta meta;
    wchar_t ext[8] = L"";
    wchar_t* path = nullptr;
    wchar_t* lister = nullptr;   // file Lister thinks is shown
    bool multi = false;          // Lister walks its own list (several files selected)
    int index = 0, count = 0;
    ULONGLONG size = 0;
    double secs = 0;
};

static int BarHeight(HWND wnd) {
    HDC dc = GetDC(wnd); int h = MulDiv(22, GetDeviceCaps(dc, LOGPIXELSY), 96); ReleaseDC(wnd, dc);
    return h;
}

// Picture area = client area without the status bar.
static void ViewRect(HWND wnd, RECT* r) {
    GetClientRect(wnd, r);
    r->bottom -= BarHeight(wnd);
    if (r->bottom < 1) r->bottom = 1;
}

static bool IsPhoto(const wchar_t* name) {
    const wchar_t* e = PathFindExtensionW(name);
    return IsHeic(name) || !lstrcmpiW(e, L".jpg") || !lstrcmpiW(e, L".jpeg") || !lstrcmpiW(e, L".png");
}

static int ByName(const wchar_t* a, const wchar_t* b) {
    int c = StrCmpLogicalW(a, b);
    return c ? c : lstrcmpiW(a, b);
}
static int CmpName(const void* a, const void* b) { return ByName(*(wchar_t* const*)a, *(wchar_t* const*)b); }

static wchar_t* Join(const wchar_t* file, size_t dirLen, const wchar_t* name) {
    size_t n = wcslen(name) + 1;
    wchar_t* s = (wchar_t*)malloc((dirLen + n)*sizeof(wchar_t));
    if (s) { memcpy(s, file, dirLen*sizeof(wchar_t)); memcpy(s + dirLen, name, n*sizeof(wchar_t)); }
    return s;
}

// Scans the folder of v->path (photos sorted by name), updates position / count / size.
// step != 0: returns the path of the neighbouring photo (free it), wrapping around; null when there is no other.
static wchar_t* Scan(View* v, int step) {
    v->index = v->count = 0; v->size = 0;
    if (!v->path) return nullptr;
    const wchar_t* name = PathFindFileNameW(v->path);
    size_t dir = name - v->path;
    wchar_t* pat = Join(v->path, dir, L"*");
    if (!pat) return nullptr;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    free(pat);
    if (h == INVALID_HANDLE_VALUE) return nullptr;
    wchar_t** list = nullptr; int n = 0, cap = 0;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (!lstrcmpiW(fd.cFileName, name)) v->size = (ULONGLONG)fd.nFileSizeHigh << 32 | fd.nFileSizeLow;
        if (!IsPhoto(fd.cFileName)) continue;
        if (n == cap) {
            wchar_t** l = (wchar_t**)realloc(list, (cap = cap ? cap*2 : 256)*sizeof(*list));
            if (!l) break;
            list = l;
        }
        if (!(list[n] = _wcsdup(fd.cFileName))) break;
        n++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    if (n) qsort(list, n, sizeof(*list), CmpName);
    int before = 0; bool here = false;      // the current file may have been deleted meanwhile
    for (int i = 0; i < n; i++) {
        int c = ByName(list[i], name);
        if (c < 0) before++;
        if (c == 0) here = true;
    }
    v->count = n; v->index = here ? before + 1 : 0;
    int t = step > 0 ? before + (here ? 1 : 0) : before - 1;
    if (n) t = (t + n) % n;
    wchar_t* res = step && n > (here ? 1 : 0) ? Join(v->path, dir, list[t]) : nullptr;
    for (int i = 0; i < n; i++) free(list[i]);
    free(list);
    return res;
}

static double Scale(View* v, const RECT& r) {
    if (!v->fit) return v->zoom;
    double a = (double)r.right/v->im.w, b = (double)r.bottom/v->im.h, s = a < b ? a : b;
    return s < 1 ? s : 1;
}

// Starts loading; the previous picture stays visible until the new one arrives.
static void Load(View* v, const wchar_t* file) {
    QueryPerformanceCounter(&v->t0);
    v->err[0] = 0; v->meta = Meta(); v->loading = true;
    lstrcpynW(v->ext, PathFindExtensionW(file), 8); CharUpperW(v->ext);
    wchar_t* np = _wcsdup(file);
    free(v->path); v->path = np;
    Worker* w = v->work;
    EnterCriticalSection(&w->cs);
    free(w->todo); w->todo = _wcsdup(file); w->id++;
    FreeImage(w->prev); FreeImage(w->im); w->done = false;
    LeaveCriticalSection(&w->cs);
    SetEvent(w->wake);
    Scan(v, 0);
}

// Takes over whatever the background thread has ready.
static void Loaded(View* v) {
    Worker* w = v->work;
    EnterCriticalSection(&w->cs);
    Image prev = w->prev, im = w->im;
    bool done = w->done; HRESULT hr = w->hr;
    if (done) v->meta = w->meta;
    w->prev = Image(); w->im = Image(); w->done = false;
    LeaveCriticalSection(&w->cs);
    if (!prev.bmp && !done) return;
    FreeImage(v->prev); FreeImage(v->im); FreeImage(v->cache);
    v->fit = true; v->drag = false;
    if (!done) { v->prev = prev; return; }
    FreeImage(prev);
    v->im = im; v->loading = false;
    LARGE_INTEGER f, b; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&b);
    v->secs = (double)(b.QuadPart - v->t0.QuadPart)/f.QuadPart;
    if (FAILED(hr)) {
        const wchar_t* why = TR(L"The file could not be loaded.", L"Soubor se nepodařilo načíst.");
        if (hr == (HRESULT)0x88982F50 || hr == (HRESULT)0x88982F07 || hr == (HRESULT)0x88982F8B || hr == (HRESULT)0xC00D5212)
            why = TR(L"Windows found no codec for this file (HEIF / HEVC).", L"Windows pro tento soubor nenašel kodek (HEIF / HEVC).");
        _snwprintf(v->err, 599, L"HeicView: %ls\n%ls: 0x%08X", why, TR(L"Error code", L"Kód chyby"), (unsigned)hr);
    }
}

static void PaintBar(View* v, HDC dc, const RECT& b, double scale) {
    wchar_t t[8][96] = {}; int n = 0;
    wchar_t dec[8] = L".";
    GetLocaleInfoW(LOCALE_USER_DEFAULT, LOCALE_SDECIMAL, dec, 8);
    if (v->count) _snwprintf(t[n++], 95, L"%d / %d", v->index, v->count);
    if (v->im.bmp && !v->loading) _snwprintf(t[n++], 95, L"%d \u00d7 %d", v->im.w, v->im.h);
    if (v->ext[0]) _snwprintf(t[n++], 95, L"%ls", v->ext + 1);
    if (v->size) {
        wchar_t* c = t[n++];
        _snwprintf(c, 95, L"%.1f MB", v->size/1048576.0);
        for (; *c; c++) if (*c == L'.') *c = dec[0];
    }
    if (v->im.bmp && !v->loading) _snwprintf(t[n++], 95, L"%.0f %%", scale*100);
    if (v->meta.date[0]) _snwprintf(t[n++], 95, L"%ls", v->meta.date);
    if (v->meta.camera[0]) _snwprintf(t[n++], 95, L"%ls", v->meta.camera);
    if (v->im.bmp && !v->loading) {
        wchar_t* c = t[n++];
        _snwprintf(c, 95, TR(L"Loaded in %.2f s", L"Načteno za %.2f s"), v->secs);
        for (; *c; c++) if (*c == L'.') *c = dec[0];
    }
    if (v->loading) lstrcpyW(t[n++], TR(L"Loading\u2026", L"Načítám\u2026"));
    FillRect(dc, &b, GetSysColorBrush(COLOR_BTNFACE));
    NONCLIENTMETRICSW nc = {}; nc.cbSize = sizeof nc;
    HFONT font = SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof nc, &nc, 0) ? CreateFontIndirectW(&nc.lfStatusFont) : nullptr;
    HGDIOBJ of = SelectObject(dc, font ? (HGDIOBJ)font : GetStockObject(DEFAULT_GUI_FONT));
    SetBkMode(dc, TRANSPARENT); SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
    int pad = (b.bottom - b.top)/3, x = b.left + pad;
    for (int i = 0; i < n && x < b.right; i++) {
        SIZE z; GetTextExtentPoint32W(dc, t[i], lstrlenW(t[i]), &z);
        RECT c = {x, b.top, b.right, b.bottom};
        DrawTextW(dc, t[i], -1, &c, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
        x += z.cx + pad;
        RECT l = {x, b.top + 3, x + 1, b.bottom - 3};
        if (i < n-1) FillRect(dc, &l, GetSysColorBrush(COLOR_BTNSHADOW));
        x += pad + 1;
    }
    SelectObject(dc, of);
    if (font) DeleteObject(font);
}

static void Paint(HWND wnd, View* v, HDC dc) {
    RECT full, r; GetClientRect(wnd, &full); ViewRect(wnd, &r);
    if (r.right < 1 || r.bottom < 1) return;
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bb = CreateCompatibleBitmap(dc, full.right, full.bottom);
    HGDIOBJ old = SelectObject(mem, bb);
    HBRUSH br = CreateSolidBrush(RGB(32,32,32));
    FillRect(mem, &r, br); DeleteObject(br);
    if (v->im.bmp) {
        double s = Scale(v, r);
        int dw = (int)(v->im.w*s + .5), dh = (int)(v->im.h*s + .5);
        if (dw < 1) dw = 1;
        if (dh < 1) dh = 1;
        if (v->fit) { v->cx = v->im.w/2.0; v->cy = v->im.h/2.0; }
        double hw = r.right/2.0/s, hh = r.bottom/2.0/s;
        v->cx = 2*hw >= v->im.w ? v->im.w/2.0 : v->cx < hw ? hw : v->cx > v->im.w-hw ? v->im.w-hw : v->cx;
        v->cy = 2*hh >= v->im.h ? v->im.h/2.0 : v->cy < hh ? hh : v->cy > v->im.h-hh ? v->im.h-hh : v->cy;
        int x = (int)(r.right/2.0 - v->cx*s), y = (int)(r.bottom/2.0 - v->cy*s);
        HDC sd = CreateCompatibleDC(dc);
        if (s < 1) {
            if (v->cache.w != dw || v->cache.h != dh) {
                FreeImage(v->cache);
                if (AllocImage(v->cache, dw, dh)) {
                    HDC cd = CreateCompatibleDC(dc);
                    HGDIOBJ o1 = SelectObject(sd, v->im.bmp), o2 = SelectObject(cd, v->cache.bmp);
                    SetStretchBltMode(cd, HALFTONE); SetBrushOrgEx(cd, 0, 0, nullptr);
                    StretchBlt(cd, 0, 0, dw, dh, sd, 0, 0, v->im.w, v->im.h, SRCCOPY);
                    SelectObject(sd, o1); SelectObject(cd, o2); DeleteDC(cd);
                }
            }
            if (v->cache.bmp) {
                HGDIOBJ o1 = SelectObject(sd, v->cache.bmp);
                BitBlt(mem, x, y, dw, dh, sd, 0, 0, SRCCOPY);
                SelectObject(sd, o1);
            }
        } else {
            HGDIOBJ o1 = SelectObject(sd, v->im.bmp);
            SetStretchBltMode(mem, COLORONCOLOR);
            StretchBlt(mem, x, y, dw, dh, sd, 0, 0, v->im.w, v->im.h, SRCCOPY);
            SelectObject(sd, o1);
        }
        DeleteDC(sd);
    } else if (v->prev.bmp) {
        double a = (double)r.right/v->prev.w, b = (double)r.bottom/v->prev.h, q = a < b ? a : b;
        int dw = (int)(v->prev.w*q + .5), dh = (int)(v->prev.h*q + .5);
        HDC sd = CreateCompatibleDC(dc);
        HGDIOBJ o1 = SelectObject(sd, v->prev.bmp);
        SetStretchBltMode(mem, HALFTONE); SetBrushOrgEx(mem, 0, 0, nullptr);
        StretchBlt(mem, (r.right - dw)/2, (r.bottom - dh)/2, dw, dh, sd, 0, 0, v->prev.w, v->prev.h, SRCCOPY);
        SelectObject(sd, o1); DeleteDC(sd);
    } else {
        SetBkMode(mem, TRANSPARENT); SetTextColor(mem, RGB(230,230,230));
        SelectObject(mem, GetStockObject(DEFAULT_GUI_FONT));
        RECT t = {16, 16, r.right-16, r.bottom-16};
        DrawTextW(mem, v->err, -1, &t, DT_WORDBREAK | DT_NOPREFIX);
    }
    RECT bar = {0, r.bottom, full.right, full.bottom};
    PaintBar(v, mem, bar, v->im.bmp ? Scale(v, r) : 1);
    BitBlt(dc, 0, 0, full.right, full.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old); DeleteObject(bb); DeleteDC(mem);
}

static void ZoomTo(HWND wnd, View* v, double z, int mx, int my) {
    if (!v->im.bmp) return;
    RECT r; ViewRect(wnd, &r);
    double s = Scale(v, r);
    if (z > 8) z = 8;
    if (z < 0.02) z = 0.02;
    double ox = mx - r.right/2.0, oy = my - r.bottom/2.0;
    v->cx += ox/s - ox/z; v->cy += oy/s - oy/z;
    v->fit = false; v->zoom = z;
    InvalidateRect(wnd, nullptr, FALSE);
}

// Lister only knows the file it opened, so keep its title in step.
static void UpdateTitle(HWND wnd, const wchar_t* from, const wchar_t* to) {
    HWND top = GetAncestor(wnd, GA_ROOT);
    int n = GetWindowTextLengthW(top);
    wchar_t* t = (wchar_t*)malloc((n + 1)*sizeof(wchar_t));
    if (!t) return;
    t[0] = 0;
    GetWindowTextW(top, t, n + 1);
    wchar_t* at = StrStrIW(t, from);
    if (at) {
        size_t a = at - t, fl = wcslen(from), cap = n + wcslen(to) + 1;
        wchar_t* u = (wchar_t*)malloc(cap*sizeof(wchar_t));
        if (u) {
            memcpy(u, t, a*sizeof(wchar_t)); wcscpy(u + a, to); wcscat(u, at + fl);
            SetWindowTextW(top, u); free(u);
        }
    }
    free(t);
}

static void Go(HWND wnd, View* v, int step) {
    wchar_t* next = Scan(v, step);
    if (!next) return;
    wchar_t* old = _wcsdup(v->path);
    Load(v, next);
    if (old) UpdateTitle(wnd, old, next);
    free(old); free(next);
    InvalidateRect(wnd, nullptr, FALSE); UpdateWindow(wnd);
}

static LRESULT CALLBACK Proc(HWND wnd, UINT m, WPARAM wp, LPARAM lp) {
    View* v = (View*)GetWindowLongPtrW(wnd, GWLP_USERDATA);
    if (!v) return DefWindowProcW(wnd, m, wp, lp);
    switch (m) {
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(wnd, &ps); Paint(wnd, v, dc); EndPaint(wnd, &ps); return 0; }
    case WM_PRINTCLIENT: Paint(wnd, v, (HDC)wp); return 0;
    case WM_LOADED: Loaded(v); InvalidateRect(wnd, nullptr, FALSE); return 0;
    case WM_FIXTITLE: if (v->lister && v->path && lstrcmpiW(v->lister, v->path)) UpdateTitle(wnd, v->lister, v->path); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: InvalidateRect(wnd, nullptr, FALSE); return 0;
    case WM_MOUSEWHEEL: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}; ScreenToClient(wnd, &p);
        RECT r; ViewRect(wnd, &r);
        if (v->im.bmp) ZoomTo(wnd, v, Scale(v, r)*(GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1.25 : 0.8), p.x, p.y);
        return 0;
    }
    case WM_LBUTTONDBLCLK:
        if (v->fit) ZoomTo(wnd, v, 1, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        else { v->fit = true; InvalidateRect(wnd, nullptr, FALSE); }
        return 0;
    case WM_LBUTTONDOWN:
        SetFocus(wnd); SetCapture(wnd); v->drag = true;
        v->last = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        return 0;
    case WM_MOUSEMOVE:
        if (v->drag && !v->fit) {
            v->cx -= (GET_X_LPARAM(lp) - v->last.x)/v->zoom; v->cy -= (GET_Y_LPARAM(lp) - v->last.y)/v->zoom;
            v->last = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            InvalidateRect(wnd, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONUP: if (v->drag) ReleaseCapture(); v->drag = false; return 0;
    case WM_CAPTURECHANGED: v->drag = false; return 0;
    case WM_KEYDOWN:
        switch (wp) {
        case VK_SPACE: case VK_NEXT: case VK_RIGHT: Go(wnd, v, 1); return 0;
        case VK_BACK: case VK_PRIOR: case VK_LEFT: Go(wnd, v, -1); return 0;
        }
        break;
    case WM_NCDESTROY:
        SetWindowLongPtrW(wnd, GWLP_USERDATA, 0);
        EnterCriticalSection(&v->work->cs); v->work->quit = true; LeaveCriticalSection(&v->work->cs);
        SetEvent(v->work->wake); v->work->Release();
        FreeImage(v->prev); FreeImage(v->im); FreeImage(v->cache); free(v->path); free(v->lister); delete v;
        break;
    }
    return DefWindowProcW(wnd, m, wp, lp);
}

API HWND __stdcall ListLoadW(HWND parent, WCHAR* file, int) {
    WNDCLASSW wc = {};
    wc.style = CS_DBLCLKS; wc.lpfnWndProc = Proc; wc.hInstance = g_inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW); wc.lpszClassName = CLS;
    RegisterClassW(&wc);   // fails harmlessly when already registered
    RECT r; GetClientRect(parent, &r);
    HWND wnd = CreateWindowExW(0, CLS, L"", WS_CHILD, 0, 0, r.right, r.bottom, parent, nullptr, g_inst, nullptr);
    if (!wnd) return nullptr;
    View* v = new View;
    if (!(v->work = StartWorker(wnd))) { delete v; DestroyWindow(wnd); return nullptr; }
    v->lister = _wcsdup(file);
    Load(v, file);
    SetWindowLongPtrW(wnd, GWLP_USERDATA, (LONG_PTR)v);
    ShowWindow(wnd, SW_SHOW);
    return wnd;
}

API int __stdcall ListLoadNextW(HWND, HWND wnd, WCHAR* file, int) {
    View* v = (View*)GetWindowLongPtrW(wnd, GWLP_USERDATA);
    if (!v) return 1;
    // With a single file, Lister answers N / P by loading that same file again; browse the folder instead.
    bool same = v->lister && !lstrcmpiW(v->lister, file);
    if (!same) { v->multi = true; free(v->lister); v->lister = _wcsdup(file); }
    auto down = [](int k) { return GetKeyState(k) < 0 || GetAsyncKeyState(k) < 0; };
    int step = !same || v->multi ? 0 : down('P') ? -1 : down('N') ? 1 : 0;
    if (step) {
        Go(wnd, v, step);
        PostMessageW(wnd, WM_FIXTITLE, 0, 0);   // Lister may reset the title after this call
        return 0;
    }
    Load(v, file);
    InvalidateRect(wnd, nullptr, FALSE);
    return 0;
}

API HWND __stdcall ListLoad(HWND parent, char* file, int flags) {
    WCHAR w[MAX_PATH*4];
    return MultiByteToWideChar(CP_ACP, 0, file, -1, w, MAX_PATH*4) ? ListLoadW(parent, w, flags) : nullptr;
}
API int __stdcall ListLoadNext(HWND parent, HWND wnd, char* file, int flags) {
    WCHAR w[MAX_PATH*4];
    return MultiByteToWideChar(CP_ACP, 0, file, -1, w, MAX_PATH*4) ? ListLoadNextW(parent, wnd, w, flags) : 1;
}
API void __stdcall ListCloseWindow(HWND wnd) { DestroyWindow(wnd); }
API void __stdcall ListGetDetectString(char* s, int maxlen) {
    lstrcpynA(s, "EXT=\"HEIC\" | EXT=\"HEIF\" | EXT=\"HIF\"", maxlen);
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID) {
    if (why == DLL_PROCESS_ATTACH) { g_inst = h; DisableThreadLibraryCalls(h); }
    if (why == DLL_PROCESS_DETACH) UnregisterClassW(CLS, h);
    return TRUE;
}
