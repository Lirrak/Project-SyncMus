#ifndef DB_FORMAT_HPP
#define DB_FORMAT_HPP

#include <cstdint>

/**
 * @file db_format.hpp
 * @brief Binary Database Layout Specification for SyncMus.
 * 
 * This file defines the cross-platform binary serialization format for storing the
 * audio fingerprint reference database on Flash/LittleFS (for ESP32) or local files (for PC).
 * 
 * =========================================================================================
 *                              BINARY FILE STRUCTURE LAYOUT
 * =========================================================================================
 * 
 * 1. FILE HEADER [6 Bytes Total]
 *    +-------------------+-----------------------------------------------------------------+
 *    | Field             | Description                                                     |
 *    +-------------------+-----------------------------------------------------------------+
 *    | Magic (4B)        | ASCII "SMUS" (0x53, 0x4D, 0x55, 0x53)                           |
 *    | Num Songs (2B)    | uint16_t, count of registered songs in the database (0 - 65535) |
 *    +-------------------+-----------------------------------------------------------------+
 * 
 * 2. SONG METADATA TABLE [Num Songs * 38 Bytes]
 *    For each song, we store:
 *    +-------------------+-----------------------------------------------------------------+
 *    | Field             | Description                                                     |
 *    +-------------------+-----------------------------------------------------------------+
 *    | Song ID (2B)      | uint16_t, unique identifier of the song                         |
 *    | Song Name (32B)   | char[32], UTF-8 null-terminated string                          |
 *    | Num Hashes (4B)   | uint32_t, count of landmark hashes belonging to this song       |
 *    +-------------------+-----------------------------------------------------------------+
 * 
 * 3. INVERTED INDEX ENTRY TABLE [Total Hashes * 8 Bytes]
 *    A flat array of all landmark hashes across all songs, sorted in ascending order of
 *    `hash_value` to enable O(log N) Binary Search lookup without loading the database into memory.
 *    +-------------------+-----------------------------------------------------------------+
 *    | Field             | Description                                                     |
 *    +-------------------+-----------------------------------------------------------------+
 *    | Hash Value (4B)   | uint32_t, the packed 32-bit landmark fingerprint                |
 *    | Song ID (2B)      | uint16_t, matching song ID                                      |
 *    | Anchor Time (2B)  | uint16_t, original frame offset of the anchor peak (t_anchor)    |
 *    +-------------------+-----------------------------------------------------------------+
 * 
 * =========================================================================================
 *                            CROSS-PLATFORM INTEGRITY DETAILS
 * =========================================================================================
 * - Alignment: Structs are packed using `#pragma pack(push, 1)` to eliminate padding gaps.
 * - Endianness: Little-endian. Both ESP32 (Xtensa / RISC-V) and PC (x86_64) architectures
 *   are native little-endian, enabling direct memcpy serialization/deserialization on both platforms.
 * - Scalability: 16-bit Song ID supports up to 65,535 songs. 16-bit Anchor Time supports up to
 *   65,535 frames (~35 minutes of music per song at 16000Hz sampling rate and 512 hop length).
 */

#pragma pack(push, 1)

/**
 * @brief Represents the file header of the binary fingerprint database.
 */
struct DatabaseHeader {
    uint8_t magic[4];     ///< Magic number: {'S', 'M', 'U', 'S'}
    uint16_t num_songs;   ///< Number of songs registered in the database
};

/**
 * @brief Represents metadata entry for a song in the registry.
 */
struct SongMetadata {
    uint16_t song_id;     ///< Unique ID of the song
    char song_name[32];   ///< Fixed-size, null-terminated song name (UTF-8)
    uint32_t num_hashes;  ///< Number of hashes belonging to this song
    uint32_t num_keyframes; ///< Number of LED keyframes belonging to this song
};

/**
 * @brief Represents a single inverted index record in the database.
 */
struct InvertedIndexEntry {
    uint32_t hash_value;  ///< Packed 32-bit landmark fingerprint
    uint16_t song_id;     ///< ID of the matching song
    uint16_t t_anchor;    ///< Original frame offset of the anchor peak (t_anchor)
};

/**
 * @brief Represents a single LED keyframe record in the database.
 */
struct LEDKeyframe {
    uint32_t time_ms;     ///< Time offset in milliseconds
    uint8_t r;            ///< Red value (0 - 255)
    uint8_t g;            ///< Green value (0 - 255)
    uint8_t b;            ///< Blue value (0 - 255)
    uint8_t effect;       ///< Effect index (e.g. 0 = static, 1 = flash, etc.)
    uint16_t song_id;     ///< Matching song ID
};

#pragma pack(pop)

// Magic bytes helper
inline bool is_magic_valid(const uint8_t magic[4]) {
    return (magic[0] == 'S' && magic[1] == 'M' && magic[2] == 'U' && magic[3] == 'S');
}

#endif // DB_FORMAT_HPP
