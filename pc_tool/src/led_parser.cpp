#include "led_parser.hpp"
#include <fstream>
#include <sstream>
#include <iostream>
#include <algorithm>
#include <filesystem>

std::vector<LEDKeyframe> parse_led_script(const std::string& filepath, uint16_t song_id) {
    std::vector<LEDKeyframe> keyframes;
    std::filesystem::path p(filepath);
    std::ifstream file(p);
    if (!file) {
        // Since LED script is optional for a WAV file, returning empty is perfectly valid.
        return keyframes;
    }

    std::string line;
    while (std::getline(file, line)) {
        // Skip empty lines or comment lines
        if (line.empty()) {
            continue;
        }
        
        // Trim leading spaces
        size_t first_char = line.find_first_not_of(" \t\r\n");
        if (first_char == std::string::npos || line[first_char] == '#') {
            continue;
        }

        // Handle bracket container if present (e.g. [1000 | 255 | 0 | 0 | 1])
        size_t start = line.find('[');
        size_t end = line.find(']');
        std::string cleaned = line;
        if (start != std::string::npos && end != std::string::npos && end > start) {
            cleaned = line.substr(start + 1, end - start - 1);
        }

        std::stringstream ss(cleaned);
        std::string part;
        std::vector<std::string> tokens;
        
        while (std::getline(ss, part, '|')) {
            // Trim whitespace from token
            size_t p_start = part.find_first_not_of(" \t\r\n");
            size_t p_end = part.find_last_not_of(" \t\r\n");
            if (p_start != std::string::npos && p_end != std::string::npos) {
                tokens.push_back(part.substr(p_start, p_end - p_start + 1));
            } else {
                tokens.push_back("");
            }
        }

        if (tokens.size() >= 5) {
            try {
                LEDKeyframe kf;
                kf.time_ms = std::stoul(tokens[0]);
                kf.r = static_cast<uint8_t>(std::stoul(tokens[1]));
                kf.g = static_cast<uint8_t>(std::stoul(tokens[2]));
                kf.b = static_cast<uint8_t>(std::stoul(tokens[3]));
                kf.effect = static_cast<uint8_t>(std::stoul(tokens[4]));
                kf.song_id = song_id;
                keyframes.push_back(kf);
            } catch (const std::exception& e) {
                std::cerr << "[Warning] Failed to parse line '" << line << "' in file " << filepath << ": " << e.what() << std::endl;
            }
        }
    }
    return keyframes;
}
