#ifndef SERIALIZER_HPP
#define SERIALIZER_HPP

#include <vector>
#include <string>
#include "db_format.hpp"

/**
 * @brief Represents a song fully processed with its audio signature and LED keyframes.
 */
struct CompiledSong {
    uint16_t song_id;
    std::string song_name;
    std::vector<InvertedIndexEntry> hashes;
    std::vector<LEDKeyframe> keyframes;
};

/**
 * @brief Serializes the collected songs into a packed binary database at the specified path.
 * @param output_path Location where the database.bin file will be written.
 * @param songs List of compiled songs.
 * @return True if serialization was successful, False otherwise.
 */
bool serialize_database(const std::string& output_path, const std::vector<CompiledSong>& songs);

#endif // SERIALIZER_HPP
