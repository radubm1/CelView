#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>
#include "sheet.hpp"

struct RegressionResult {
    bool valid = false;
    double slope = 0.0;
    double intercept = 0.0;
    double mse = 0.0;
    double r2 = 0.0;
    std::vector<std::pair<double, double>> points;
};

int parse_col_name(const std::string& tok);
RegressionResult compute_mse_regression(Sheet& sheet, uint32_t col_x, uint32_t col_y, uint32_t max_rows = 100);
void RenderRegressionWindow(bool* p_open, const RegressionResult& reg, const std::string& lx, const std::string& ly);
