#ifndef FINGERPRINT_HPP
#define FINGERPRINT_HPP

#include <vector>
#include <utility>
#include <cstdint>

/**
 * @brief Represents a detected local maximum (peak) on the 2D spectrogram.
 */
struct Peak {
    uint16_t frame_idx; ///< Time frame index of the peak
    uint16_t bin_idx;   ///< Frequency bin index of the peak
    float magnitude;    ///< Peak magnitude value in dB
};

/**
 * @brief Represents a paired landmark hash and its original time offset (t_anchor).
 */
struct LandmarkHash {
    uint32_t hash_value; ///< Packed 32-bit hash value representing (f_anchor, f_target, delta_t, delta_f)
    uint16_t t_anchor;   ///< Time frame index of the anchor peak
};

/**
 * @brief Handles audio fingerprinting tasks, including local maxima peak detection
 * and landmark pairing to generate compact 32-bit hashes.
 */
class AudioFingerprinter {
public:
    /**
     * @brief Construct an AudioFingerprinter with specified DSP configuration.
     * @param sample_rate Audio sample rate (default 16000Hz).
     * @param n_fft Number of FFT points (default 1024).
     * @param hop_length Hop length for STFT (default 512).
     */
    AudioFingerprinter(uint32_t sample_rate = 16000, uint32_t n_fft = 1024, uint32_t hop_length = 512);

    /**
     * @brief Detects local maxima peaks on a 2D spectrogram grid using a dynamic threshold
     * and a 1D maximum filter (time-axis window of +/- 10 frames) within 6 logarithmic bands.
     * 
     * @param magnitude_db Flat 1D vector of size (num_frames * bins_per_frame) where bins_per_frame is (n_fft / 2 + 1).
     * @param num_frames Number of frames in the spectrogram.
     * @return std::vector<Peak> Sorted list of detected peaks, ordered by frame_idx first.
     */
    std::vector<Peak> detect_peaks(const std::vector<float>& magnitude_db, uint32_t num_frames) const;

    /**
     * @brief Pairs detected peaks inside a target zone (+10 to +50 frames from the anchor)
     * and generates compact, memory-optimized 32-bit landmark hashes.
     * 
     * @param peaks List of detected peaks sorted by frame_idx.
     * @param min_delta_t Minimum time offset for the target zone (default 10 frames).
     * @param max_delta_t Maximum time offset for the target zone (default 50 frames).
     * @return std::vector<LandmarkHash> List of landmark hashes representing the audio signature.
     */
    std::vector<LandmarkHash> generate_hashes(const std::vector<Peak>& peaks, 
                                              uint32_t min_delta_t = 10, 
                                              uint32_t max_delta_t = 50) const;

    /**
     * @brief Helper function to pack key parameters into a 32-bit unsigned integer hash.
     * 
     * Packing Format:
     * - f_anchor: 8-bit (bits 24-31)
     * - f_target: 8-bit (bits 16-23)
     * - delta_t:  8-bit (bits 8-15)
     * - delta_f:  8-bit (biased by 128, bits 0-7)
     */
    static uint32_t pack_hash(uint8_t f_anchor, uint8_t f_target, uint8_t delta_t, int16_t delta_f);

    /**
     * @brief Helper function to unpack a 32-bit hash back into its original parameters.
     */
    static void unpack_hash(uint32_t hash_val, uint8_t& f_anchor, uint8_t& f_target, uint8_t& delta_t, int16_t& delta_f);

    // Getters for configuration and internal properties
    uint32_t get_sample_rate() const { return sample_rate; }
    uint32_t get_n_fft() const { return n_fft; }
    uint32_t get_hop_length() const { return hop_length; }
    const std::vector<uint16_t>& get_band_bins() const { return band_bins; }

private:
    uint32_t sample_rate;
    uint32_t n_fft;
    uint32_t hop_length;

    uint32_t min_freq;
    uint32_t max_freq;

    std::vector<uint16_t> band_bins;              ///< Precomputed frequency bin boundaries for logarithmic bands
    std::vector<std::pair<uint16_t, uint16_t>> bands; ///< Precomputed low/high bin pairs for each of the 6 bands
};

#endif // FINGERPRINT_HPP
