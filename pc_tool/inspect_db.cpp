#include "db_format.hpp"
#include <iostream>
#include <fstream>
#include <vector>
#include <algorithm>
#include <iomanip>

int main(int argc, char* argv[]) {
    const char* default_db_path = "database.bin";
    const char* db_path = (argc >= 2) ? argv[1] : default_db_path;
    
    std::cout << "======================================================================" << std::endl;
    std::cout << "  SYNCMUS C++ DATABASE INSPECTION SUMMARY" << std::endl;
    std::cout << "======================================================================" << std::endl;
    
    std::ifstream file(db_path, std::ios::binary);
    if (!file) {
        std::cerr << "[Error] Failed to open database file at: " << db_path << std::endl;
        std::cerr << "To specify a custom path, run: " << argv[0] << " <path_to_db_bin>" << std::endl;
        return 1;
    }
    
    // 1. Read and parse Header
    DatabaseHeader header;
    file.read(reinterpret_cast<char*>(&header), sizeof(DatabaseHeader));
    
    if (!is_magic_valid(header.magic)) {
        std::cerr << "[Error] Invalid magic number in database file!" << std::endl;
        return 1;
    }
    
    std::cout << "  Magic Header      : " 
              << header.magic[0] << header.magic[1] << header.magic[2] << header.magic[3] << std::endl;
    std::cout << "  Total Songs       : " << header.num_songs << std::endl;
    
    // 2. Read Song Metadata Registry
    std::vector<SongMetadata> songs(header.num_songs);
    file.read(reinterpret_cast<char*>(songs.data()), header.num_songs * sizeof(SongMetadata));
    
    std::cout << "\n--- REGISTERED SONG INDEX ---" << std::endl;
    std::cout << std::left << std::setw(6) << "ID" 
              << std::setw(30) << "Song Name (UTF-8 Decoded)" 
              << std::right << std::setw(15) << "Hash Count" 
              << std::setw(15) << "LED Keyframes" << std::endl;
    std::cout << "----------------------------------------------------------------------" << std::endl;
    
    uint32_t expected_total_hashes = 0;
    uint32_t expected_total_keyframes = 0;
    for (const auto& song : songs) {
        std::cout << std::left << std::setw(6) << song.song_id 
                  << std::setw(30) << song.song_name 
                  << std::right << std::setw(15) << song.num_hashes 
                  << std::setw(15) << song.num_keyframes << std::endl;
        expected_total_hashes += song.num_hashes;
        expected_total_keyframes += song.num_keyframes;
    }
    std::cout << "----------------------------------------------------------------------" << std::endl;
    std::cout << "  Calculated Cumulative Hashes   : " << expected_total_hashes << std::endl;
    std::cout << "  Calculated Cumulative Keyframes: " << expected_total_keyframes << std::endl;
    
    // 3. Measure Inverted Index size and verify matching hash count
    file.seekg(0, std::ios::end);
    std::streamsize file_size = file.tellg();
    
    std::streamsize metadata_bytes = sizeof(DatabaseHeader) + header.num_songs * sizeof(SongMetadata);
    std::streamsize index_bytes = expected_total_hashes * sizeof(InvertedIndexEntry);
    std::streamsize keyframes_bytes = expected_total_keyframes * sizeof(LEDKeyframe);
    std::streamsize expected_file_size = metadata_bytes + index_bytes + keyframes_bytes;
    
    std::cout << "  File Size on Disk              : " << std::fixed << std::setprecision(2) 
              << static_cast<double>(file_size) / 1024.0 << " KB (" << file_size << " bytes)" << std::endl;
    std::cout << "  Expected Binary Database Size  : " 
              << static_cast<double>(expected_file_size) / 1024.0 << " KB (" << expected_file_size << " bytes)" << std::endl;
    
    if (file_size == expected_file_size) {
        std::cout << "  [STATUS] Integrity Check PASS: Binary file size matches entry counts." << std::endl;
    } else {
        std::cout << "  [STATUS] Integrity Check FAIL: Size mismatch on disk!" << std::endl;
        return 1;
    }
    
    // 4. Load flat tables for verification
    file.seekg(metadata_bytes, std::ios::beg);
    std::vector<InvertedIndexEntry> index_table(expected_total_hashes);
    file.read(reinterpret_cast<char*>(index_table.data()), index_bytes);
    
    std::vector<LEDKeyframe> keyframes_table(expected_total_keyframes);
    file.read(reinterpret_cast<char*>(keyframes_table.data()), keyframes_bytes);
    
    // 5. Demonstrate O(log N) Binary Search Lookup
    if (expected_total_hashes > 0) {
        std::cout << "\n--- BINARY SEARCH QUERY SIMULATION ---" << std::endl;
        
        // Pick a test hash value from the middle of the database
        uint32_t target_hash = index_table[expected_total_hashes / 2].hash_value;
        std::cout << "  Targeting Hash to Lookup    : 0x" << std::hex << std::uppercase << target_hash << std::dec << std::endl;
        
        // Binary Search on index table using lower_bound
        auto lower = std::lower_bound(index_table.begin(), index_table.end(), target_hash, 
            [](const InvertedIndexEntry& entry, uint32_t val) {
                return entry.hash_value < val;
            });
            
        if (lower != index_table.end() && lower->hash_value == target_hash) {
            std::cout << "  [SUCCESS] Binary Search located hash 0x" << std::hex << std::uppercase << target_hash << std::dec << "!" << std::endl;
            
            // Scan all matches
            auto iter = lower;
            int match_count = 0;
            while (iter != index_table.end() && iter->hash_value == target_hash) {
                uint16_t s_id = iter->song_id;
                std::string s_name = "Unknown";
                for (const auto& s : songs) {
                    if (s.song_id == s_id) {
                        s_name = s.song_name;
                        break;
                    }
                }
                std::cout << "    Match #" << ++match_count << ": Song ID = " << s_id 
                          << " ('" << s_name << "'), Original t_anchor = " << iter->t_anchor << " frames" << std::endl;
                iter++;
            }
        } else {
            std::cout << "  [FAILED] Hash not found!" << std::endl;
        }
    }
    
    std::cout << "======================================================================" << std::endl;
    return 0;
}
