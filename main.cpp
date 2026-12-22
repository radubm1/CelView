#include <windows.h>
#include <gl/GL.h>
#include <csignal>
#include <cstdlib>
#include <exception>

#include "imgui.h"
#include "imgui_impl_opengl2.h"
#include "imgui_impl_win32.h"

#include "bake.hpp"
#include "dsl.hpp"
#include "editor_state.hpp"
#include "gui_renderer.hpp"
#include "macros.hpp"
#include "regression.hpp"
#include "sheet.hpp"
#include "win32_gl.hpp"

static Sheet* g_emergency_sheet = nullptr;

static void emergency_save() {
    if (g_emergency_sheet) {
        Sheet* target = g_emergency_sheet;
        g_emergency_sheet = nullptr; // Prevent double save
        target->save_to_file("autosave.cel");
        save_baked_cel(*target, "autosave.cel");
    }
}

static BOOL WINAPI console_ctrl_handler(DWORD ctrl_type) {
    switch (ctrl_type) {
        case CTRL_C_EVENT:
        case CTRL_BREAK_EVENT:
        case CTRL_CLOSE_EVENT:
        case CTRL_LOGOFF_EVENT:
        case CTRL_SHUTDOWN_EVENT:
            emergency_save();
            return FALSE; // Allow default OS termination after saving
        default:
            return FALSE;
    }
}

static LONG WINAPI seh_crash_handler(EXCEPTION_POINTERS*) {
    emergency_save();
    return EXCEPTION_EXECUTE_HANDLER;
}

static void signal_handler(int sig) {
    emergency_save();
    std::signal(sig, SIG_DFL);
    std::raise(sig);
}

#include <chrono>
#include <vector>

template <typename Func>
double measure_ms(Func&& fn, int runs = 10) {
    fn(); // warm-up
    double total = 0.0;
    for (int i = 0; i < runs; ++i) {
        auto t0 = std::chrono::high_resolution_clock::now();
        fn();
        auto t1 = std::chrono::high_resolution_clock::now();
        total += std::chrono::duration<double, std::milli>(t1 - t0).count();
    }
    return total / runs;
}

void run_benchmarks() {
    std::printf("\n=== CELVIEW AUTOMATED BENCHMARKS (avg of 10 runs) ===\n");

    // 1. Lant liniar adanc (10.000 celule: A1 -> A2 -> ... -> A10000)
    {
        const uint32_t N = 10000;
        Sheet s;
        double build_ms = measure_ms([&]() {
            s = Sheet();
            s.set_cell(0, 0, "1");
            for (uint32_t r = 1; r < N; ++r) {
                s.set_cell(r, 0, "=A" + std::to_string(r) + "+1");
            }
        });

        double eval_ms = measure_ms([&]() {
            s.set_cell(0, 0, "2"); // forteaza recalcularea lantului
            volatile auto res = s.display_text(N - 1, 0);
            (void)res;
        });

        const char* path = "bench_chain.cel";
        double save_ms = measure_ms([&]() { s.save_to_file(path); });
        double load_ms = measure_ms([&]() {
            Sheet s_tmp;
            s_tmp.load_from_file(path);
        });
        std::remove(path);

        std::printf("[Chain N=%u] Build: %.2f ms | Recalc: %.2f ms | Save: %.2f ms | Load: %.2f ms\n",
                    N, build_ms, eval_ms, save_ms, load_ms);
    }

    // 2. Agregare pe niveluri (10.000 intrari + 1.000 formule SUM)
    {
        const uint32_t N = 10000;
        Sheet s;
        s.set_cell(0, 0, "1");
        for (uint32_t r = 0; r < N; ++r) {
            s.set_cell(r, 0, std::to_string(r % 100));
        }
        for (uint32_t k = 0; k < 1000; ++k) {
            uint32_t start = k * 10 + 1;
            uint32_t end = start + 9;
            s.set_cell(k, 1, "=SUM(A" + std::to_string(start) + ":A" + std::to_string(end) + ")");
        }

        double recalc_ms = measure_ms([&]() {
            s.set_cell(0, 0, "99");
            volatile auto res = s.display_text(0, 1);
            (void)res;
        });

        const char* path = "bench_agg.cel";
        double save_ms = measure_ms([&]() { s.save_to_file(path); });
        double load_ms = measure_ms([&]() {
            Sheet s_tmp;
            s_tmp.load_from_file(path);
        });
        std::remove(path);

        std::printf("[Aggregation 10k+1k] Recalc: %.2f ms | Save: %.2f ms | Load: %.2f ms\n",
                    recalc_ms, save_ms, load_ms);
    }
}

int main() {
    WNDCLASSEXW wc = { sizeof(wc), CS_OWNDC, WndProc, 0L, 0L, GetModuleHandle(nullptr),
                       nullptr, nullptr, nullptr, nullptr, L"CelViewClass", nullptr };
    ::RegisterClassExW(&wc);
    HWND hwnd = ::CreateWindowW(wc.lpszClassName, L"CelView + TMP DSL (GUI)",
                                WS_OVERLAPPEDWINDOW, 100, 100, 1100, 700,
                                nullptr, nullptr, wc.hInstance, nullptr);

    if (!CreateDeviceWGL(hwnd, &g_MainWindow)) return 1;
    wglMakeCurrent(g_MainWindow.hDC, g_hRC);
    ::ShowWindow(hwnd, SW_SHOWDEFAULT);
    ::UpdateWindow(hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();

    ImGuiStyle& style = ImGui::GetStyle();
    style.Colors[ImGuiCol_Header]        = ImVec4(1.00f, 0.55f, 0.00f, 0.45f);
    style.Colors[ImGuiCol_HeaderHovered] = ImVec4(1.00f, 0.55f, 0.00f, 0.70f);
    style.Colors[ImGuiCol_HeaderActive]  = ImVec4(1.00f, 0.55f, 0.00f, 0.90f);
    style.Colors[ImGuiCol_Button]        = ImVec4(0.85f, 0.45f, 0.00f, 0.65f);
    style.Colors[ImGuiCol_ButtonHovered] = ImVec4(0.85f, 0.55f, 0.00f, 0.85f);

    ImGui_ImplWin32_InitForOpenGL(hwnd);
    ImGui_ImplOpenGL2_Init();

    Sheet sheet;
    bool loaded = sheet.load_from_file("autosave.cel");
    if (!loaded) {
        loaded = load_baked_cel(sheet, "autosave.cel");
    }

    // Register all exit / crash / forced-close hooks
    g_emergency_sheet = &sheet;
    std::atexit(emergency_save);
    std::set_terminate([]() { emergency_save(); std::abort(); });
    ::SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
    ::SetUnhandledExceptionFilter(seh_crash_handler);
    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);
    std::signal(SIGABRT, signal_handler);

    MacroRecorder recorder;
    sheet.recorder = &recorder;

    MacroBook<Sheet> macros;
    register_user_macros(macros);
    load_runtime_macros(macros, "user_macros.celmac");

    EditorState state;
    state.macro_names = macros.get_names();

    /*
    if (!loaded && sheet.cells.empty()) {
        sheet.set("A:1"_c, "10");
        sheet.set("A:2"_c, "25");
        sheet.set("A:3"_c, "40");
        sheet.set("A:4"_c, "=SUM(A1:A3)");
    }
    */

    bool done = false;
    while (!done) {
        MSG msg;
        while (::PeekMessage(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            ::TranslateMessage(&msg);
            ::DispatchMessage(&msg);
            if (msg.message == WM_QUIT) done = true;
        }
        if (done) break;

        ImGui_ImplOpenGL2_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        handle_keyboard_input(state, sheet, recorder);
        render_workspace_ui(state, sheet, recorder, macros);
        RenderRegressionWindow(&state.show_reg_window, state.current_reg, state.reg_col_x, state.reg_col_y);

        ImGui::Render();
        glViewport(0, 0, g_Width, g_Height);
        glClearColor(0.10f, 0.10f, 0.12f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
        ::SwapBuffers(g_MainWindow.hDC);
    }

    ImGui_ImplOpenGL2_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(g_hRC);
    ::ReleaseDC(hwnd, g_MainWindow.hDC);
    ::DestroyWindow(hwnd);
    ::UnregisterClassW(wc.lpszClassName, wc.hInstance);

    // Normal exit save right after the main loop finishes
    emergency_save();

    ImGui_ImplOpenGL2_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(g_hRC);
    ::ReleaseDC(hwnd, g_MainWindow.hDC);
    ::DestroyWindow(hwnd);
    ::UnregisterClassW(wc.lpszClassName, wc.hInstance);

    run_benchmarks();
    return 0;
}
