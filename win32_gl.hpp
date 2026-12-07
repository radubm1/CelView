#pragma once

#include <windows.h>

struct WGL_WindowData {
    HDC hDC;
};

extern HGLRC g_hRC;
extern WGL_WindowData g_MainWindow;
extern int g_Width;
extern int g_Height;

bool CreateDeviceWGL(HWND hWnd, WGL_WindowData* data);
LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
