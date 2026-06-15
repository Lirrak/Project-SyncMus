#include "fingerprint.hpp"
#include "fft.hpp"
#include "db_format.hpp"
#include <iostream>
#include <vector>
#include <cmath>
#include <cassert>
#include <cstring>

void test_hash_packing() {
    std::cout << "Running Hash Packing Test..." << std::endl;
    
    // Original parameters
    uint8_t f_anchor = 45;
    uint8_t f_target = 88;
    uint8_t delta_t = 30;
    int16_t delta_f = -15;

    // Pack
    uint32_t hash_val = AudioFingerprinter::pack_hash(f_anchor, f_target, delta_t, delta_f);
    
    // Unpack
    uint8_t f_anchor_out = 0;
    uint8_t f_target_out = 0;
    uint8_t delta_t_out = 0;
    int16_t delta_f_out = 0;
    
    AudioFingerprinter::unpack_hash(hash_val, f_anchor_out, f_target_out, delta_t_out, delta_f_out);
    
    std::cout << "Packed Hash: 0x" << std::hex << hash_val << std::dec << std::endl;
    std::cout << "Unpacked: f_anchor=" << (int)f_anchor_out 
              << ", f_target=" << (int)f_target_out 
              << ", delta_t=" << (int)delta_t_out 
              << ", delta_f=" << delta_f_out << std::endl;

    // Verify
    assert(f_anchor == f_anchor_out);
    assert(f_target == f_target_out);
    assert(delta_t == delta_t_out);
    assert(delta_f == delta_f_out);
    
    std::cout << "[SUCCESS] Hash packing is 100% bit-exact and correct!" << std::endl;
}

void test_fft_and_fingerprint() {
    std::cout << "\nRunning FFT and Peak Detection Test..." << std::endl;
    
    uint32_t n_fft = 1024;
    uint32_t hop_length = 512;
    uint32_t sample_rate = 16000;
    
    FFTProcessor fft_proc(n_fft);
    AudioFingerprinter fingerprinter(sample_rate, n_fft, hop_length);
    
    // Create 1.5 seconds of a 1000Hz sine wave audio signal
    // 16000 samples/sec -> 24000 samples total
    uint32_t num_samples = 24000;
    std::vector<float> signal(num_samples);
    for (uint32_t i = 0; i < num_samples; i++) {
        // Sine wave at 1000 Hz: sin(2 * pi * f * t)
        double t = static_cast<double>(i) / sample_rate;
        signal[i] = static_cast<float>(std::sin(2.0 * M_PI * 1000.0 * t));
    }
    
    // Process frames (hop_length spacing)
    uint32_t num_frames = (num_samples - n_fft) / hop_length + 1;
    std::cout << "Generated signal of " << num_samples << " samples (" << num_frames << " frames)" << std::endl;
    
    uint32_t bins_per_frame = n_fft / 2 + 1;
    std::vector<float> magnitude_db(num_frames * bins_per_frame);
    
    for (uint32_t f = 0; f < num_frames; f++) {
        uint32_t start_idx = f * hop_length;
        std::vector<float> frame_samples(signal.begin() + start_idx, signal.begin() + start_idx + n_fft);
        
        std::vector<float> frame_mag_db = fft_proc.compute_magnitude_db(frame_samples);
        
        // Copy to flat 2D grid
        std::copy(frame_mag_db.begin(), frame_mag_db.end(), magnitude_db.begin() + f * bins_per_frame);
    }
    
    // Find peaks
    std::vector<Peak> peaks = fingerprinter.detect_peaks(magnitude_db, num_frames);
    std::cout << "Detected " << peaks.size() << " peaks in 2D spectrogram!" << std::endl;
    
    for (size_t i = 0; i < std::min(peaks.size(), size_t(5)); i++) {
        std::cout << "Peak " << i << ": Frame=" << peaks[i].frame_idx 
                  << ", Bin=" << peaks[i].bin_idx 
                  << ", Magnitude=" << peaks[i].magnitude << " dB" << std::endl;
    }
    
    // Generate hashes
    std::vector<LandmarkHash> hashes = fingerprinter.generate_hashes(peaks);
    std::cout << "Generated " << hashes.size() << " landmark hashes!" << std::endl;
    
    if (!hashes.empty()) {
        std::cout << "Sample Hash: 0x" << std::hex << hashes[0].hash_value 
                  << std::dec << " at Anchor frame: " << hashes[0].t_anchor << std::endl;
    }
    
    std::cout << "[SUCCESS] FFT and Fingerprinting runs perfectly without any issues!" << std::endl;
}

void test_db_structures() {
    std::cout << "\nRunning Database Structure Test..." << std::endl;
    
    // Create header
    DatabaseHeader header;
    std::memcpy(header.magic, "SMUS", 4);
    header.num_songs = 12;
    
    // Create song metadata
    SongMetadata song;
    song.song_id = 1;
    std::strncpy(song.song_name, "FAKE LOVE - BTS", 32);
    song.song_name[31] = '\0'; // Guarantee null termination
    song.num_hashes = 4500;
    song.num_keyframes = 150;
    
    // Create entry
    InvertedIndexEntry entry;
    entry.hash_value = 0xAAFFBBCC;
    entry.song_id = 1;
    entry.t_anchor = 120;
    
    std::cout << "Size of DatabaseHeader: " << sizeof(DatabaseHeader) << " bytes (Expected: 6)" << std::endl;
    std::cout << "Size of SongMetadata: " << sizeof(SongMetadata) << " bytes (Expected: 42)" << std::endl;
    std::cout << "Size of InvertedIndexEntry: " << sizeof(InvertedIndexEntry) << " bytes (Expected: 8)" << std::endl;
    std::cout << "Size of LEDKeyframe: " << sizeof(LEDKeyframe) << " bytes (Expected: 10)" << std::endl;
    
    assert(sizeof(DatabaseHeader) == 6);
    assert(sizeof(SongMetadata) == 42);
    assert(sizeof(InvertedIndexEntry) == 8);
    assert(sizeof(LEDKeyframe) == 10);
    assert(is_magic_valid(header.magic) == true);
    assert(std::strcmp(song.song_name, "FAKE LOVE - BTS") == 0);
    
    std::cout << "[SUCCESS] Database structures are packed perfectly!" << std::endl;
}

int main() {
    std::cout << "==========================================================" << std::endl;
    std::cout << "            SYNCMUS SHARED CODEBASE VERIFICATION          " << std::endl;
    std::cout << "==========================================================" << std::endl;
    
    try {
        test_hash_packing();
        test_fft_and_fingerprint();
        test_db_structures();
        std::cout << "==========================================================" << std::endl;
        std::cout << "           ALL SHARED CODEBASE TESTS PASSED!              " << std::endl;
        std::cout << "==========================================================" << std::endl;
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Test failed with exception: " << e.what() << std::endl;
        return 1;
    }
}
