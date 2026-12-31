#include <cmath>
#include <cstdio>
#include <utility>

#include <opencv2/core.hpp>

#include "processing/magnification/ComplexMat.hpp"

using namespace livim;

namespace {
bool g_ok = true;

constexpr float g_tol = 1e-5f;

void check(bool cond, const char* name, const char* detail) {
    if (cond) {
        std::printf("  %s: %s -> ok\n", name, detail);
    } else {
        std::printf("  %s: %s -> FAIL\n", name, detail);
        g_ok = false;
    }
}

bool mat1x1Eq(const cv::Mat& m, float expected) {
    if (m.rows != 1 || m.cols != 1 || m.type() != CV_32F) return false;
    const float v = m.at<float>(0, 0);
    return std::fabs(v - expected) < g_tol;
}

bool matAllEq(const cv::Mat& m, float expected) {
    if (m.type() != CV_32F) return false;
    for (int y = 0; y < m.rows; ++y) {
        for (int x = 0; x < m.cols; ++x) {
            const float v = m.at<float>(y, x);
            if (std::fabs(v - expected) >= g_tol) return false;
        }
    }
    return true;
}

bool mat2x2Eq(const cv::Mat& m, float a, float b, float c, float d) {
    if (m.rows != 2 || m.cols != 2 || m.type() != CV_32F) return false;
    const auto at = [&](int y, int x) { return m.at<float>(y, x); };
    return std::fabs(at(0, 0) - a) < g_tol && std::fabs(at(0, 1) - b) < g_tol &&
           std::fabs(at(1, 0) - c) < g_tol && std::fabs(at(1, 1) - d) < g_tol;
}

void testMatAccessorsConst() {
    cv::Mat a = cv::Mat::ones(2, 2, CV_32F) * 2.0f;
    cv::Mat b = cv::Mat::ones(2, 2, CV_32F) * 3.0f;
    ComplexMat p = {a, b};

    const auto r = real(p);
    const auto i = imag(p);
    const auto c = cos(p);
    const auto s = sin(p);
    const auto v = vert(p);
    const auto h = hori(p);

    check(matAllEq(r, 2.0f), "mat_accessor_const_real", "reads pair.first");
    check(matAllEq(i, 3.0f), "mat_accessor_const_imag", "reads pair.second");
    check(matAllEq(c, 2.0f), "mat_accessor_const_cos", "alias for real");
    check(matAllEq(s, 3.0f), "mat_accessor_const_sin", "alias for imag");
    check(matAllEq(v, 2.0f), "mat_accessor_const_vert", "alias for real");
    check(matAllEq(h, 3.0f), "mat_accessor_const_hori", "alias for imag");
}

void testMatAccessorsMutable() {
    cv::Mat a = cv::Mat::ones(2, 2, CV_32F) * 1.0f;
    cv::Mat b = cv::Mat::ones(2, 2, CV_32F) * 2.0f;
    ComplexMat p = {a, b};

    real(p).at<float>(0, 0) = 99.0f;
    imag(p).at<float>(0, 1) = 88.0f;

    check(std::fabs(p.first.at<float>(0, 0) - 99.0f) < g_tol, "mat_accessor_mutable_real",
          "modifies pair.first via ref");
    check(std::fabs(p.second.at<float>(0, 1) - 88.0f) < g_tol, "mat_accessor_mutable_imag",
          "modifies pair.second via ref");
}

void testMatCloneIndependence() {
    cv::Mat a = cv::Mat::ones(2, 2, CV_32F) * 5.0f;
    cv::Mat b = cv::Mat::ones(2, 2, CV_32F) * 6.0f;
    ComplexMat p = {a, b};

    ComplexMat q = clone(p);

    q.first.at<float>(0, 0) = -99.0f;

    check(std::fabs(p.first.at<float>(0, 0) - 5.0f) < g_tol, "mat_clone_independence",
          "original unaffected by clone mutation");
    check(std::fabs(q.first.at<float>(0, 0) - (-99.0f)) < g_tol, "mat_clone_copy",
          "clone holds mutated value");
}

void testMatOpPlusEqualsPair() {
    cv::Mat a = (cv::Mat_<float>(2, 2) << 1, 2, 3, 4);
    cv::Mat b = (cv::Mat_<float>(2, 2) << 1, 1, 1, 1);
    ComplexMat x = {a.clone(), a.clone()};
    ComplexMat y = {b.clone(), b.clone()};

    x += y;

    check(mat2x2Eq(x.first, 2, 3, 4, 5), "mat_op_plusequals_pair_real",
          "[1 2; 3 4] + [1 1; 1 1] = [2 3; 4 5]");
}

void testMatOpPlusEqualScalar() {
    cv::Mat a = cv::Mat::ones(2, 2, CV_32F) * 2.0f;
    ComplexMat x = {a.clone(), a.clone()};

    x *= 0.5f;

    check(matAllEq(x.first, 1.0f), "mat_op_timesequals_scalar_real", "[2 2; 2 2] *= 0.5 = [1 1; 1 1]");
    check(matAllEq(x.second, 1.0f), "mat_op_timesequals_scalar_imag", "both components scaled");
}

void testMatOpPlusNonDestructive() {
    cv::Mat a = (cv::Mat_<float>(2, 2) << 1, 1, 1, 1);
    cv::Mat b = (cv::Mat_<float>(2, 2) << 2, 2, 2, 2);
    ComplexMat x = {a.clone(), a.clone()};
    ComplexMat y = {b.clone(), b.clone()};

    ComplexMat z = x + y;

    check(mat2x2Eq(x.first, 1, 1, 1, 1), "mat_op_plus_nondestructive_x",
          "left operand a=[1 1] unchanged");
    check(mat2x2Eq(y.first, 2, 2, 2, 2), "mat_op_plus_nondestructive_y",
          "right operand b=[2 2] unchanged");
    check(mat2x2Eq(z.first, 3, 3, 3, 3), "mat_op_plus_result", "result c=[3 3]");
}

void testMatOpMinus() {
    cv::Mat a = (cv::Mat_<float>(2, 2) << 5, 6, 7, 8);
    cv::Mat b = (cv::Mat_<float>(2, 2) << 1, 2, 3, 4);
    ComplexMat x = {a.clone(), a.clone()};
    ComplexMat y = {b.clone(), b.clone()};

    ComplexMat z = x - y;

    check(mat2x2Eq(z.first, 4, 4, 4, 4), "mat_op_minus", "[5 6; 7 8] - [1 2; 3 4] = [4 4; 4 4]");
}

void testMatOpTimesElementwise() {
    cv::Mat a = (cv::Mat_<float>(2, 2) << 2, 3, 4, 5);
    cv::Mat b = (cv::Mat_<float>(2, 2) << 2, 2, 2, 2);
    ComplexMat x = {a.clone(), a.clone()};
    ComplexMat y = {b.clone(), b.clone()};

    ComplexMat z = x * y;

    check(mat2x2Eq(z.first, 4, 6, 8, 10), "mat_op_times_elementwise",
          "[2 3; 4 5] * [2 2; 2 2] = [4 6; 8 10]");
}

void testMatOpTimesScalar() {
    cv::Mat a = (cv::Mat_<float>(2, 2) << 2, 3, 4, 5);
    ComplexMat x = {a.clone(), a.clone()};

    ComplexMat z = x * 2.0f;

    check(mat2x2Eq(z.first, 4, 6, 8, 10), "mat_op_times_scalar",
          "[2 3; 4 5] * 2.0 = [4 6; 8 10]");
}

void testMatOpDivideElementwise() {
    cv::Mat a = (cv::Mat_<float>(2, 2) << 6, 8, 10, 12);
    cv::Mat b = (cv::Mat_<float>(2, 2) << 2, 2, 2, 2);
    ComplexMat x = {a.clone(), a.clone()};
    ComplexMat y = {b.clone(), b.clone()};

    ComplexMat z = x / y;

    check(mat2x2Eq(z.first, 3, 4, 5, 6), "mat_op_divide_elementwise",
          "[6 8; 10 12] / [2 2; 2 2] = [3 4; 5 6]");
}

void testMatOpDivideScalar() {
    cv::Mat a = (cv::Mat_<float>(2, 2) << 4, 6, 8, 10);
    ComplexMat x = {a.clone(), a.clone()};

    ComplexMat z = x / 2.0f;

    check(mat2x2Eq(z.first, 2, 3, 4, 5), "mat_op_divide_scalar",
          "[4 6; 8 10] / 2.0 = [2 3; 4 5]");
}

void testMatSquareMagnitude() {
    cv::Mat a = (cv::Mat_<float>(1, 1) << 3.0f);
    cv::Mat b = (cv::Mat_<float>(1, 1) << 4.0f);
    ComplexMat p = {a.clone(), b.clone()};

    cv::Mat result = square(p);

    check(mat1x1Eq(result, 25.0f), "mat_square_magnitude_3_4_5", "|3+4i|^2 = 25");
}

void testMatSquareMagnitude2() {
    cv::Mat a = (cv::Mat_<float>(1, 1) << 5.0f);
    cv::Mat b = (cv::Mat_<float>(1, 1) << 12.0f);
    ComplexMat p = {a.clone(), b.clone()};

    cv::Mat result = square(p);

    check(mat1x1Eq(result, 169.0f), "mat_square_magnitude_5_12_13", "|5+12i|^2 = 169");
}

void testMatChainedInPlace() {
    cv::Mat a = (cv::Mat_<float>(2, 2) << 10, 10, 10, 10);
    cv::Mat b = (cv::Mat_<float>(2, 2) << 3, 3, 3, 3);
    cv::Mat c = (cv::Mat_<float>(2, 2) << 2, 2, 2, 2);
    ComplexMat x = {a.clone(), a.clone()};
    ComplexMat y = {b.clone(), b.clone()};
    ComplexMat z = {c.clone(), c.clone()};

    (x += y) -= z;

    check(matAllEq(x.first, 11.0f), "mat_chained_inplace", "(x += y) -= z chains correctly");
}

void testMatLargeMatrix() {
    cv::Mat a = cv::Mat::ones(64, 64, CV_32F) * 2.0f;
    cv::Mat b = cv::Mat::ones(64, 64, CV_32F) * 3.0f;
    ComplexMat x = {a.clone(), a.clone()};
    ComplexMat y = {b.clone(), b.clone()};

    ComplexMat z = x + y;

    check(matAllEq(z.first, 5.0f), "mat_large_matrix", "64x64 addition [2]+[3]=[5]");
}

} // namespace

int main() {
    std::printf("ComplexMat test suite\n\n");

    testMatAccessorsConst();
    testMatAccessorsMutable();
    testMatCloneIndependence();
    testMatOpPlusEqualsPair();
    testMatOpPlusEqualScalar();
    testMatOpPlusNonDestructive();
    testMatOpMinus();
    testMatOpTimesElementwise();
    testMatOpTimesScalar();
    testMatOpDivideElementwise();
    testMatOpDivideScalar();
    testMatSquareMagnitude();
    testMatSquareMagnitude2();
    testMatChainedInPlace();
    testMatLargeMatrix();

    std::printf("\n%s\n", g_ok ? "All ComplexMat tests passed." : "FAILURES in ComplexMat tests.");
    return g_ok ? 0 : 1;
}
