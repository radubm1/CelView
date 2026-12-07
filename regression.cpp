#include "regression.hpp"
#include "imgui.h"
#include <algorithm>
#include <cctype>
#include <cmath>

int parse_col_name(const std::string& tok) {
    if (tok.empty()) return -1;
    uint32_t col = 0;
    for (char ch : tok) {
        if (!std::isalpha(static_cast<unsigned char>(ch))) return -1;
        col = col * 26 + (std::toupper(static_cast<unsigned char>(ch)) - 'A' + 1);
    }
    return static_cast<int>(col - 1);
}

RegressionResult compute_mse_regression(Sheet& sheet, uint32_t col_x, uint32_t col_y, uint32_t max_rows) {
    RegressionResult res;
    for (uint32_t r = 0; r < max_rows; ++r) {
        CellValue vx = sheet.evaluate(r, col_x);
        CellValue vy = sheet.evaluate(r, col_y);
        if (std::holds_alternative<double>(vx) && std::holds_alternative<double>(vy)) {
            res.points.emplace_back(std::get<double>(vx), std::get<double>(vy));
        }
    }
    size_t n = res.points.size();
    if (n < 2) return res;

    double sum_x = 0, sum_y = 0, sum_xy = 0, sum_xx = 0;
    for (const auto& [x, y] : res.points) {
        sum_x += x; sum_y += y; sum_xy += x * y; sum_xx += x * x;
    }
    double denom = n * sum_xx - sum_x * sum_x;
    if (std::abs(denom) < 1e-12) return res;

    res.slope = (n * sum_xy - sum_x * sum_y) / denom;
    res.intercept = (sum_y - res.slope * sum_x) / n;

    double mean_y = sum_y / n;
    double ss_res = 0.0, ss_tot = 0.0;
    for (const auto& [x, y] : res.points) {
        double y_hat = res.slope * x + res.intercept;
        double err = y - y_hat;
        ss_res += err * err;
        ss_tot += (y - mean_y) * (y - mean_y);
    }
    res.mse = ss_res / n;
    res.r2 = (ss_tot > 1e-12) ? (1.0 - ss_res / ss_tot) : 1.0;
    res.valid = true;
    return res;
}

void RenderRegressionWindow(bool* p_open, const RegressionResult& reg, const std::string& lx, const std::string& ly) {
    if (!*p_open) return;
    ImGui::SetNextWindowSize(ImVec2(520, 400), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("MSE Linear Regression Plot", p_open)) {
        if (!reg.valid) {
            ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f),
                "Invalid data: Need at least 2 numeric (X, Y) pairs with distinct X values.");
        } else {
            ImGui::Text("Model: %s = %.4f * %s + %.4f   |   MSE: %.4f   |   R^2: %.4f",
                        ly.c_str(), reg.slope, lx.c_str(), reg.intercept, reg.mse, reg.r2);
            ImGui::Separator();

            ImVec2 canvas_p0 = ImGui::GetCursorScreenPos();
            ImVec2 canvas_sz = ImGui::GetContentRegionAvail();
            if (canvas_sz.x < 100.0f) canvas_sz.x = 100.0f;
            if (canvas_sz.y < 100.0f) canvas_sz.y = 100.0f;
            ImVec2 canvas_p1 = ImVec2(canvas_p0.x + canvas_sz.x, canvas_p0.y + canvas_sz.y);

            ImDrawList* draw_list = ImGui::GetWindowDrawList();
            draw_list->AddRectFilled(canvas_p0, canvas_p1, IM_COL32(25, 25, 28, 255));
            draw_list->AddRect(canvas_p0, canvas_p1, IM_COL32(255, 140, 0, 180));

            double min_x = reg.points[0].first, max_x = reg.points[0].first;
            double min_y = reg.points[0].second, max_y = reg.points[0].second;
            for (const auto& [x, y] : reg.points) {
                min_x = std::min(min_x, x); max_x = std::max(max_x, x);
                min_y = std::min(min_y, y); max_y = std::max(max_y, y);
            }
            double y_start = reg.slope * min_x + reg.intercept;
            double y_end   = reg.slope * max_x + reg.intercept;
            min_y = std::min({min_y, y_start, y_end});
            max_y = std::max({max_y, y_start, y_end});

            if (std::abs(max_x - min_x) < 1e-9) { min_x -= 1.0; max_x += 1.0; }
            if (std::abs(max_y - min_y) < 1e-9) { min_y -= 1.0; max_y += 1.0; }

            const float pad = 30.0f;
            auto to_screen = [&](double x, double y) -> ImVec2 {
                float nx = static_cast<float>((x - min_x) / (max_x - min_x));
                float ny = static_cast<float>((y - min_y) / (max_y - min_y));
                return ImVec2(
                    canvas_p0.x + pad + nx * (canvas_sz.x - 2 * pad),
                    canvas_p1.y - pad - ny * (canvas_sz.y - 2 * pad)
                );
            };

            draw_list->AddLine(to_screen(min_x, y_start), to_screen(max_x, y_end),
                               IM_COL32(255, 140, 0, 255), 2.5f);

            for (const auto& [x, y] : reg.points) {
                ImVec2 pt = to_screen(x, y);
                draw_list->AddCircleFilled(pt, 5.0f, IM_COL32(80, 220, 255, 255));
            }
        }
    }
    ImGui::End();
}
