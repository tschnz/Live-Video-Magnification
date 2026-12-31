#include "processing/magnification/TemporalFilter.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <vector>

namespace livim {

void iirFilter(const cv::Mat& src, cv::Mat& dst, cv::Mat& lowpassHi, cv::Mat& lowpassLo,
               double coLow, double coHigh) {
    coLow = effectiveLowBlend(coLow);
    cv::addWeighted(lowpassHi, 1.0 - coHigh, src, coHigh, 0.0, lowpassHi);
    cv::addWeighted(lowpassLo, 1.0 - coLow, src, coLow, 0.0, lowpassLo);
    cv::subtract(lowpassHi, lowpassLo, dst);
}

namespace {

// Hz -> DFT bin index; bins between the cutoffs pass.
void createIdealBandpassFilter(cv::Mat& filter, double coLow, double coHigh, double framerate) {
    const double width = filter.cols;
    const double fl = 2.0 * coLow * width / framerate;
    const double fh = 2.0 * coHigh * width / framerate;
    for (int y = 0; y < filter.rows; ++y) {
        float* row = filter.ptr<float>(y);
        for (int x = 0; x < filter.cols; ++x) row[x] = (x >= fl && x <= fh) ? 1.f : 0.f;
    }
}

} // namespace

void idealBandpassLinear(const cv::Mat& src, cv::Mat& dst, double coLow, double coHigh,
                         double framerate) {
    if (coLow == 0.0) coLow += 0.01;
    if (framerate <= 0.0) framerate = 30.0;

    const int channelNrs = src.channels();
    std::vector<cv::Mat> channels(channelNrs);
    cv::split(src, channels);

    for (int c = 0; c < channelNrs; ++c) {
        cv::Mat spectrum;
        cv::dft(channels[c], spectrum, cv::DFT_ROWS | cv::DFT_SCALE);
        cv::Mat mask(spectrum.size(), spectrum.type());
        createIdealBandpassFilter(mask, coLow, coHigh, framerate);
        cv::mulSpectrums(spectrum, mask, spectrum, cv::DFT_ROWS);
        cv::idft(spectrum, channels[c], cv::DFT_ROWS | cv::DFT_SCALE);
    }

    cv::merge(channels, dst);
}

void idealFilter(const cv::Mat& src, cv::Mat& dst, double coLow, double coHigh, double framerate) {
    idealBandpassLinear(src, dst, coLow, coHigh, framerate);
    cv::normalize(dst, dst, 0, 1, cv::NORM_MINMAX);
}

cv::Mat buildIdealBandpassOperator(int width, double coLow, double coHigh, double framerate) {
    cv::Mat identity = cv::Mat::eye(width, width, CV_32FC1);
    cv::Mat op;
    idealBandpassLinear(identity, op, coLow, coHigh, framerate);
    return op;
}

int optimalColorBufferSize(double framerate) {
    unsigned round = static_cast<unsigned>(std::max(2 * static_cast<int>(framerate), 16));
    round--;
    round |= round >> 1;
    round |= round >> 2;
    round |= round >> 4;
    round |= round >> 8;
    round |= round >> 16;
    round++;
    return static_cast<int>(round);
}

namespace {

using cd = std::complex<double>;

// An ordering on complex that lets real roots dominate.
bool sortComplex(cd x, cd y) {
    if (std::real(x) < std::real(y)) return true;
    if (std::real(y) < std::real(x)) return false;
    return std::imag(x) < std::imag(y);
}
bool hasPosImag(const cd& z) { return std::imag(z) > 0; }
bool hasNegImag(const cd& z) { return std::imag(z) < 0; }

// Polynomial coefficients for `roots`, kept sorted with sortComplex() to maintain precision.
std::vector<cd> polynomialCoefficients(std::vector<cd> roots) {
    std::vector<cd> coeffs(roots.size() + 1, 0.0);
    coeffs[0] = 1.0;
    std::sort(roots.begin(), roots.end(), sortComplex);
    unsigned sofar = 1;
    for (unsigned k = 0; k < roots.size(); ++k) {
        const cd w = -roots[k];
        for (unsigned j = sofar; j > 0; --j) coeffs[j] = coeffs[j] * w + coeffs[j - 1];
        coeffs[0] *= w;
        ++sofar;
    }
    std::vector<cd> result = coeffs;

    std::vector<cd> pos_roots = roots;
    pos_roots.erase(std::remove_if(pos_roots.begin(), pos_roots.end(), hasNegImag), pos_roots.end());
    std::sort(pos_roots.begin(), pos_roots.end(), sortComplex);
    std::vector<cd> neg_roots = roots;
    neg_roots.erase(std::remove_if(neg_roots.begin(), neg_roots.end(), hasPosImag), neg_roots.end());
    std::sort(neg_roots.begin(), neg_roots.end(), sortComplex);

    const bool same = neg_roots.size() == pos_roots.size() &&
                      std::equal(pos_roots.begin(), pos_roots.end(), neg_roots.begin());
    if (same)
        for (unsigned k = 0; k < coeffs.size(); ++k) result[k] = std::real(coeffs[k]);
    return result;
}

// Write into a and b the real polynomial transfer function coefficients from gain, zeros and poles.
void zerosPolesToTransferCoefficients(std::vector<cd> zeros, std::vector<cd> poles, double gain,
                                      std::vector<cd>& a, std::vector<cd>& b) {
    a = polynomialCoefficients(poles);
    b = polynomialCoefficients(zeros);
    for (unsigned k = 0; k < b.size(); ++k) b[k] *= gain;
}

// Normalize the polynomial representation of the real transfer coefficients in a and b.
void normalizeCoeffs(std::vector<cd>& b, std::vector<cd>& a) {
    const cd leading = a.front();
    for (unsigned k = 0; k < a.size(); ++k) a[k] = (leading == 0.0) ? 0.0 : a[k] / leading;
    for (unsigned k = 0; k < b.size(); ++k) b[k] = (leading == 0.0) ? 0.0 : b[k] / leading;
}

// Return the binomial coefficient: n choose k.
unsigned choose(unsigned n, unsigned k) {
    if (k > n) return 0;
    if (k * 2 > n) k = n - k;
    if (k == 0) return 1;
    unsigned result = n;
    for (unsigned i = 2; i <= k; ++i) {
        result *= (n - i + 1);
        result /= i;
    }
    return result;
}

// Use the bilinear transform to convert the analog filter coefficients in
// a and b into a digital filter for the sampling frequency fs (1/T).
void bilinearTransform(std::vector<cd>& b, std::vector<cd>& a, double fs) {
    const unsigned D = static_cast<unsigned>(a.size() - 1);
    const unsigned N = static_cast<unsigned>(b.size() - 1);
    const unsigned M = std::max(N, D);

    std::vector<cd> bprime(M + 1, 0.0);
    for (unsigned j = 0; j < M + 1; ++j) {
        cd val = 0.0;
        for (unsigned i = 0; i < N + 1; ++i)
            for (unsigned k = 0; k < i + 1; ++k)
                for (unsigned l = 0; l < M - i + 1; ++l)
                    if (k + l == j)
                        val += cd(choose(i, k)) * cd(choose(M - i, l)) * b[N - i] *
                               std::pow(2.0 * fs, i) * std::pow(-1.0, k);
        bprime[j] = std::real(val);
    }
    std::vector<cd> aprime(M + 1, 0.0);
    for (unsigned j = 0; j < M + 1; ++j) {
        cd val = 0.0;
        for (unsigned i = 0; i < D + 1; ++i)
            for (unsigned k = 0; k < i + 1; ++k)
                for (unsigned l = 0; l < M - i + 1; ++l)
                    if (k + l == j)
                        val += cd(choose(i, k)) * cd(choose(M - i, l)) * a[D - i] *
                               std::pow(2.0 * fs, i) * std::pow(-1.0, k);
        aprime[j] = std::real(val);
    }
    normalizeCoeffs(bprime, aprime);
    a = aprime;
    b = bprime;
}

// Transform the a/b transfer-function coefficients into a low-pass filter with cutoff w0.
// Assumes the transfer function has only real coefficients.
void toLowpass(std::vector<cd>& b, std::vector<cd>& a, double w0) {
    std::vector<double> pwo;
    const int d = static_cast<int>(a.size());
    const int n = static_cast<int>(b.size());
    const int M = std::max(d, n);
    const unsigned start1 = static_cast<unsigned>(std::max(n - d, 0));
    const unsigned start2 = static_cast<unsigned>(std::max(d - n, 0));
    for (int k = M - 1; k > -1; --k) pwo.push_back(std::pow(w0, double(k)));

    unsigned k;
    for (k = start2; k < pwo.size() && k - start2 < b.size(); ++k) {
        if (pwo[k] == 0.0) { b[k - start2] = 0.0; continue; }
        b[k - start2] *= cd(pwo[start1]) / cd(pwo[k]);
    }
    for (k = start1; k < pwo.size() && k - start1 < a.size(); ++k) {
        if (pwo[k] == 0.0) { a[k - start1] = 0.0; continue; }
        a[k - start1] *= cd(pwo[start1]) / cd(pwo[k]);
    }
    normalizeCoeffs(b, a);
}

// Zeros, poles and gain for a filter of order N in normalized Butterworth form. The gain is
// always 1.0, but parameterized to agree with textbooks.
void prototypeAnalogButterworth(unsigned N, std::vector<cd>& zeros, std::vector<cd>& poles,
                                double& gain) {
    static const cd j = cd(0, 1.0);
    for (unsigned k = 1; k < N + 1; ++k)
        poles.push_back(std::exp(j * (2.0 * k - 1) / (2.0 * N) * CV_PI) * j);
    gain = 1.0;
    zeros.clear();
}

} // namespace

// Tangentially warps the Wn input analog frequency to the w0 bandpass cutoff of the resulting
// digital filter. See http://www.robots.ox.ac.uk/~sjrob/Teaching/SP/l6.pdf
void butterworth(unsigned int N, double Wn, std::vector<double>& out_a, std::vector<double>& out_b) {
    static const double fs = 2.0;
    const double w0 = 2.0 * fs * std::tan(CV_PI * Wn / fs);
    std::vector<cd> zeros, poles;
    double gain;
    prototypeAnalogButterworth(N, zeros, poles, gain);
    std::vector<cd> a, b;
    zerosPolesToTransferCoefficients(zeros, poles, gain, a, b);
    toLowpass(b, a, w0);
    bilinearTransform(b, a, fs);
    out_a.clear();
    for (unsigned k = 0; k < a.size(); ++k) out_a.push_back(std::real(a[k]));
    out_b.clear();
    for (unsigned k = 0; k < b.size(); ++k) out_b.push_back(std::real(b[k]));
}

RieszTemporalFilter::RieszTemporalFilter(double frq, double fps,
                                         const std::vector<std::pair<int, int>>& lvlSizes)
    : itsFrequency(frq), itsFramerate(fps), numPyrLvls(lvlSizes.size()) {
    itsRegister0.resize(lvlSizes.size());
    itsRegister1.resize(lvlSizes.size());
    itsPhase.resize(lvlSizes.size());
    for (std::size_t lvl = 0; lvl < lvlSizes.size(); ++lvl) {
        const int rows = lvlSizes[lvl].first;
        const int cols = lvlSizes[lvl].second;
        cos(itsRegister0[lvl]) = cv::Mat(rows, cols, CV_32FC1, cv::Scalar(0));
        sin(itsRegister0[lvl]) = cv::Mat(rows, cols, CV_32FC1, cv::Scalar(0));
        cos(itsRegister1[lvl]) = cv::Mat(rows, cols, CV_32FC1, cv::Scalar(0));
        sin(itsRegister1[lvl]) = cv::Mat(rows, cols, CV_32FC1, cv::Scalar(0));
        cos(itsPhase[lvl]) = cv::Mat(rows, cols, CV_32FC1, cv::Scalar(0));
        sin(itsPhase[lvl]) = cv::Mat(rows, cols, CV_32FC1, cv::Scalar(0));
    }
    computeCoefficients();
}

bool RieszTemporalFilter::coefficientsFinite() const {
    const auto finite = [](double v) { return std::isfinite(v); };
    return std::all_of(itsA.begin(), itsA.end(), finite) &&
           std::all_of(itsB.begin(), itsB.end(), finite);
}

void RieszTemporalFilter::updateFrequency(double f) {
    itsFrequency = f;
    computeCoefficients();
}

void RieszTemporalFilter::updateFramerate(double framerate) {
    itsFramerate = framerate;
    computeCoefficients();
}

void RieszTemporalFilter::computeCoefficients() {
    const double Wn = itsFramerate == 0.0 ? 0.0 : itsFrequency / (itsFramerate / 2.0);
    butterworth(2, Wn, itsA, itsB);
}

namespace {

// Direct Form Type II (Oppenheim and Schafer 3rd Ed., pp. 388-390), assuming a[0] == 1. Each line
// reads the previous value of the register it overwrites.
void biquadDF2InPlace(const cv::Mat& phase, cv::Mat& reg0, cv::Mat& reg1, cv::Mat& result,
                      const std::vector<double>& a, const std::vector<double>& b) {
    cv::addWeighted(phase, b[0], reg0, 1.0, 0.0, result);
    cv::addWeighted(phase, b[1], reg1, 1.0, 0.0, reg0);
    cv::addWeighted(reg0, 1.0, result, -a[1], 0.0, reg0);
    cv::addWeighted(phase, b[2], result, -a[2], 0.0, reg1);
}

} // namespace

void RieszTemporalFilter::IIRTemporalFilter(CompExpMat& result, const CompExpMat& phaseDiff,
                                            int lvl) {
    // Accumulating the quaternionic phase difference is equivalent to phase unwrapping.
    itsPhase[lvl] += phaseDiff;

    biquadDF2InPlace(cos(itsPhase[lvl]), cos(itsRegister0[lvl]), cos(itsRegister1[lvl]), cos(result),
                     itsA, itsB);
    biquadDF2InPlace(sin(itsPhase[lvl]), sin(itsRegister0[lvl]), sin(itsRegister1[lvl]), sin(result),
                     itsA, itsB);
}

void RieszTemporalFilter::resetMat() {
    for (std::size_t lvl = 0; lvl < numPyrLvls; ++lvl) {
        cos(itsRegister0[lvl]).setTo(cv::Scalar(0));
        sin(itsRegister0[lvl]).setTo(cv::Scalar(0));
        cos(itsRegister1[lvl]).setTo(cv::Scalar(0));
        sin(itsRegister1[lvl]).setTo(cv::Scalar(0));
        cos(itsPhase[lvl]).setTo(cv::Scalar(0));
        sin(itsPhase[lvl]).setTo(cv::Scalar(0));
    }
}

} // namespace livim
