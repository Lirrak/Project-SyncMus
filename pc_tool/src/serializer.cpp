#include "serializer.hpp"
#include <fstream>
#include <iostream>
#include <algorithm>
#include <cstring>
#include <filesystem>

bool serialize_database(const std::string& output_path, const std::vector<CompiledSong>& songs) {
    // 1. Prepare Header
    DatabaseHeader header;
    std::memcpy(header.magic, "SMUS", 4);
    header.num_songs = static_cast<uint16_t>(songs.size());

    // 2. Prepare Tables
    std::vector<SongMetadata> metadata_table;
    std::vector<InvertedIndexEntry> flat_inverted_index;
    std::vector<LEDKeyframe> flat_keyframes;

    for (const auto& song : songs) {
        SongMetadata meta;
        meta.song_id = song.song_id;
        
        // Zero-out song_name and copy with null termination
        std::memset(meta.song_name, 0, 32);
        std::strncpy(meta.song_name, song.song_name.c_str(), 31);
        meta.song_name[31] = '\0';

        meta.num_hashes = static_cast<uint32_t>(song.hashes.size());
        meta.num_keyframes = static_cast<uint32_t>(song.keyframes.size());

        metadata_table.push_back(meta);

        // Append to flat inverted index
        flat_inverted_index.insert(flat_inverted_index.end(), song.hashes.begin(), song.hashes.end());

        // Append to flat keyframes
        flat_keyframes.insert(flat_keyframes.end(), song.keyframes.begin(), song.keyframes.end());
    }

    // 3. Sort Inverted Index by hash_value in ascending order (Critical for ESP32 Binary Search)
    std::sort(flat_inverted_index.begin(), flat_inverted_index.end(), 
              [](const InvertedIndexEntry& a, const InvertedIndexEntry& b) {
                  return a.hash_value < b.hash_value;
              });

    // 4. Sort LED keyframes by song_id and then by time_ms
    std::sort(flat_keyframes.begin(), flat_keyframes.end(),
              [](const LEDKeyframe& a, const LEDKeyframe& b) {
                  if (a.song_id != b.song_id) {
                      return a.song_id < b.song_id;
                  }
                  return a.time_ms < b.time_ms;
              });

    // 5. Write to File
    std::ofstream out(std::filesystem::path(output_path), std::ios::binary);
    if (!out) {
        std::cerr << "[Error] Failed to open output file for writing: " << output_path << std::endl;
        return false;
    }

    // Write Header (6 bytes)
    out.write(reinterpret_cast<const char*>(&header), sizeof(DatabaseHeader));

    // Write Song Metadata Table (num_songs * 42 bytes)
    if (!metadata_table.empty()) {
        out.write(reinterpret_cast<const char*>(metadata_table.data()), metadata_table.size() * sizeof(SongMetadata));
    }

    // Write Inverted Index Table (total_hashes * 8 bytes)
    if (!flat_inverted_index.empty()) {
        out.write(reinterpret_cast<const char*>(flat_inverted_index.data()), flat_inverted_index.size() * sizeof(InvertedIndexEntry));
    }

    // Write LED Keyframes Table (total_keyframes * 10 bytes)
    if (!flat_keyframes.empty()) {
        out.write(reinterpret_cast<const char*>(flat_keyframes.data()), flat_keyframes.size() * sizeof(LEDKeyframe));
    }

    out.close();
    std::cout << "[Info] Database serialized successfully to: " << output_path << std::endl;
    std::cout << "  - Number of songs  : " << header.num_songs << std::endl;
    std::cout << "  - Cumulative hashes: " << flat_inverted_index.size() << std::endl;
    std::cout << "  - Total keyframes  : " << flat_keyframes.size() << std::endl;
    return true;
}
