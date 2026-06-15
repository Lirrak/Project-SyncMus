#include "fingerprint.hpp"
#include <cmath>
#include <algorithm>
#include <stdexcept>

AudioFingerprinter::AudioFingerprinter(uint32_t sample_rate, uint32_t n_fft, uint32_t hop_length)
    : sample_rate(sample_rate), n_fft(n_fft), hop_length(hop_length), min_freq(300), max_freq(2000) {
    
    // 1. Calculate 7 logarithmic boundaries from min_freq to max_freq
    band_bins.resize(7);
    double log_min = std::log10(min_freq);
    double log_max = std::log10(max_freq);
    
    for (int i = 0; i < 7; i++) {
        double log_freq = log_min + i * (log_max - log_min) / 6.0;
        double freq = std::pow(10.0, log_freq);
        double bin = freq * static_cast<double>(n_fft) / static_cast<double>(sample_rate);
        band_bins[i] = static_cast<uint16_t>(std::round(bin));
    }
    
    // 2. Guarantee no overlapping or empty bands due to integer rounding
    for (size_t idx = 0; idx < band_bins.size() - 1; idx++) {
        if (band_bins[idx] >= band_bins[idx + 1]) {
            band_bins[idx + 1] = band_bins[idx] + 1;
        }
    }
    
    // 3. Create the 6 non-overlapping frequency bands
    bands.resize(6);
    for (int i = 0; i < 6; i++) {
        bands[i] = std::make_pair(band_bins[i], band_bins[i + 1]);
    }
}

std::vector<Peak> AudioFingerprinter::detect_peaks(const std::vector<float>& magnitude_db, uint32_t num_frames) const {
    std::vector<Peak> peaks;
    uint32_t num_bins = n_fft / 2 + 1;
    
    if (num_frames == 0 || magnitude_db.size() < num_frames * num_bins) {
        return peaks;
    }
    
    // 1. Calculate frame-level dynamic thresholds
    // Over the active region defined from band_bins[0] to band_bins[6]
    std::vector<float> dynamic_thresholds(num_frames);
    uint16_t scan_low = band_bins[0];
    uint16_t scan_high = band_bins[6];
    uint16_t scan_count = scan_high - scan_low;
    
    if (scan_count == 0) {
        return peaks;
    }
    
    for (uint32_t t = 0; t < num_frames; t++) {
        double sum = 0.0;
        uint32_t frame_offset = t * num_bins;
        
        for (uint16_t b = scan_low; b < scan_high; b++) {
            sum += magnitude_db[frame_offset + b];
        }
        double mean = sum / scan_count;
        
        double sum_sq_diff = 0.0;
        for (uint16_t b = scan_low; b < scan_high; b++) {
            double diff = magnitude_db[frame_offset + b] - mean;
            sum_sq_diff += diff * diff;
        }
        double std_dev = std::sqrt(sum_sq_diff / scan_count);
        
        float thresh = static_cast<float>(mean + 1.2 * std_dev);
        // Avoid keeping noise floor peaks by bounding the dynamic threshold at a minimum of -35dB
        dynamic_thresholds[t] = std::max(-35.0f, thresh);
    }
    
    // 2. Perform 1D maximum filter peak detection along the time-axis
    std::vector<float> band_max_freq(num_frames);
    std::vector<uint16_t> band_max_bin(num_frames);
    
    for (const auto& band : bands) {
        uint16_t low_bin = band.first;
        uint16_t high_bin = band.second;
        
        if (low_bin >= high_bin) continue;
        
        // Step 2.1: Find the max frequency bin for each frame inside this band
        for (uint32_t t = 0; t < num_frames; t++) {
            uint32_t frame_offset = t * num_bins;
            float max_val = -1e9f;
            uint16_t max_bin = low_bin;
            
            for (uint16_t b = low_bin; b < high_bin; b++) {
                float val = magnitude_db[frame_offset + b];
                if (val > max_val) {
                    max_val = val;
                    max_bin = b;
                }
            }
            band_max_freq[t] = max_val;
            band_max_bin[t] = max_bin;
        }
        
        // Step 2.2: Apply 1D maximum filter (neighborhood of +/- 10 frames)
        for (uint32_t t = 0; t < num_frames; t++) {
            float val_t = band_max_freq[t];
            
            // Skip processing if below the dynamic threshold of this frame
            if (val_t < dynamic_thresholds[t]) {
                continue;
            }
            
            int32_t start_tau = std::max<int32_t>(0, static_cast<int32_t>(t) - 10);
            int32_t end_tau = std::min(static_cast<int32_t>(num_frames) - 1, static_cast<int32_t>(t) + 10);
            bool is_local_max = true;
            
            for (int32_t tau = start_tau; tau <= end_tau; tau++) {
                if (band_max_freq[tau] > val_t) {
                    is_local_max = false;
                    break;
                }
            }
            
            if (is_local_max) {
                peaks.push_back({
                    static_cast<uint16_t>(t),
                    band_max_bin[t],
                    val_t
                });
            }
        }
    }
    
    // Sort peaks by frame index first, and then by frequency bin to ensure deterministic pairing
    std::sort(peaks.begin(), peaks.end(), [](const Peak& a, const Peak& b) {
        if (a.frame_idx != b.frame_idx) {
            return a.frame_idx < b.frame_idx;
        }
        return a.bin_idx < b.bin_idx;
    });
    
    return peaks;
}

struct CandidatePeak {
    uint16_t t_target;
    uint16_t f_target;
    float val_target;
};

std::vector<LandmarkHash> AudioFingerprinter::generate_hashes(
    const std::vector<Peak>& peaks, uint32_t min_delta_t, uint32_t max_delta_t) const {
    
    std::vector<LandmarkHash> hashes;
    size_t num_peaks = peaks.size();
    
    for (size_t i = 0; i < num_peaks; i++) {
        uint16_t t_anchor = peaks[i].frame_idx;
        uint16_t f_anchor = peaks[i].bin_idx;
        
        std::vector<CandidatePeak> candidates;
        
        // Since peaks are sorted by frame_idx, we search forward
        for (size_t j = i + 1; j < num_peaks; j++) {
            uint16_t t_target = peaks[j].frame_idx;
            uint16_t f_target = peaks[j].bin_idx;
            float val_target = peaks[j].magnitude;
            
            int32_t delta_t = t_target - t_anchor;
            
            if (delta_t < static_cast<int32_t>(min_delta_t)) {
                continue;
            }
            if (delta_t > static_cast<int32_t>(max_delta_t)) {
                break; // Because peaks are sorted by time, subsequent peaks will also exceed max_delta_t
            }
            
            candidates.push_back({t_target, f_target, val_target});
        }
        
        // Sort target candidates by magnitude descending to prioritize highest intensity peaks
        std::sort(candidates.begin(), candidates.end(), [](const CandidatePeak& a, const CandidatePeak& b) {
            return a.val_target > b.val_target;
        });
        
        // Pick up to 3 candidate targets to form landmark pairs
        size_t num_to_pair = std::min(candidates.size(), size_t(3));
        for (size_t k = 0; k < num_to_pair; k++) {
            uint16_t t_target = candidates[k].t_target;
            uint16_t f_target = candidates[k].f_target;
            
            uint8_t delta_t = static_cast<uint8_t>(t_target - t_anchor);
            int16_t delta_f = static_cast<int16_t>(f_target - f_anchor);
            
            uint32_t hash_val = pack_hash(static_cast<uint8_t>(f_anchor), 
                                          static_cast<uint8_t>(f_target), 
                                          delta_t, 
                                          delta_f);
            
            hashes.push_back({hash_val, t_anchor});
        }
    }
    
    return hashes;
}

uint32_t AudioFingerprinter::pack_hash(uint8_t f_anchor, uint8_t f_target, uint8_t delta_t, int16_t delta_f) {
    uint8_t delta_f_biased = static_cast<uint8_t>((delta_f + 128) & 0xFF);
    return (static_cast<uint32_t>(f_anchor) << 24) |
           (static_cast<uint32_t>(f_target) << 16) |
           (static_cast<uint32_t>(delta_t) << 8)  |
           static_cast<uint32_t>(delta_f_biased);
}

void AudioFingerprinter::unpack_hash(uint32_t hash_val, uint8_t& f_anchor, uint8_t& f_target, uint8_t& delta_t, int16_t& delta_f) {
    f_anchor = (hash_val >> 24) & 0xFF;
    f_target = (hash_val >> 16) & 0xFF;
    delta_t  = (hash_val >> 8) & 0xFF;
    uint8_t delta_f_biased = hash_val & 0xFF;
    delta_f  = static_cast<int16_t>(delta_f_biased) - 128;
}
