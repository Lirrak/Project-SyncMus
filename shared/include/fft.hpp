#ifndef FFT_HPP
#define FFT_HPP

#include <vector>
#include <complex>
#include <cstdint>

#ifdef USE_FFTW3
#include <fftw3.h>
#endif

/**
 * @file fft.hpp
 * @brief FFT Processor class handles audio windowing and FFT computation.
 * 
 * Under ESP32 (ESP_PLATFORM), it prepares and uses the hardware-accelerated esp-dsp library.
 * Under PC with FFTW3 (USE_FFTW3), it uses the optimized FFTW3 library.
 * Under PC fallback (non-ESP_PLATFORM and non-USE_FFTW3), it uses a lightweight Cooley-Tukey FFT.
 */
class FFTProcessor {
public:
    /**
     * @brief Construct a new FFTProcessor object.
     * @param n_fft FFT size, must be a power of 2 (typically 1024).
     */
    explicit FFTProcessor(uint32_t n_fft);

    /**
     * @brief Destroy the FFTProcessor object.
     */
    ~FFTProcessor();

    /**
     * @brief Computes Hann windowing and real-to-complex FFT, returning magnitude in dB.
     * @param input_samples A vector of input audio samples (must have size equal to n_fft).
     * @return std::vector<float> Magnitude spectrum in decibels (dB), size is (n_fft / 2 + 1).
     */
    std::vector<float> compute_magnitude_db(const std::vector<float>& input_samples);

private:
    uint32_t n_fft;
    std::vector<float> hann_window;

#ifdef ESP_PLATFORM
    // Interleaved complex buffer required by esp-dsp: [real0, imag0, real1, imag1, ...]
    float* esp_dsp_buffer;
#elif defined(USE_FFTW3)
    fftwf_complex* fftw_in;
    fftwf_complex* fftw_out;
    fftwf_plan fftw_p;
#else
    /**
     * @brief Pure C++ Cooley-Tukey Radix-2 FFT fallback for PC environments.
     * @param data In-out complex array of size n_fft.
     */
    void run_cooley_tukey(std::vector<std::complex<float>>& data);
#endif
};

#endif // FFT_HPP
