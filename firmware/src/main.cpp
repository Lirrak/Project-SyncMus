#include <Arduino.h>
#include <LittleFS.h>
#include <Adafruit_NeoPixel.h>
#include <Adafruit_SSD1306.h>
#include <Adafruit_GFX.h>
#include <Wire.h>
#include <vector>
#include <algorithm>
#include <unordered_map>
#include <cmath>
#include <cstring>

#include "driver/i2s.h"
#include "fft.hpp"
#include "fingerprint.hpp"
#include "db_format.hpp"

// ============================================================================
//                                CONFIGURATION
// ============================================================================
#define I2S_PORT            I2S_NUM_0
#define PIN_I2S_SCK         12
#define PIN_I2S_WS          13
#define PIN_I2S_SD          11

#define PIN_LED_DIN         4
#define NUM_LEDS            30

#define PIN_OLED_SDA        17
#define PIN_OLED_SCL        18
#define SCREEN_WIDTH        128
#define SCREEN_HEIGHT       64
#define OLED_RESET          -1
#define SCREEN_ADDRESS      0x3C

#define SAMPLE_RATE         16000
#define N_FFT               1024
#define HOP_LENGTH          512
#define BINS_PER_FRAME      (N_FFT / 2 + 1) // 513 bins

#define SPECTROGRAM_MAX_FRAMES 50 // ~1.6 seconds of rolling history
#define CONFIDENCE_THRESHOLD   8    // Minimum peak alignment votes to match

// ============================================================================
//                            GLOBAL SYSTEM STATE
// ============================================================================
enum EngineState {
    STATE_SEARCHING,
    STATE_PLAYING
};

volatile EngineState current_state = STATE_SEARCHING;

// Core objects
FFTProcessor* fft_proc = nullptr;
AudioFingerprinter* fingerprinter = nullptr;
Adafruit_NeoPixel* strip = nullptr;
Adafruit_SSD1306* display = nullptr;

// Thread safety
SemaphoreHandle_t spectrogram_mutex = nullptr;

// Spectrogram rolling circular buffer in RAM (~100 KB)
float spectrogram_buffer[SPECTROGRAM_MAX_FRAMES * BINS_PER_FRAME];
uint32_t spectrogram_head = 0;
uint32_t spectrogram_count = 0;

// Chronological flat spectrogram vector populated statically to avoid dynamic allocation (~100 KB)
std::vector<float> spectrogram_copy_vector;

// Shared I2S raw frame buffer for visualizer animation
float latest_fft_frame[BINS_PER_FRAME];
portMUX_TYPE latest_fft_mux = portMUX_INITIALIZER_UNLOCKED;

// Database metadata registry loaded in memory
std::vector<SongMetadata> song_registry;
DatabaseHeader db_header;
uint32_t total_hashes = 0;
uint32_t total_keyframes = 0;
uint32_t index_table_offset = 0;
uint32_t keyframes_table_offset = 0;

// Currently active/playing song data
SongMetadata active_song;
std::vector<LEDKeyframe> active_keyframes;
uint32_t song_playback_base_ms = 0;
uint32_t match_local_time_ms = 0;
uint32_t last_match_votes = 0;
float last_match_confidence = 0.0f;

// Task handles
TaskHandle_t audio_task_handle = NULL;
TaskHandle_t control_task_handle = NULL;

// ============================================================================
//                         CIRCULAR SPECTROGRAM BUFFER
// ============================================================================
void push_spectrogram_frame(const std::vector<float>& frame) {
    if (frame.size() < BINS_PER_FRAME) return;
    
    if (xSemaphoreTake(spectrogram_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
        float* dest = &spectrogram_buffer[spectrogram_head * BINS_PER_FRAME];
        std::memcpy(dest, frame.data(), BINS_PER_FRAME * sizeof(float));
        
        spectrogram_head = (spectrogram_head + 1) % SPECTROGRAM_MAX_FRAMES;
        if (spectrogram_count < SPECTROGRAM_MAX_FRAMES) {
            spectrogram_count++;
        }
        xSemaphoreGive(spectrogram_mutex);
    }

    // Keep a fast copy for visualizer animation on Core 0 (no blocking)
    portENTER_CRITICAL(&latest_fft_mux);
    std::memcpy(latest_fft_frame, frame.data(), BINS_PER_FRAME * sizeof(float));
    portEXIT_CRITICAL(&latest_fft_mux);
}

void get_spectrogram_copy(uint32_t& out_count) {
    out_count = 0;

    if (xSemaphoreTake(spectrogram_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        out_count = spectrogram_count;
        if (spectrogram_count > 0) {
            uint32_t start_idx = (spectrogram_head - spectrogram_count + SPECTROGRAM_MAX_FRAMES) % SPECTROGRAM_MAX_FRAMES;
            for (uint32_t i = 0; i < spectrogram_count; i++) {
                uint32_t src_idx = (start_idx + i) % SPECTROGRAM_MAX_FRAMES;
                std::memcpy(&spectrogram_copy_vector[i * BINS_PER_FRAME], &spectrogram_buffer[src_idx * BINS_PER_FRAME], BINS_PER_FRAME * sizeof(float));
            }
        }
        xSemaphoreGive(spectrogram_mutex);
    }
}

void clear_spectrogram_buffer() {
    if (xSemaphoreTake(spectrogram_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        spectrogram_head = 0;
        spectrogram_count = 0;
        std::memset(spectrogram_buffer, 0, sizeof(spectrogram_buffer));
        xSemaphoreGive(spectrogram_mutex);
    }
}

// ============================================================================
//                                HARDWARE INIT
// ============================================================================
void init_i2s() {
    Serial.println("[Init] Initializing I2S MEMS microphone (INMP441)...");
    
    i2s_config_t i2s_config = {
        .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX),
        .sample_rate = SAMPLE_RATE,
        .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
        .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT, // Left channel since L/R pin -> GND
        .communication_format = I2S_COMM_FORMAT_STAND_I2S,
        .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
        .dma_buf_count = 8,
        .dma_buf_len = 256,
        .use_apll = false,
        .tx_desc_auto_clear = false,
        .fixed_mclk = 0
    };

    i2s_pin_config_t pin_config = {
        .bck_io_num = PIN_I2S_SCK,
        .ws_io_num = PIN_I2S_WS,
        .data_out_num = I2S_PIN_NO_CHANGE,
        .data_in_num = PIN_I2S_SD
    };

    esp_err_t err = i2s_driver_install(I2S_PORT, &i2s_config, 0, NULL);
    if (err != ESP_OK) {
        Serial.printf("[Error] Failed to install I2S driver: %d\n", err);
        return;
    }

    err = i2s_set_pin(I2S_PORT, &pin_config);
    if (err != ESP_OK) {
        Serial.printf("[Error] Failed to set I2S pins: %d\n", err);
        return;
    }
    Serial.println("[Success] I2S initialized successfully.");
}

bool init_littlefs() {
    Serial.println("[Init] Mounting LittleFS...");
    if (!LittleFS.begin(false)) {
        Serial.println("[Warning] LittleFS mount failed. Trying to format...");
        if (!LittleFS.begin(true)) {
            Serial.println("[Error] LittleFS partition initialization failed!");
            return false;
        }
    }
    Serial.println("[Success] LittleFS mounted successfully.");
    return true;
}

void load_database_registry() {
    File f = LittleFS.open("/database.bin", "rb");
    if (!f) {
        Serial.println("[Critical Error] database.bin NOT FOUND on LittleFS!");
        return;
    }

    // 1. Read Header
    f.read(reinterpret_cast<uint8_t*>(&db_header), sizeof(DatabaseHeader));
    if (!is_magic_valid(db_header.magic)) {
        Serial.println("[Error] Database validation failed: Invalid magic SMUS");
        f.close();
        return;
    }

    Serial.printf("[Db] Registered songs: %d\n", db_header.num_songs);

    // 2. Read Metadata Table
    song_registry.resize(db_header.num_songs);
    f.read(reinterpret_cast<uint8_t*>(song_registry.data()), db_header.num_songs * sizeof(SongMetadata));

    // Calculate database byte offsets
    total_hashes = 0;
    total_keyframes = 0;
    for (const auto& song : song_registry) {
        total_hashes += song.num_hashes;
        total_keyframes += song.num_keyframes;
        Serial.printf("  - Song ID %d: '%s' | Hashes: %d | Keyframes: %d\n", 
                      song.song_id, song.song_name, song.num_hashes, song.num_keyframes);
    }

    index_table_offset = sizeof(DatabaseHeader) + db_header.num_songs * sizeof(SongMetadata);
    keyframes_table_offset = index_table_offset + total_hashes * sizeof(InvertedIndexEntry);

    Serial.printf("[Db] Total Reference Hashes: %d | Total Keyframes: %d\n", total_hashes, total_keyframes);
    Serial.printf("[Db] Offsets -> Index Table: %d | Keyframes Table: %d\n", index_table_offset, keyframes_table_offset);

    f.close();
}

// ============================================================================
//                    BINARY SEARCH LOOKUP O(log N) ON FLASH
// ============================================================================
int32_t binary_search_first_match(File& f, uint32_t target_hash) {
    int32_t low = 0;
    int32_t high = total_hashes - 1;
    int32_t result = -1;

    while (low <= high) {
        int32_t mid = low + (high - low) / 2;
        
        f.seek(index_table_offset + mid * sizeof(InvertedIndexEntry), SeekSet);
        InvertedIndexEntry entry;
        f.read(reinterpret_cast<uint8_t*>(&entry), sizeof(InvertedIndexEntry));

        if (entry.hash_value == target_hash) {
            result = mid;
            high = mid - 1; // Move left to find the first occurrence (first match)
        } else if (entry.hash_value < target_hash) {
            low = mid + 1;
        } else {
            high = mid - 1;
        }
    }
    return result;
}

// ============================================================================
//                          CORE 1: AUDIO DSP ENGINE
// ============================================================================
void audio_dsp_task(void* pvParameters) {
    Serial.printf("[Core 1] Audio DSP engine running on core %d\n", xPortGetCoreID());

    std::vector<float> i2s_float_buffer(HOP_LENGTH);
    std::vector<float> sliding_history(N_FFT, 0.0f);
    int16_t i2s_raw_buffer[HOP_LENGTH];

    while (true) {
        size_t bytes_read = 0;
        // Read 512 samples (phi-block: blocks for exactly 32ms)
        esp_err_t err = i2s_read(I2S_PORT, i2s_raw_buffer, sizeof(i2s_raw_buffer), &bytes_read, portMAX_DELAY);
        
        if (err == ESP_OK && bytes_read > 0) {
            uint32_t samples_read = bytes_read / 2;

            // 1. Shift old samples in sliding history to the left by 512
            std::memmove(sliding_history.data(), sliding_history.data() + HOP_LENGTH, (N_FFT - HOP_LENGTH) * sizeof(float));

            // 2. Convert and scale raw 16-bit Mono samples to float [-1.0, 1.0] and place in history
            for (uint32_t i = 0; i < samples_read; i++) {
                sliding_history[(N_FFT - HOP_LENGTH) + i] = static_cast<float>(i2s_raw_buffer[i]) / 32768.0f;
            }

            // 3. Compute magnitude spectrum in dB using hardware-accelerated FFT
            std::vector<float> magnitude_db = fft_proc->compute_magnitude_db(sliding_history);

            // 4. Push spectrum frame into rolling Circular Spectrogram Buffer
            push_spectrogram_frame(magnitude_db);
        }
    }
}

// ============================================================================
//                         OLED GRAPHICS UTILITIES
// ============================================================================
void draw_bouncing_bars() {
    float local_frame[BINS_PER_FRAME];
    portENTER_CRITICAL(&latest_fft_mux);
    std::memcpy(local_frame, latest_fft_frame, sizeof(local_frame));
    portEXIT_CRITICAL(&latest_fft_mux);

    // Group 513 bins into 12 visualizer bands logarithmic-like
    int num_bands = 12;
    int bins_per_band = BINS_PER_FRAME / num_bands; // approx 42 bins
    int bar_width = 8;
    int spacing = 2;
    int x_offset = 5;

    for (int i = 0; i < num_bands; i++) {
        float sum = 0.0f;
        for (int b = 0; b < bins_per_band; b++) {
            sum += local_frame[i * bins_per_band + b];
        }
        float mean_db = sum / bins_per_band;

        // Map dB [-70dB, -10dB] to height [0, 32 pixels]
        float val = (mean_db + 70.0f) / 60.0f;
        if (val < 0.0f) val = 0.0f;
        if (val > 1.0f) val = 1.0f;
        int bar_height = static_cast<int>(val * 32.0f);

        int x = x_offset + i * (bar_width + spacing);
        int y = 64 - bar_height;
        display->fillRect(x, y, bar_width, bar_height, SSD1306_WHITE);
    }
}

void update_oled_ui() {
    display->clearDisplay();
    
    if (current_state == STATE_SEARCHING) {
        display->setTextSize(1);
        display->setTextColor(SSD1306_WHITE);
        display->setCursor(14, 2);
        display->print("[ SyncMus Engine ]");

        display->setCursor(30, 16);
        // Blinking indicator
        if ((millis() / 500) % 2 == 0) {
            display->print("Listening...");
        } else {
            display->print("            ");
        }

        // Draw spectrum visualizer
        draw_bouncing_bars();
    } 
    else if (current_state == STATE_PLAYING) {
        display->setTextSize(1);
        display->setTextColor(SSD1306_WHITE);
        display->setCursor(0, 0);
        display->print("Playing:");

        // Scrolling song name
        int name_len = std::strlen(active_song.song_name);
        int max_chars_visible = 16;
        int scroll_pos = 0;
        char scroll_name[33];

        if (name_len > max_chars_visible) {
            scroll_pos = (millis() / 300) % (name_len - max_chars_visible + 4);
            if (scroll_pos > name_len - max_chars_visible) {
                // Pause at the end
                scroll_pos = name_len - max_chars_visible;
            }
            std::strncpy(scroll_name, active_song.song_name + scroll_pos, max_chars_visible);
            scroll_name[max_chars_visible] = '\0';
        } else {
            std::strcpy(scroll_name, active_song.song_name);
        }

        display->setTextSize(1);
        display->setCursor(50, 0);
        display->print(scroll_name);

        // Print details
        display->setCursor(0, 16);
        display->printf("Votes: %d  Conf: %.1f%%", last_match_votes, last_match_confidence);

        // Get current playback time
        uint32_t elapsed_ms = song_playback_base_ms + (millis() - match_local_time_ms);
        uint32_t total_duration_ms = 180000; // default 3 mins
        if (!active_keyframes.empty()) {
            total_duration_ms = active_keyframes.back().time_ms;
        }

        if (elapsed_ms > total_duration_ms) elapsed_ms = total_duration_ms;

        uint32_t elap_sec = elapsed_ms / 1000;
        uint32_t tot_sec = total_duration_ms / 1000;

        display->setCursor(0, 32);
        display->printf("Time : %02d:%02d / %02d:%02d", 
                        elap_sec / 60, elap_sec % 60,
                        tot_sec / 60, tot_sec % 60);

        // Draw animated music note
        int note_frame = (millis() / 400) % 3;
        display->setCursor(115, 24);
        if (note_frame == 0) display->print("`#");
        else if (note_frame == 1) display->print("~#");
        else display->print(" #");

        // Progress bar
        display->drawRect(5, 50, 118, 6, SSD1306_WHITE);
        float progress = static_cast<float>(elapsed_ms) / total_duration_ms;
        display->fillRect(7, 52, static_cast<int>(114.0f * progress), 2, SSD1306_WHITE);
    }
    
    display->display();
}

// ============================================================================
//                       LED EFFECT DRIVE (NEOPIXEL)
// ============================================================================
void update_led_strip() {
    if (current_state == STATE_SEARCHING) {
        // Slow soft blue breathing wave while listening
        float breathe = (std::sin(millis() * M_PI / 1500.0f) + 1.0f) / 2.0f; // [0.0, 1.0]
        uint8_t b_val = static_cast<uint8_t>(breathe * 40.0f) + 5;
        for (int i = 0; i < NUM_LEDS; i++) {
            strip->setPixelColor(i, strip->Color(0, 0, b_val));
        }
        strip->show();
    } 
    else if (current_state == STATE_PLAYING) {
        uint32_t current_ms = song_playback_base_ms + (millis() - match_local_time_ms);

        // Find closest LEDKeyframe
        auto it = std::lower_bound(active_keyframes.begin(), active_keyframes.end(), current_ms,
            [](const LEDKeyframe& k, uint32_t t) {
                return k.time_ms < t;
            });

        LEDKeyframe active_k;
        if (active_keyframes.empty()) {
            active_k = {0, 0, 0, 0, 0, 0};
        } else if (it == active_keyframes.end()) {
            active_k = active_keyframes.back();
        } else if (it == active_keyframes.begin()) {
            active_k = active_keyframes.front();
        } else {
            active_k = *(it - 1);
        }

        uint8_t r = active_k.r;
        uint8_t g = active_k.g;
        uint8_t b = active_k.b;
        uint8_t effect = active_k.effect;

        // Apply effects
        if (effect == 1) { // Flashing
            if ((millis() / 150) % 2 == 0) {
                r = g = b = 0;
            }
        } 
        else if (effect == 2) { // Pulse/Breathing
            float pulse = (std::sin(millis() * M_PI / 400.0f) + 1.0f) / 2.0f;
            r = static_cast<uint8_t>(r * pulse);
            g = static_cast<uint8_t>(g * pulse);
            b = static_cast<uint8_t>(b * pulse);
        }

        for (int i = 0; i < NUM_LEDS; i++) {
            strip->setPixelColor(i, strip->Color(r, g, b));
        }
        strip->show();
    }
}

// ============================================================================
//                   CORE 0: RECOGNITION & SYSTEM CONTROL
// ============================================================================
void trigger_song_playback(uint16_t song_id, int16_t offset, uint32_t votes, uint32_t total_votes, uint32_t spectrogram_count) {
    // 1. Retrieve Song Metadata
    bool found = false;
    for (const auto& song : song_registry) {
        if (song.song_id == song_id) {
            active_song = song;
            found = true;
            break;
        }
    }

    if (!found) {
        Serial.printf("[Error] Recog winning song ID %d not found in registry.\n", song_id);
        return;
    }

    // 2. Open DB and read its LED Keyframes
    File f = LittleFS.open("/database.bin", "rb");
    if (!f) return;

    uint32_t keyframes_start_idx = 0;
    for (const auto& song : song_registry) {
        if (song.song_id < song_id) {
            keyframes_start_idx += song.num_keyframes;
        }
    }

    uint32_t read_offset = keyframes_table_offset + keyframes_start_idx * sizeof(LEDKeyframe);
    active_keyframes.resize(active_song.num_keyframes);

    f.seek(read_offset, SeekSet);
    f.read(reinterpret_cast<uint8_t*>(active_keyframes.data()), active_song.num_keyframes * sizeof(LEDKeyframe));
    f.close();

    // 3. Sync time baselines
    // Formula: song_playback_base_ms = (offset + spectrogram_count) * 512 * 1000 / 16000
    int32_t total_frames = static_cast<int32_t>(offset) + static_cast<int32_t>(spectrogram_count);
    song_playback_base_ms = (total_frames * HOP_LENGTH * 1000) / SAMPLE_RATE;
    match_local_time_ms = millis();
    last_match_votes = votes;
    last_match_confidence = (total_votes > 0) ? (static_cast<float>(votes) / total_votes * 100.0f) : 0.0f;

    Serial.printf("\n======================================================\n");
    Serial.printf("[SUCCESS] RECOGNIZED SONG: '%s' (ID: %d)\n", active_song.song_name, active_song.song_id);
    Serial.printf("  - Alignment Offset  : %d frames\n", offset);
    Serial.printf("  - Playback Location : %02d:%02d\n", (song_playback_base_ms / 1000) / 60, (song_playback_base_ms / 1000) % 60);
    Serial.printf("  - Peak Alignment    : %d votes\n", votes);
    Serial.printf("  - Confidence        : %.1f%%\n", last_match_confidence);
    Serial.printf("======================================================\n");

    current_state = STATE_PLAYING;
}

void perform_query_matching() {
    uint32_t spec_count = 0;
    get_spectrogram_copy(spec_count);

    if (spec_count < 30) {
        // Less than 1 second of audio, wait
        return;
    }

    // 1. Detect Peaks on Spectrogram
    std::vector<Peak> peaks = fingerprinter->detect_peaks(spectrogram_copy_vector, spec_count);
    if (peaks.empty()) return;

    // 2. Generate Landmark Hashes
    std::vector<LandmarkHash> query_hashes = fingerprinter->generate_hashes(peaks);
    if (query_hashes.empty()) return;

    // 3. Lookup and Vote
    File f = LittleFS.open("/database.bin", "rb");
    if (!f) return;

    // Mapping key: (song_id << 16) | (offset & 0xFFFF)
    std::unordered_map<uint32_t, uint32_t> votes;
    uint32_t total_votes = 0;

    for (const auto& q_h : query_hashes) {
        uint32_t target_hash = q_h.hash_value;
        uint16_t t_query = q_h.t_anchor;

        int32_t first_match_idx = binary_search_first_match(f, target_hash);
        if (first_match_idx != -1) {
            f.seek(index_table_offset + first_match_idx * sizeof(InvertedIndexEntry), SeekSet);
            InvertedIndexEntry entry;

            while (first_match_idx < total_hashes) {
                f.read(reinterpret_cast<uint8_t*>(&entry), sizeof(InvertedIndexEntry));
                if (entry.hash_value != target_hash) {
                    break;
                }

                uint16_t song_id = entry.song_id;
                uint16_t t_original = entry.t_anchor;
                int32_t offset = static_cast<int32_t>(t_original) - static_cast<int32_t>(t_query);

                uint32_t vote_key = (static_cast<uint32_t>(song_id) << 16) | (static_cast<uint16_t>(offset) & 0xFFFF);
                votes[vote_key]++;
                total_votes++;

                first_match_idx++;
            }
        }
    }
    f.close();

    if (votes.empty()) return;

    // 4. Find the winner
    uint32_t max_votes = 0;
    uint32_t winning_key = 0;

    for (const auto& kv : votes) {
        if (kv.second > max_votes) {
            max_votes = kv.second;
            winning_key = kv.first;
        }
    }

    uint16_t winning_song_id = winning_key >> 16;
    int16_t winning_offset = static_cast<int16_t>(winning_key & 0xFFFF);

    if (max_votes >= CONFIDENCE_THRESHOLD) {
        if (current_state == STATE_SEARCHING) {
            trigger_song_playback(winning_song_id, winning_offset, max_votes, total_votes, spec_count);
        } else if (current_state == STATE_PLAYING) {
            // If already playing, update baseline synchronization to prevent drift
            if (winning_song_id == active_song.song_id) {
                int32_t total_frames = static_cast<int32_t>(winning_offset) + static_cast<int32_t>(spec_count);
                song_playback_base_ms = (total_frames * HOP_LENGTH * 1000) / SAMPLE_RATE;
                match_local_time_ms = millis();
                last_match_votes = max_votes;
                last_match_confidence = (total_votes > 0) ? (static_cast<float>(max_votes) / total_votes * 100.0f) : 0.0f;
                Serial.printf("[Sync] Drift alignment calibrated. Playback location: %d ms\n", song_playback_base_ms);
            } else {
                // Song changed! Transition directly
                trigger_song_playback(winning_song_id, winning_offset, max_votes, total_votes, spec_count);
            }
        }
    }
}

void system_control_task(void* pvParameters) {
    Serial.printf("[Core 0] Control & IO loop running on core %d\n", xPortGetCoreID());

    uint32_t last_search_time = 0;
    uint32_t last_sync_time = 0;

    while (true) {
        uint32_t now = millis();

        // 1. Manage State Transitions
        if (current_state == STATE_SEARCHING) {
            // Trigger searching matching every 1.5 seconds
            if (now - last_search_time >= 1500) {
                perform_query_matching();
                last_search_time = now;
            }
        } 
        else if (current_state == STATE_PLAYING) {
            // Monitor song end
            uint32_t elapsed_ms = song_playback_base_ms + (now - match_local_time_ms);
            uint32_t total_duration_ms = 180000;
            if (!active_keyframes.empty()) {
                total_duration_ms = active_keyframes.back().time_ms;
            }

            // Song timeout/end (allow 5s buffer)
            if (elapsed_ms >= total_duration_ms + 5000) {
                Serial.println("[State] Song ended. Reverting to SEARCHING state.");
                current_state = STATE_SEARCHING;
                active_keyframes.clear();
                clear_spectrogram_buffer();
            }

            // Background verification & synchronization check every 4.0 seconds
            if (now - last_sync_time >= 4000) {
                perform_query_matching();
                last_sync_time = now;
            }
        }

        // 2. Drive I/O peripherals (LED & OLED) at high frequencies
        update_led_strip();
        update_oled_ui();

        // High priority fast loop sleep to prevent CPU starvation
        vTaskDelay(pdMS_TO_TICKS(30)); // ~33 FPS UI and LED updates
    }
}

// ============================================================================
//                                MAIN ENTRY
// ============================================================================
void setup() {
    Serial.begin(115200);
    delay(1000);
    Serial.println("\n=== SYNCMUS FIRMWARE BOOT ===");

    // Create sync mutex
    spectrogram_mutex = xSemaphoreCreateMutex();

    // Pre-allocate copy vector to avoid runtime heap allocation
    spectrogram_copy_vector.resize(SPECTROGRAM_MAX_FRAMES * BINS_PER_FRAME, -100.0f);

    // 1. Initialize LittleFS and load metadata
    if (init_littlefs()) {
        load_database_registry();
    }

    // 2. Initialize NeoPixel Strip
    strip = new Adafruit_NeoPixel(NUM_LEDS, PIN_LED_DIN, NEO_GRB + NEO_KHZ800);
    strip->begin();
    strip->setBrightness(50);
    strip->show(); // Initialize all pixels to 'off'

    // 3. Initialize I2C OLED Display
    Wire.begin(PIN_OLED_SDA, PIN_OLED_SCL);
    display = new Adafruit_SSD1306(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);
    if (!display->begin(SSD1306_SWITCHCAPVCC, SCREEN_ADDRESS)) {
        Serial.println("[Error] SSD1306 allocation failed. Check I2C wiring.");
    } else {
        display->clearDisplay();
        display->setTextSize(1);
        display->setTextColor(SSD1306_WHITE);
        display->setCursor(20, 24);
        display->print("SyncMus Booting...");
        display->display();
        Serial.println("[Success] SSD1306 OLED initialized.");
    }

    // 4. Initialize DSP FFT & Fingerprinter Objects
    fft_proc = new FFTProcessor(N_FFT);
    fingerprinter = new AudioFingerprinter(SAMPLE_RATE, N_FFT, HOP_LENGTH);

    // 5. Setup I2S Mic hardware
    init_i2s();

    // 6. Launch FreeRTOS Tasks on separate CPU Cores
    // Core 1: Run Audio DSP Task (Priority 10 - high priority)
    xTaskCreatePinnedToCore(
        audio_dsp_task,
        "AudioDSP",
        8192,
        NULL,
        10,
        &audio_task_handle,
        1
    );

    // Core 0: Run Recognition & Peripheral UI Control Task (Priority 5)
    xTaskCreatePinnedToCore(
        system_control_task,
        "SystemControl",
        8192,
        NULL,
        5,
        &control_task_handle,
        0
    );

    Serial.println("[Boot] Setup complete. Dual-Core tasks running...");
}

void loop() {
    // Arduino loop runs on Core 1 with priority 1 (low). We let FreeRTOS tasks do the heavy work.
    vTaskDelay(pdMS_TO_TICKS(1000));
}
