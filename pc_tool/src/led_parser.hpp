#ifndef LED_PARSER_HPP
#define LED_PARSER_HPP

#include <vector>
#include <string>
#include <cstdint>
#include "db_format.hpp"

/**
 * @brief Parses an LED script text file containing keyframes of format:
 *        [Time (ms) | R | G | B | Effect]
 * @param filepath Path to the LED script text file.
 * @param song_id Unique ID of the matching song.
 * @return std::vector<LEDKeyframe> List of successfully parsed keyframes.
 */
std::vector<LEDKeyframe> parse_led_script(const std::string& filepath, uint16_t song_id);

#endif // LED_PARSER_HPP
