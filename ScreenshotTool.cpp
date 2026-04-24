#include <windows.h>
#include <gdiplus.h>
#include <shlobj.h>
#include <strsafe.h>
#include <time.h>

#pragma comment(lib, "gdiplus.lib")

#define IDC_SCREENSHOT_BUTTON 1001
#define IDC_SAVE_BUTTON 1002
#define HOTKEY_ID 1
#define WM_SCREENSHOT_COMPLETE (WM_USER + 1)

HWND g_hMainWnd = NULL;
HWND g_hScreenshotWnd = NULL;
HBITMAP g_hScreenshotBitmap = NULL;
BOOL g_bInScreenshotMode = FALSE;
POINT g_ptStart = { 0, 0 };
POINT g_ptEnd = { 0, 0 };
BOOL g_bSelecting = FALSE;
HBITMAP g_hDesktopBitmap = NULL;
HDC g_hDesktopDC = NULL;
HDC g_hMemoryDC = NULL;
Gdiplus::Bitmap* g_pScreenshotImage = NULL;

LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
LRESULT CALLBACK ScreenshotWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
void CaptureScreen();
void ShowScreenshotWindow();
void HideScreenshotWindow();
void SaveScreenshotAsPng();
Gdiplus::Bitmap* HBitmapToGdiPlusBitmap(HBITMAP hBitmap);
int GetEncoderClsid(const WCHAR* format, CLSID* pClsid);
void DrawDimmedBackground(HDC hdc, int screenWidth, int screenHeight, int left, int top, int right, int bottom);

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, PWSTR pCmdLine, int nCmdShow)
{
    Gdiplus::GdiplusStartupInput gdiplusStartupInput;
    ULONG_PTR gdiplusToken;
    Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, NULL);

    const wchar_t CLASS_NAME[] = L"ScreenshotToolMainClass";

    WNDCLASS wc = { 0 };
    wc.lpfnWndProc = MainWndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = CLASS_NAME;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);

    RegisterClass(&wc);

    const wchar_t SCREENSHOT_CLASS_NAME[] = L"ScreenshotToolScreenshotClass";
    WNDCLASS wcScreenshot = { 0 };
    wcScreenshot.lpfnWndProc = ScreenshotWndProc;
    wcScreenshot.hInstance = hInstance;
    wcScreenshot.lpszClassName = SCREENSHOT_CLASS_NAME;
    wcScreenshot.hCursor = LoadCursor(NULL, IDC_CROSS);
    wcScreenshot.hbrBackground = (HBRUSH)GetStockObject(NULL_BRUSH);
    wcScreenshot.style = CS_HREDRAW | CS_VREDRAW;

    RegisterClass(&wcScreenshot);

    g_hMainWnd = CreateWindowEx(
        0,
        CLASS_NAME,
        L"Screenshot Tool",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, 300, 180,
        NULL, NULL, hInstance, NULL
    );

    if (g_hMainWnd == NULL)
    {
        Gdiplus::GdiplusShutdown(gdiplusToken);
        return 0;
    }

    RegisterHotKey(g_hMainWnd, HOTKEY_ID, MOD_CONTROL | MOD_ALT, 'A');

    ShowWindow(g_hMainWnd, nCmdShow);
    UpdateWindow(g_hMainWnd);

    MSG msg = { 0 };
    while (GetMessage(&msg, NULL, 0, 0))
    {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    UnregisterHotKey(g_hMainWnd, HOTKEY_ID);

    if (g_pScreenshotImage)
    {
        delete g_pScreenshotImage;
        g_pScreenshotImage = NULL;
    }

    if (g_hScreenshotBitmap)
    {
        DeleteObject(g_hScreenshotBitmap);
        g_hScreenshotBitmap = NULL;
    }

    Gdiplus::GdiplusShutdown(gdiplusToken);

    return (int)msg.wParam;
}

LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_CREATE:
    {
        HWND hBtnScreenshot = CreateWindow(
            L"BUTTON", L"Screenshot",
            WS_TABSTOP | WS_VISIBLE | WS_CHILD | BS_DEFPUSHBUTTON,
            50, 30, 80, 35,
            hwnd, (HMENU)IDC_SCREENSHOT_BUTTON,
            ((LPCREATESTRUCT)lParam)->hInstance, NULL
        );

        HWND hBtnSave = CreateWindow(
            L"BUTTON", L"Save",
            WS_TABSTOP | WS_VISIBLE | WS_CHILD | BS_DEFPUSHBUTTON,
            150, 30, 80, 35,
            hwnd, (HMENU)IDC_SAVE_BUTTON,
            ((LPCREATESTRUCT)lParam)->hInstance, NULL
        );

        HWND hStatic = CreateWindow(
            L"STATIC", L"Hotkey: Ctrl+Alt+A",
            WS_VISIBLE | WS_CHILD | SS_CENTER,
            50, 80, 180, 30,
            hwnd, NULL,
            ((LPCREATESTRUCT)lParam)->hInstance, NULL
        );
    }
    return 0;

    case WM_HOTKEY:
        if (wParam == HOTKEY_ID && !g_bInScreenshotMode)
        {
            CaptureScreen();
            ShowScreenshotWindow();
        }
        return 0;

    case WM_COMMAND:
        switch (LOWORD(wParam))
        {
        case IDC_SCREENSHOT_BUTTON:
            if (!g_bInScreenshotMode)
            {
                CaptureScreen();
                ShowScreenshotWindow();
            }
            break;

        case IDC_SAVE_BUTTON:
            if (g_pScreenshotImage)
            {
                SaveScreenshotAsPng();
            }
            else
            {
                MessageBox(hwnd, L"Please take a screenshot first!", L"Info", MB_OK | MB_ICONINFORMATION);
            }
            break;
        }
        return 0;

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;

    default:
        return DefWindowProc(hwnd, msg, wParam, lParam);
    }
}

void CaptureScreen()
{
    int nScreenWidth = GetSystemMetrics(SM_CXSCREEN);
    int nScreenHeight = GetSystemMetrics(SM_CYSCREEN);

    g_hDesktopDC = GetDC(NULL);
    g_hMemoryDC = CreateCompatibleDC(g_hDesktopDC);
    g_hDesktopBitmap = CreateCompatibleBitmap(g_hDesktopDC, nScreenWidth, nScreenHeight);
    SelectObject(g_hMemoryDC, g_hDesktopBitmap);

    BitBlt(g_hMemoryDC, 0, 0, nScreenWidth, nScreenHeight, g_hDesktopDC, 0, 0, SRCCOPY);
}

void ShowScreenshotWindow()
{
    g_bInScreenshotMode = TRUE;
    g_bSelecting = FALSE;
    g_ptStart.x = g_ptStart.y = 0;
    g_ptEnd.x = g_ptEnd.y = 0;

    int nScreenWidth = GetSystemMetrics(SM_CXSCREEN);
    int nScreenHeight = GetSystemMetrics(SM_CYSCREEN);

    g_hScreenshotWnd = CreateWindowEx(
        WS_EX_TOPMOST | WS_EX_LAYERED,
        L"ScreenshotToolScreenshotClass",
        L"",
        WS_POPUP,
        0, 0, nScreenWidth, nScreenHeight,
        NULL, NULL, (HINSTANCE)GetWindowLongPtr(g_hMainWnd, GWLP_HINSTANCE), NULL
    );

    SetLayeredWindowAttributes(g_hScreenshotWnd, 0, 255, LWA_ALPHA);

    SetWindowPos(g_hScreenshotWnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    ShowWindow(g_hScreenshotWnd, SW_SHOW);
    UpdateWindow(g_hScreenshotWnd);
    SetForegroundWindow(g_hScreenshotWnd);
}

void HideScreenshotWindow()
{
    if (g_hScreenshotWnd)
    {
        DestroyWindow(g_hScreenshotWnd);
        g_hScreenshotWnd = NULL;
    }

    if (g_hMemoryDC)
    {
        DeleteDC(g_hMemoryDC);
        g_hMemoryDC = NULL;
    }

    if (g_hDesktopDC)
    {
        ReleaseDC(NULL, g_hDesktopDC);
        g_hDesktopDC = NULL;
    }

    if (g_hDesktopBitmap)
    {
        DeleteObject(g_hDesktopBitmap);
        g_hDesktopBitmap = NULL;
    }

    g_bInScreenshotMode = FALSE;
}

void DrawDimmedBackground(HDC hdc, int screenWidth, int screenHeight, int left, int top, int right, int bottom)
{
    HDC hdcMem = CreateCompatibleDC(hdc);
    HBITMAP hBitmap = CreateCompatibleBitmap(hdc, screenWidth, screenHeight);
    HBITMAP hOldBitmap = (HBITMAP)SelectObject(hdcMem, hBitmap);

    BitBlt(hdcMem, 0, 0, screenWidth, screenHeight, hdc, 0, 0, SRCCOPY);

    HBRUSH hBrush = CreateSolidBrush(RGB(0, 0, 0));
    RECT rc;

    if (left > 0)
    {
        SetRect(&rc, 0, 0, left, screenHeight);
        FillRect(hdcMem, &rc, hBrush);
    }
    if (right < screenWidth)
    {
        SetRect(&rc, right, 0, screenWidth, screenHeight);
        FillRect(hdcMem, &rc, hBrush);
    }
    if (top > 0)
    {
        SetRect(&rc, left, 0, right, top);
        FillRect(hdcMem, &rc, hBrush);
    }
    if (bottom < screenHeight)
    {
        SetRect(&rc, left, bottom, right, screenHeight);
        FillRect(hdcMem, &rc, hBrush);
    }

    BLENDFUNCTION blend;
    blend.BlendOp = AC_SRC_OVER;
    blend.BlendFlags = 0;
    blend.SourceConstantAlpha = 100;
    blend.AlphaFormat = 0;

    AlphaBlend(hdc, 0, 0, screenWidth, screenHeight,
               hdcMem, 0, 0, screenWidth, screenHeight,
               blend);

    DeleteObject(hBrush);
    SelectObject(hdcMem, hOldBitmap);
    DeleteObject(hBitmap);
    DeleteDC(hdcMem);
}

LRESULT CALLBACK ScreenshotWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);

        int nScreenWidth = GetSystemMetrics(SM_CXSCREEN);
        int nScreenHeight = GetSystemMetrics(SM_CYSCREEN);

        if (g_hMemoryDC && g_hDesktopBitmap)
        {
            BitBlt(hdc, 0, 0, nScreenWidth, nScreenHeight, g_hMemoryDC, 0, 0, SRCCOPY);
        }

        if (g_bSelecting && (g_ptStart.x != g_ptEnd.x || g_ptStart.y != g_ptEnd.y))
        {
            int left = min(g_ptStart.x, g_ptEnd.x);
            int top = min(g_ptStart.y, g_ptEnd.y);
            int right = max(g_ptStart.x, g_ptEnd.x);
            int bottom = max(g_ptStart.y, g_ptEnd.y);

            DrawDimmedBackground(hdc, nScreenWidth, nScreenHeight, left, top, right, bottom);

            HPEN hPen = CreatePen(PS_SOLID, 2, RGB(255, 0, 0));
            HBRUSH hBrush = (HBRUSH)GetStockObject(NULL_BRUSH);

            HPEN hOldPen = (HPEN)SelectObject(hdc, hPen);
            HBRUSH hOldBrush = (HBRUSH)SelectObject(hdc, hBrush);

            Rectangle(hdc, left, top, right, bottom);

            SelectObject(hdc, hOldPen);
            SelectObject(hdc, hOldBrush);
            DeleteObject(hPen);
        }

        EndPaint(hwnd, &ps);
    }
    return 0;

    case WM_LBUTTONDOWN:
        g_bSelecting = TRUE;
        g_ptStart.x = LOWORD(lParam);
        g_ptStart.y = HIWORD(lParam);
        g_ptEnd = g_ptStart;
        SetCapture(hwnd);
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;

    case WM_MOUSEMOVE:
        if (g_bSelecting)
        {
            g_ptEnd.x = LOWORD(lParam);
            g_ptEnd.y = HIWORD(lParam);
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;

    case WM_LBUTTONUP:
        if (g_bSelecting)
        {
            g_ptEnd.x = LOWORD(lParam);
            g_ptEnd.y = HIWORD(lParam);
            ReleaseCapture();
            g_bSelecting = FALSE;

            int left = min(g_ptStart.x, g_ptEnd.x);
            int top = min(g_ptStart.y, g_ptEnd.y);
            int width = abs(g_ptEnd.x - g_ptStart.x);
            int height = abs(g_ptEnd.y - g_ptStart.y);

            if (width > 0 && height > 0)
            {
                HDC hdcScreen = GetDC(NULL);
                HDC hdcMem = CreateCompatibleDC(hdcScreen);
                HBITMAP hBitmap = CreateCompatibleBitmap(hdcScreen, width, height);
                SelectObject(hdcMem, hBitmap);

                BitBlt(hdcMem, 0, 0, width, height, g_hMemoryDC, left, top, SRCCOPY);

                if (g_pScreenshotImage)
                {
                    delete g_pScreenshotImage;
                }
                if (g_hScreenshotBitmap)
                {
                    DeleteObject(g_hScreenshotBitmap);
                }

                g_hScreenshotBitmap = hBitmap;
                g_pScreenshotImage = HBitmapToGdiPlusBitmap(hBitmap);

                DeleteDC(hdcMem);
                ReleaseDC(NULL, hdcScreen);

                MessageBox(g_hMainWnd, L"Screenshot completed! Click Save button to save the image.", L"Info", MB_OK | MB_ICONINFORMATION);
            }

            HideScreenshotWindow();
        }
        return 0;

    case WM_RBUTTONDOWN:
    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE)
        {
            HideScreenshotWindow();
        }
        return 0;

    case WM_DESTROY:
        return 0;

    default:
        return DefWindowProc(hwnd, msg, wParam, lParam);
    }
}

Gdiplus::Bitmap* HBitmapToGdiPlusBitmap(HBITMAP hBitmap)
{
    return Gdiplus::Bitmap::FromHBITMAP(hBitmap, NULL);
}

int GetEncoderClsid(const WCHAR* format, CLSID* pClsid)
{
    UINT num = 0;
    UINT size = 0;

    Gdiplus::ImageCodecInfo* pImageCodecInfo = NULL;

    Gdiplus::GetImageEncodersSize(&num, &size);
    if (size == 0)
    {
        return -1;
    }

    pImageCodecInfo = (Gdiplus::ImageCodecInfo*)(malloc(size));
    if (pImageCodecInfo == NULL)
    {
        return -1;
    }

    GetImageEncoders(num, size, pImageCodecInfo);

    for (UINT j = 0; j < num; ++j)
    {
        if (wcscmp(pImageCodecInfo[j].MimeType, format) == 0)
        {
            *pClsid = pImageCodecInfo[j].Clsid;
            free(pImageCodecInfo);
            return j;
        }
    }

    free(pImageCodecInfo);
    return -1;
}

void SaveScreenshotAsPng()
{
    if (!g_pScreenshotImage)
    {
        return;
    }

    WCHAR szPath[MAX_PATH] = { 0 };
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_DESKTOPDIRECTORY | CSIDL_FLAG_CREATE, NULL, SHGFP_TYPE_CURRENT, szPath)))
    {
        time_t t;
        struct tm tm;
        time(&t);
        localtime_s(&tm, &t);

        WCHAR szFileName[MAX_PATH] = { 0 };
        StringCchPrintfW(szFileName, MAX_PATH, L"\\screenshot_%04d%02d%02d_%02d%02d%02d.png",
            tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
            tm.tm_hour, tm.tm_min, tm.tm_sec);

        StringCchCatW(szPath, MAX_PATH, szFileName);

        CLSID pngClsid;
        if (GetEncoderClsid(L"image/png", &pngClsid) >= 0)
        {
            Gdiplus::Status status = g_pScreenshotImage->Save(szPath, &pngClsid, NULL);
            if (status == Gdiplus::Ok)
            {
                WCHAR szMsg[MAX_PATH + 100];
                StringCchPrintfW(szMsg, MAX_PATH + 100, L"Image saved to:\n%s", szPath);
                MessageBox(g_hMainWnd, szMsg, L"Save Successful", MB_OK | MB_ICONINFORMATION);
            }
            else
            {
                MessageBox(g_hMainWnd, L"Failed to save image!", L"Error", MB_OK | MB_ICONERROR);
            }
        }
        else
        {
            MessageBox(g_hMainWnd, L"Cannot get PNG encoder!", L"Error", MB_OK | MB_ICONERROR);
        }
    }
    else
    {
        MessageBox(g_hMainWnd, L"Cannot get desktop path!", L"Error", MB_OK | MB_ICONERROR);
    }
}