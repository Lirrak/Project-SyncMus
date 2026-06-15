#include <iostream>
#include <string>
#include <vector>
#include <filesystem>
#include <algorithm>
#include "wav_reader.hpp"
#include "fft.hpp"
#include "fingerprint.hpp"
#include "led_parser.hpp"
#include "serializer.hpp"

namespace fs = std::filesystem;

int main(int argc, char* argv[]) {
    std::cout << "======================================================================" << std::endl;
    std::cout << "               SYNCMUS C++ DATABASE BUILDER TOOL                     " << std::endl;
    std::cout << "======================================================================" << std::endl;

    if (argc < 2) {
        std::cerr << "Usage: " << argv[0] << " <music_directory_path> [output_bin_path]" << std::endl;
        std::cerr << "Example: " << argv[0] << " ./dataMP3 database.bin" << std::endl;
        return 1;
    }

    std::string music_dir = argv[1];
    std::string output_bin = (argc >= 3) ? argv[2] : "database.bin";

    if (!fs::exists(music_dir) || !fs::is_directory(music_dir)) {
        std::cerr << "[Error] Specified path is not a valid directory: " << music_dir << std::endl;
        return 1;
    }

    // 1. Scan for WAV files
    std::vector<std::string> wav_files;
    for (const auto& entry : fs::directory_iterator(music_dir)) {
        if (entry.is_regular_file()) {
            std::string ext = entry.path().extension().string();
            std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
            if (ext == ".wav") {
                wav_files.push_back(entry.path().string());
            }
        }
    }

    std::sort(wav_files.begin(), wav_files.end());

    if (wav_files.empty()) {
        std::cerr << "[Error] No WAV files found in: " << music_dir << std::endl;
        return 1;
    }

    std::cout << "Found " << wav_files.size() << " WAV songs to compile." << std::endl;

    // 2. Instantiate processing classes
    uint32_t n_fft = 1024;
    uint32_t hop_length = 512;
    uint32_t sample_rate = 16000;

    FFTProcessor fft_proc(n_fft);
    AudioFingerprinter fingerprinter(sample_rate, n_fft, hop_length);

    std::vector<CompiledSong> compiled_songs;
    uint16_t song_id_counter = 1;

    for (const auto& filepath_str : wav_files) {
        fs::path filepath(filepath_str);
        std::string song_name = filepath.stem().string();

        std::cout << "\n[" << song_id_counter << "/" << wav_files.size() << "] Processing: '" << song_name << "'..." << std::endl;

        try {
            // 2.1 Read audio
            std::vector<float> audio_samples = read_wav_file(filepath_str);

            // 2.2 Compute Spectrogram using FFTProcessor
            uint32_t num_samples = static_cast<uint32_t>(audio_samples.size());
            uint32_t num_frames = (num_samples - n_fft) / hop_length + 1;
            
            if (num_frames == 0) {
                std::cerr << "  [Warning] Audio file too short, skipping!" << std::endl;
                continue;
            }

            uint32_t bins_per_frame = n_fft / 2 + 1;
            std::vector<float> magnitude_db(num_frames * bins_per_frame);

            for (uint32_t f = 0; f < num_frames; ++f) {
                uint32_t start_idx = f * hop_length;
                std::vector<float> frame_samples(audio_samples.begin() + start_idx, audio_samples.begin() + start_idx + n_fft);
                std::vector<float> frame_mag_db = fft_proc.compute_magnitude_db(frame_samples);
                std::copy(frame_mag_db.begin(), frame_mag_db.end(), magnitude_db.begin() + f * bins_per_frame);
            }

            // 2.3 Detect peaks
            std::vector<Peak> peaks = fingerprinter.detect_peaks(magnitude_db, num_frames);

            // 2.4 Generate hashes
            std::vector<LandmarkHash> hashes = fingerprinter.generate_hashes(peaks);

            std::cout << "  -> Extracted " << peaks.size() << " peaks, registered " << hashes.size() << " hashes." << std::endl;

            // 2.5 Scan for corresponding LED script
            fs::path parent_dir = filepath.parent_path();
            fs::path txt_script_path = parent_dir / (song_name + ".txt");
            fs::path led_script_path = parent_dir / (song_name + ".led");
            
            std::string actual_script_path = "";
            if (fs::exists(txt_script_path)) {
                actual_script_path = txt_script_path.string();
            } else if (fs::exists(led_script_path)) {
                actual_script_path = led_script_path.string();
            }

            std::vector<LEDKeyframe> keyframes;
            if (!actual_script_path.empty()) {
                keyframes = parse_led_script(actual_script_path, song_id_counter);
                std::cout << "  -> Parsed " << keyframes.size() << " LED keyframes from: " << fs::path(actual_script_path).filename().string() << std::endl;
            } else {
                std::cout << "  -> [Notice] No corresponding LED script file found (.txt/.led)." << std::endl;
            }

            // 2.6 Package song
            CompiledSong song;
            song.song_id = song_id_counter++;
            song.song_name = song_name;

            for (const auto& h : hashes) {
                InvertedIndexEntry entry;
                entry.hash_value = h.hash_value;
                entry.song_id = song.song_id;
                entry.t_anchor = h.t_anchor;
                song.hashes.push_back(entry);
            }

            song.keyframes = keyframes;
            compiled_songs.push_back(song);

        } catch (const std::exception& e) {
            std::cerr << "  [Error] Failed to process song '" << song_name << "': " << e.what() << std::endl;
            continue;
        }
    }

    if (compiled_songs.empty()) {
        std::cerr << "\n[Error] No songs were successfully compiled!" << std::endl;
        return 1;
    }

    // 3. Serialize database
    std::cout << "\nSorting and packaging database..." << std::endl;
    bool success = serialize_database(output_bin, compiled_songs);

    std::cout << "======================================================================" << std::endl;
    if (success) {
        std::cout << "  SUCCESSFULLY COMPILED BINARY DATABASE!                              " << std::endl;
        std::cout << "  Output path: " << output_bin << std::endl;
    } else {
        std::cout << "  DATABASE COMPILATION FAILED!" << std::endl;
    }
    std::cout << "======================================================================" << std::endl;

    return success ? 0 : 1;
}
