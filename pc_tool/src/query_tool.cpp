#include <iostream>
#include <string>
#include <vector>
#include <fstream>
#include <algorithm>
#include <unordered_map>
#include <map>
#include <iomanip>
#include <filesystem>
#include "db_format.hpp"
#include "wav_reader.hpp"
#include "fft.hpp"
#include "fingerprint.hpp"

namespace fs = std::filesystem;

struct RecognitionMatch {
    uint16_t song_id;
    std::string song_name;
    int32_t peak_offset;
    uint32_t peak_votes;
    uint32_t total_votes;
};

int main(int argc, char* argv[]) {
    std::cout << "======================================================================" << std::endl;
    std::cout << "            SYNCMUS C++ REAL-TIME QUERY MATCHING ENGINE               " << std::endl;
    std::cout << "======================================================================" << std::endl;

    if (argc < 3) {
        std::cerr << "Usage: " << argv[0] << " <database_bin_path> <query_wav_path>" << std::endl;
        std::cerr << "Example: " << argv[0] << " database.bin query_mic.wav" << std::endl;
        return 1;
    }

    std::string db_path = argv[1];
    std::string query_path = argv[2];

    // 1. Load the database.bin into memory
    std::ifstream file(db_path, std::ios::binary);
    if (!file) {
        std::cerr << "[Error] Failed to open database file: " << db_path << std::endl;
        return 1;
    }

    DatabaseHeader header;
    file.read(reinterpret_cast<char*>(&header), sizeof(DatabaseHeader));
    if (!is_magic_valid(header.magic)) {
        std::cerr << "[Error] Invalid magic header SMUS" << std::endl;
        return 1;
    }

    std::vector<SongMetadata> songs(header.num_songs);
    file.read(reinterpret_cast<char*>(songs.data()), header.num_songs * sizeof(SongMetadata));

    uint32_t expected_total_hashes = 0;
    uint32_t expected_total_keyframes = 0;
    for (const auto& s : songs) {
        expected_total_hashes += s.num_hashes;
        expected_total_keyframes += s.num_keyframes;
    }

    std::vector<InvertedIndexEntry> index_table(expected_total_hashes);
    file.read(reinterpret_cast<char*>(index_table.data()), expected_total_hashes * sizeof(InvertedIndexEntry));
    file.close();

    std::cout << "[Info] Loaded " << header.num_songs << " registered songs and " 
              << index_table.size() << " landmark reference hashes." << std::endl;

    // 2. Read and process query WAV file
    std::cout << "[Info] Processing query recording: '" << fs::path(query_path).filename().string() << "'..." << std::endl;
    std::vector<float> audio_samples;
    try {
        audio_samples = read_wav_file(query_path);
    } catch (const std::exception& e) {
        std::cerr << "[Error] Failed to read query WAV file: " << e.what() << std::endl;
        return 1;
    }

    uint32_t n_fft = 1024;
    uint32_t hop_length = 512;
    uint32_t sample_rate = 16000;

    FFTProcessor fft_proc(n_fft);
    AudioFingerprinter fingerprinter(sample_rate, n_fft, hop_length);

    uint32_t num_samples = static_cast<uint32_t>(audio_samples.size());
    uint32_t num_frames = (num_samples - n_fft) / hop_length + 1;

    if (num_frames == 0) {
        std::cerr << "[Error] Recording segment is too short to fingerprint!" << std::endl;
        return 1;
    }

    uint32_t bins_per_frame = n_fft / 2 + 1;
    std::vector<float> magnitude_db(num_frames * bins_per_frame);

    for (uint32_t f = 0; f < num_frames; ++f) {
        uint32_t start_idx = f * hop_length;
        std::vector<float> frame_samples(audio_samples.begin() + start_idx, audio_samples.begin() + start_idx + n_fft);
        std::vector<float> frame_mag_db = fft_proc.compute_magnitude_db(frame_samples);
        std::copy(frame_mag_db.begin(), frame_mag_db.end(), magnitude_db.begin() + f * bins_per_frame);
    }

    std::vector<Peak> peaks = fingerprinter.detect_peaks(magnitude_db, num_frames);
    std::vector<LandmarkHash> query_hashes = fingerprinter.generate_hashes(peaks);

    std::cout << "  -> Extracted " << peaks.size() << " peaks, generated " << query_hashes.size() << " landmark hashes." << std::endl;

    if (query_hashes.empty()) {
        std::cerr << "[Error] No stable landmark hashes found. Make sure audio is not silent!" << std::endl;
        return 1;
    }

    // 3. Fast O(log N) Matching and Alignment Voting
    // match_votes[song_id][offset] = count of matchings
    std::unordered_map<uint16_t, std::unordered_map<int32_t, uint32_t>> match_votes;

    for (const auto& q_h : query_hashes) {
        uint32_t target_hash = q_h.hash_value;
        uint16_t t_query = q_h.t_anchor;

        // Perform Binary Search lookup
        auto lower = std::lower_bound(index_table.begin(), index_table.end(), target_hash,
            [](const InvertedIndexEntry& entry, uint32_t val) {
                return entry.hash_value < val;
            });

        // Scan all matching elements in the database
        auto iter = lower;
        while (iter != index_table.end() && iter->hash_value == target_hash) {
            uint16_t song_id = iter->song_id;
            uint16_t t_original = iter->t_anchor;
            int32_t offset = static_cast<int32_t>(t_original) - static_cast<int32_t>(t_query);
            
            match_votes[song_id][offset]++;
            iter++;
        }
    }

    if (match_votes.empty()) {
        std::cout << "\n======================================================================" << std::endl;
        std::cout << "  [RESULT] UNKNOWN SONG - No matches found in the reference database." << std::endl;
        std::cout << "======================================================================" << std::endl;
        return 0;
    }

    // 4. Score and sort candidates
    std::vector<RecognitionMatch> candidates;

    for (const auto& song_entry : match_votes) {
        uint16_t song_id = song_entry.first;
        const auto& offsets = song_entry.second;

        // Find the best offset for this song
        int32_t best_offset = 0;
        uint32_t max_votes = 0;
        uint32_t total_song_votes = 0;

        for (const auto& offset_entry : offsets) {
            total_song_votes += offset_entry.second;
            if (offset_entry.second > max_votes) {
                max_votes = offset_entry.second;
                best_offset = offset_entry.first;
            }
        }

        // Retrieve song name
        std::string name = "Unknown";
        for (const auto& s : songs) {
            if (s.song_id == song_id) {
                name = s.song_name;
                break;
            }
        }

        candidates.push_back({song_id, name, best_offset, max_votes, total_song_votes});
    }

    // Sort candidates by peak votes descending
    std::sort(candidates.begin(), candidates.end(), [](const RecognitionMatch& a, const RecognitionMatch& b) {
        return a.peak_votes > b.peak_votes;
    });

    // 5. Display results table
    std::cout << "\n--- TOP MATCHES CANDIDATES ---" << std::endl;
    std::cout << std::left << std::setw(6) << "Rank" 
              << std::setw(30) << "Song Name" 
              << std::right << std::setw(20) << "Peak Offset (Frames)" 
              << std::setw(12) << "Peak Votes" 
              << std::setw(12) << "Total Votes" << std::endl;
    std::cout << "----------------------------------------------------------------------" << std::endl;

    for (size_t rank = 0; rank < std::min(candidates.size(), size_t(5)); ++rank) {
        std::cout << std::left << std::setw(6) << (rank + 1)
                  << std::setw(30) << candidates[rank].song_name
                  << std::right << std::setw(20) << candidates[rank].peak_offset
                  << std::setw(12) << candidates[rank].peak_votes
                  << std::setw(12) << candidates[rank].total_votes << std::endl;
    }
    std::cout << "----------------------------------------------------------------------" << std::endl;

    // Output final decision
    const auto& winner = candidates[0];
    // Threshold check to avoid false positives (e.g. at least 5 peak alignment votes)
    if (winner.peak_votes >= 5) {
        double confidence = (winner.total_votes > 0) ? (static_cast<double>(winner.peak_votes) / winner.total_votes * 100.0) : 0.0;
        std::cout << "\n======================================================================" << std::endl;
        std::cout << "  [SUCCESS] RECOGNIZED SONG: '" << winner.song_name << "'" << std::endl;
        std::cout << "  - Alignment Offset : " << winner.peak_offset << " frames" << std::endl;
        std::cout << "  - Peak Vote Count  : " << winner.peak_votes << " matches" << std::endl;
        std::cout << "  - Offset Confidence : " << std::fixed << std::setprecision(1) << confidence << "%" << std::endl;
        std::cout << "======================================================================" << std::endl;
    } else {
        std::cout << "\n======================================================================" << std::endl;
        std::cout << "  [RESULT] UNKNOWN SONG - Confident match threshold not reached." << std::endl;
        std::cout << "======================================================================" << std::endl;
    }

    return 0;
}
