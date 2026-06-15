#include <iostream>
#include <vector>
#include <cassert>
#include <fstream>
#include <cstring>
#include <algorithm>
#include "db_format.hpp"
#include "fingerprint.hpp"
#include "led_parser.hpp"
#include "serializer.hpp"

// Simple unit-testing assertions macro
#define TEST_ASSERT(cond, msg) \
    do { \
        if (!(cond)) { \
            std::cerr << "[FAIL] " << msg << " (at " << __FILE__ << ":" << __LINE__ << ")" << std::endl; \
            std::exit(1); \
        } \
    } while (0)

void test_hash_packing_exact() {
    std::cout << "Running Hash Packing and Unpacking Test..." << std::endl;

    // Test Case 1: Standard values
    {
        uint8_t f_anchor = 120;
        uint8_t f_target = 230;
        uint8_t delta_t = 35;
        int16_t delta_f = -45;

        uint32_t packed = AudioFingerprinter::pack_hash(f_anchor, f_target, delta_t, delta_f);

        uint8_t out_f_anchor, out_f_target, out_delta_t;
        int16_t out_delta_f;
        AudioFingerprinter::unpack_hash(packed, out_f_anchor, out_f_target, out_delta_t, out_delta_f);

        TEST_ASSERT(f_anchor == out_f_anchor, "f_anchor mismatch");
        TEST_ASSERT(f_target == out_f_target, "f_target mismatch");
        TEST_ASSERT(delta_t == out_delta_t, "delta_t mismatch");
        TEST_ASSERT(delta_f == out_delta_f, "delta_f mismatch");
    }

    // Test Case 2: Boundary/Maximum values
    {
        uint8_t f_anchor = 255;
        uint8_t f_target = 255;
        uint8_t delta_t = 255;
        int16_t delta_f = 127; // maximum positive offset within 8-bit biased representation

        uint32_t packed = AudioFingerprinter::pack_hash(f_anchor, f_target, delta_t, delta_f);

        uint8_t out_f_anchor, out_f_target, out_delta_t;
        int16_t out_delta_f;
        AudioFingerprinter::unpack_hash(packed, out_f_anchor, out_f_target, out_delta_t, out_delta_f);

        TEST_ASSERT(f_anchor == out_f_anchor, "f_anchor max mismatch");
        TEST_ASSERT(f_target == out_f_target, "f_target max mismatch");
        TEST_ASSERT(delta_t == out_delta_t, "delta_t max mismatch");
        TEST_ASSERT(delta_f == out_delta_f, "delta_f max mismatch");
    }

    // Test Case 3: Negative boundary value
    {
        uint8_t f_anchor = 0;
        uint8_t f_target = 0;
        uint8_t delta_t = 0;
        int16_t delta_f = -128; // maximum negative offset

        uint32_t packed = AudioFingerprinter::pack_hash(f_anchor, f_target, delta_t, delta_f);

        uint8_t out_f_anchor, out_f_target, out_delta_t;
        int16_t out_delta_f;
        AudioFingerprinter::unpack_hash(packed, out_f_anchor, out_f_target, out_delta_t, out_delta_f);

        TEST_ASSERT(f_anchor == out_f_anchor, "f_anchor min mismatch");
        TEST_ASSERT(f_target == out_f_target, "f_target min mismatch");
        TEST_ASSERT(delta_t == out_delta_t, "delta_t min mismatch");
        TEST_ASSERT(delta_f == out_delta_f, "delta_f min mismatch");
    }

    std::cout << "[PASS] Hash packing and unpacking is 100% bit-exact!" << std::endl;
}

void test_led_parser_valid() {
    std::cout << "\nRunning LED Script Parser Test..." << std::endl;

    std::string temp_led_file = "temp_test_script.txt";
    std::ofstream out(temp_led_file);
    out << "# This is a comment\n";
    out << "[1000 | 255 | 128 | 0 | 1]\n";
    out << "  [2500 | 0 | 255 | 64 | 2]  \n"; // spaces and indentations
    out << "4000 | 128 | 0 | 255 | 0\n";     // brackets omitted
    out.close();

    std::vector<LEDKeyframe> kfs = parse_led_script(temp_led_file, 99);

    // Clean up file
    std::remove(temp_led_file.c_str());

    TEST_ASSERT(kfs.size() == 3, "Failed to parse correct number of keyframes");

    // Check first keyframe
    TEST_ASSERT(kfs[0].time_ms == 1000, "kf0 time mismatch");
    TEST_ASSERT(kfs[0].r == 255, "kf0 r mismatch");
    TEST_ASSERT(kfs[0].g == 128, "kf0 g mismatch");
    TEST_ASSERT(kfs[0].b == 0, "kf0 b mismatch");
    TEST_ASSERT(kfs[0].effect == 1, "kf0 effect mismatch");
    TEST_ASSERT(kfs[0].song_id == 99, "kf0 song_id mismatch");

    // Check second keyframe
    TEST_ASSERT(kfs[1].time_ms == 2500, "kf1 time mismatch");
    TEST_ASSERT(kfs[1].r == 0, "kf1 r mismatch");
    TEST_ASSERT(kfs[1].g == 255, "kf1 g mismatch");
    TEST_ASSERT(kfs[1].b == 64, "kf1 b mismatch");
    TEST_ASSERT(kfs[1].effect == 2, "kf1 effect mismatch");

    // Check third keyframe
    TEST_ASSERT(kfs[2].time_ms == 4000, "kf2 time mismatch");
    TEST_ASSERT(kfs[2].r == 128, "kf2 r mismatch");
    TEST_ASSERT(kfs[2].g == 0, "kf2 g mismatch");
    TEST_ASSERT(kfs[2].b == 255, "kf2 b mismatch");
    TEST_ASSERT(kfs[2].effect == 0, "kf2 effect mismatch");

    std::cout << "[PASS] LED script parser parses perfectly and handles all syntax variations!" << std::endl;
}

void test_database_serialization_and_binary_search() {
    std::cout << "\nRunning Database Serialization, Sorting, and Binary Search Test..." << std::endl;

    std::string temp_db_file = "temp_test_database.bin";

    // Prepare 2 fake compiled songs
    std::vector<CompiledSong> songs;
    
    // Song 1
    {
        CompiledSong song1;
        song1.song_id = 1;
        song1.song_name = "Song Alpha";
        
        // Let's add out-of-order hashes
        song1.hashes.push_back({0x55555555, 1, 10});
        song1.hashes.push_back({0x11111111, 1, 15});
        song1.hashes.push_back({0x99999999, 1, 20});

        song1.keyframes.push_back({2000, 255, 0, 0, 1, 1});
        song1.keyframes.push_back({1000, 0, 255, 0, 0, 1}); // out of order time
        
        songs.push_back(song1);
    }

    // Song 2
    {
        CompiledSong song2;
        song2.song_id = 2;
        song2.song_name = "Song Beta";
        
        song2.hashes.push_back({0x77777777, 2, 40});
        song2.hashes.push_back({0x33333333, 2, 45});

        song2.keyframes.push_back({1500, 0, 0, 255, 2, 2});

        songs.push_back(song2);
    }

    // Serialize
    bool ok = serialize_database(temp_db_file, songs);
    TEST_ASSERT(ok == true, "Failed to serialize database");

    // Read back and verify layout
    std::ifstream in(temp_db_file, std::ios::binary);
    TEST_ASSERT(in.good(), "Failed to open serialized database file for reading");

    // 1. Header
    DatabaseHeader header;
    in.read(reinterpret_cast<char*>(&header), sizeof(DatabaseHeader));
    TEST_ASSERT(is_magic_valid(header.magic), "Invalid magic header");
    TEST_ASSERT(header.num_songs == 2, "Song count mismatch");

    // 2. Song Metadata Registry
    std::vector<SongMetadata> metadata(header.num_songs);
    in.read(reinterpret_cast<char*>(metadata.data()), header.num_songs * sizeof(SongMetadata));
    
    TEST_ASSERT(metadata[0].song_id == 1, "Song 0 ID mismatch");
    TEST_ASSERT(std::strcmp(metadata[0].song_name, "Song Alpha") == 0, "Song 0 Name mismatch");
    TEST_ASSERT(metadata[0].num_hashes == 3, "Song 0 hash count mismatch");
    TEST_ASSERT(metadata[0].num_keyframes == 2, "Song 0 keyframes count mismatch");

    TEST_ASSERT(metadata[1].song_id == 2, "Song 1 ID mismatch");
    TEST_ASSERT(std::strcmp(metadata[1].song_name, "Song Beta") == 0, "Song 1 Name mismatch");
    TEST_ASSERT(metadata[1].num_hashes == 2, "Song 1 hash count mismatch");
    TEST_ASSERT(metadata[1].num_keyframes == 1, "Song 1 keyframes count mismatch");

    // 3. Inverted Index (must be sorted in ascending order of hash_value)
    uint32_t total_hashes = metadata[0].num_hashes + metadata[1].num_hashes;
    std::vector<InvertedIndexEntry> index_table(total_hashes);
    in.read(reinterpret_cast<char*>(index_table.data()), total_hashes * sizeof(InvertedIndexEntry));

    // Verify sort order
    for (size_t i = 1; i < index_table.size(); ++i) {
        TEST_ASSERT(index_table[i-1].hash_value <= index_table[i].hash_value, "Inverted index is not correctly sorted!");
    }

    // Expected order of hashes: 0x11111111, 0x33333333, 0x55555555, 0x77777777, 0x99999999
    TEST_ASSERT(index_table[0].hash_value == 0x11111111, "Index 0 hash mismatch");
    TEST_ASSERT(index_table[1].hash_value == 0x33333333, "Index 1 hash mismatch");
    TEST_ASSERT(index_table[2].hash_value == 0x55555555, "Index 2 hash mismatch");
    TEST_ASSERT(index_table[3].hash_value == 0x77777777, "Index 3 hash mismatch");
    TEST_ASSERT(index_table[4].hash_value == 0x99999999, "Index 4 hash mismatch");

    // 4. LED Keyframe Registry (must be sorted by song_id, then time_ms)
    uint32_t total_keyframes = metadata[0].num_keyframes + metadata[1].num_keyframes;
    std::vector<LEDKeyframe> keyframes_table(total_keyframes);
    in.read(reinterpret_cast<char*>(keyframes_table.data()), total_keyframes * sizeof(LEDKeyframe));

    // Verify sort order
    TEST_ASSERT(keyframes_table[0].song_id == 1 && keyframes_table[0].time_ms == 1000, "Keyframe 0 mismatch");
    TEST_ASSERT(keyframes_table[1].song_id == 1 && keyframes_table[1].time_ms == 2000, "Keyframe 1 mismatch");
    TEST_ASSERT(keyframes_table[2].song_id == 2 && keyframes_table[2].time_ms == 1500, "Keyframe 2 mismatch");

    in.close();

    // 5. Binary Search simulation on sorted Index Table (O(log N) lookup)
    uint32_t target_hash = 0x55555555;
    auto it = std::lower_bound(index_table.begin(), index_table.end(), target_hash,
        [](const InvertedIndexEntry& entry, uint32_t val) {
            return entry.hash_value < val;
        });

    TEST_ASSERT(it != index_table.end() && it->hash_value == target_hash, "Binary Search failed to find target hash!");
    TEST_ASSERT(it->song_id == 1, "Found target hash mapped to incorrect song ID");
    TEST_ASSERT(it->t_anchor == 10, "Found target hash mapped to incorrect frame offset");

    // Clean up database file
    std::remove(temp_db_file.c_str());

    std::cout << "[PASS] Database serialized, sorted on-disk table layout, and fast Binary Search works with absolute correctness!" << std::endl;
}

int main() {
    std::cout << "==========================================================" << std::endl;
    std::cout << "              SYNCMUS PC TOOL UNIT TESTS                  " << std::endl;
    std::cout << "==========================================================" << std::endl;

    test_hash_packing_exact();
    test_led_parser_valid();
    test_database_serialization_and_binary_search();

    std::cout << "==========================================================" << std::endl;
    std::cout << "               ALL UNIT TESTS PASSED!                     " << std::endl;
    std::cout << "==========================================================" << std::endl;
    return 0;
}
