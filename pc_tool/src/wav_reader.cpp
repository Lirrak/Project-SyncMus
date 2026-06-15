#define DR_WAV_IMPLEMENTATION
#include "dr_wav.h"
#include "wav_reader.hpp"
#include <stdexcept>
#include <iostream>
#include <filesystem>

std::vector<float> read_wav_file(const std::string& filepath) {
    drwav wav;
#ifdef _WIN32
    std::filesystem::path p(filepath);
    if (!drwav_init_file_w(&wav, p.c_str(), NULL)) {
        throw std::runtime_error("Failed to open WAV file: " + filepath);
    }
#else
    if (!drwav_init_file(&wav, filepath.c_str(), NULL)) {
        throw std::runtime_error("Failed to open WAV file: " + filepath);
    }
#endif

    if (wav.sampleRate != 16000) {
        std::cout << "[Warning] File " << filepath << " sample rate is " << wav.sampleRate 
                  << "Hz, but expected 16000Hz. Audio might be processed incorrectly." << std::endl;
    }
    if (wav.channels != 1) {
        std::cout << "[Warning] File " << filepath << " has " << wav.channels 
                  << " channels, but expected 1 (Mono). Downmixing to Mono." << std::endl;
    }

    // Read all samples as float
    size_t total_samples = wav.totalPCMFrameCount * wav.channels;
    std::vector<float> raw_samples(total_samples);
    drwav_uint64 frames_read = drwav_read_pcm_frames_f32(&wav, wav.totalPCMFrameCount, raw_samples.data());
    
    drwav_uninit(&wav);

    if (frames_read == 0) {
        throw std::runtime_error("No PCM frames read from WAV file: " + filepath);
    }

    // Downmix to Mono if stereo/multichannel
    if (wav.channels > 1) {
        size_t mono_size = frames_read;
        std::vector<float> mono_samples(mono_size);
        for (size_t i = 0; i < mono_size; ++i) {
            float sum = 0.0f;
            for (unsigned int c = 0; c < wav.channels; ++c) {
                sum += raw_samples[i * wav.channels + c];
            }
            mono_samples[i] = sum / wav.channels;
        }
        return mono_samples;
    }

    return raw_samples;
}
