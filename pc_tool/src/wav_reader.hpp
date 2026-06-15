#ifndef WAV_READER_HPP
#define WAV_READER_HPP

#include <vector>
#include <string>

/**
 * @brief Reads a WAV file, converts it to Mono 16000Hz (if not already), and normalizes it to [-1.0, 1.0].
 * @param filepath Path to the WAV file.
 * @return std::vector<float> Normalized audio samples.
 */
std::vector<float> read_wav_file(const std::string& filepath);

#endif // WAV_READER_HPP
