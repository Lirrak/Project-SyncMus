#include "fft.hpp"
#include <cmath>
#include <algorithm>
#include <stdexcept>

#ifdef ESP_PLATFORM
#include "dsps_fft2r.h"
#include "esp_log.h"
static const char* TAG = "FFTProcessor";
#endif

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

FFTProcessor::FFTProcessor(uint32_t n_fft) : n_fft(n_fft) {
    // Check if n_fft is power of 2
    if ((n_fft & (n_fft - 1)) != 0 || n_fft == 0) {
        throw std::invalid_argument("n_fft must be a power of 2");
    }

    // Precompute Hann window: w[n] = 0.5 * (1.0 - cos(2 * pi * n / (M - 1)))
    hann_window.resize(n_fft);
    for (uint32_t i = 0; i < n_fft; i++) {
        hann_window[i] = 0.5f * (1.0f - std::cos(2.0f * static_cast<float>(M_PI) * i / (n_fft - 1)));
    }

#ifdef ESP_PLATFORM
    // Initialize esp-dsp library for radix-2 complex FFT
    esp_err_t err = dsps_fft2r_init_fc32(nullptr, n_fft);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize esp-dsp fft. Error code: %d", err);
    }
    // Buffer size: 2 floats per complex number (real & imaginary)
    esp_dsp_buffer = new float[2 * n_fft];
#elif defined(USE_FFTW3)
    // Allocate FFTW3 input, output buffers and create plan
    fftw_in = (fftwf_complex*) fftwf_malloc(sizeof(fftwf_complex) * n_fft);
    fftw_out = (fftwf_complex*) fftwf_malloc(sizeof(fftwf_complex) * n_fft);
    fftw_p = fftwf_plan_dft_1d(n_fft, fftw_in, fftw_out, FFTW_FORWARD, FFTW_ESTIMATE);
#endif
}

FFTProcessor::~FFTProcessor() {
#ifdef ESP_PLATFORM
    delete[] esp_dsp_buffer;
#elif defined(USE_FFTW3)
    fftwf_destroy_plan(fftw_p);
    fftwf_free(fftw_in);
    fftwf_free(fftw_out);
#endif
}

#ifndef ESP_PLATFORM
void FFTProcessor::run_cooley_tukey(std::vector<std::complex<float>>& data) {
    int n = data.size();
    int log2n = 0;
    while ((1 << log2n) < n) {
        log2n++;
    }

    // Bit reversal permutation
    for (int i = 0; i < n; i++) {
        int rev = 0;
        int temp = i;
        for (int b = 0; b < log2n; b++) {
            rev = (rev << 1) | (temp & 1);
            temp >>= 1;
        }
        if (i < rev) {
            std::swap(data[i], data[rev]);
        }
    }

    // Cooley-Tukey Radix-2 passes
    for (int len = 2; len <= n; len <<= 1) {
        float angle = -2.0f * static_cast<float>(M_PI) / len;
        std::complex<float> wlen(std::cos(angle), std::sin(angle));
        for (int i = 0; i < n; i += len) {
            std::complex<float> w(1.0f, 0.0f);
            for (int j = 0; j < len / 2; j++) {
                std::complex<float> u = data[i + j];
                std::complex<float> v = data[i + j + len / 2] * w;
                data[i + j] = u + v;
                data[i + j + len / 2] = u - v;
                w *= wlen;
            }
        }
    }
}
#endif

std::vector<float> FFTProcessor::compute_magnitude_db(const std::vector<float>& input_samples) {
    if (input_samples.size() < n_fft) {
        throw std::invalid_argument("Input samples size must be at least n_fft");
    }

    std::vector<float> mag_db(n_fft / 2 + 1);

#ifdef ESP_PLATFORM
    // ESP32 Platform: Optimized FFT using esp-dsp
    // 1. Apply Hann window and fill complex buffer (interleaved format)
    for (uint32_t i = 0; i < n_fft; i++) {
        esp_dsp_buffer[2 * i]     = input_samples[i] * hann_window[i]; // Real part
        esp_dsp_buffer[2 * i + 1] = 0.0f;                             // Imaginary part
    }

    // 2. Compute in-place Radix-2 FFT
    dsps_fft2r_fc32(esp_dsp_buffer, n_fft);
    
    // 3. Bit reversal
    dsps_bit_rev2r_fc32(esp_dsp_buffer, n_fft);

    // 4. Extract magnitude and convert to dB
    for (uint32_t k = 0; k <= n_fft / 2; k++) {
        float real = esp_dsp_buffer[2 * k];
        float imag = esp_dsp_buffer[2 * k + 1];
        float magnitude = std::sqrt(real * real + imag * imag);
        // Avoid log(0) by adding a small epsilon 1e-9
        mag_db[k] = 20.0f * std::log10(magnitude + 1e-9f);
    }
#elif defined(USE_FFTW3)
    // PC Platform: Optimized FFTW3 Implementation
    for (uint32_t i = 0; i < n_fft; i++) {
        fftw_in[i][0] = input_samples[i] * hann_window[i]; // Real part
        fftw_in[i][1] = 0.0f;                             // Imag part
    }

    // Execute pre-planned DFT
    fftwf_execute(fftw_p);

    // Extract magnitude and convert to dB
    for (uint32_t k = 0; k <= n_fft / 2; k++) {
        float real = fftw_out[k][0];
        float imag = fftw_out[k][1];
        float magnitude = std::sqrt(real * real + imag * imag);
        mag_db[k] = 20.0f * std::log10(magnitude + 1e-9f);
    }
#else
    // PC Platform: Pure C++ Cooley-Tukey FFT fallback
    // 1. Prepare complex array and apply Hann window
    std::vector<std::complex<float>> complex_buf(n_fft);
    for (uint32_t i = 0; i < n_fft; i++) {
        complex_buf[i] = std::complex<float>(input_samples[i] * hann_window[i], 0.0f);
    }

    // 2. Compute FFT
    run_cooley_tukey(complex_buf);

    // 3. Extract magnitude and convert to dB
    for (uint32_t k = 0; k <= n_fft / 2; k++) {
        float magnitude = std::abs(complex_buf[k]);
        mag_db[k] = 20.0f * std::log10(magnitude + 1e-9f);
    }
#endif

    return mag_db;
}
