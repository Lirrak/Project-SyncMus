# SyncMus: Real-Time Audio Fingerprinting & LED Synchronization System

SyncMus is an end-to-end, high-performance acoustic fingerprinting and LED kịch bản synchronization system. It implements a robust, Shazam-like peak-pairing landmark algorithm capable of identifying music in real-time under heavy background noise and instantly synchronizing LED animations.

---

## 🎧 System Architecture

The project is structured into three progressive engineering sessions:
1. **Session 1: DSP & Hashing Prototype (Python)**: Prototyped the spectrogram calculation, peak detection, and landmark fingerprint hashing using Pygame, SciPy, and NumPy.
2. **Session 2: Binary Database Specification (`shared/`)**: Designed the cross-platform, little-endian binary layout (`db_format.hpp`) using packed structs for seamless PC and ESP32 direct memory mapping.
3. **Session 3: High-Performance PC Compiler & Recognizer (C++)**: Developed the native C++ directory compiler, standard WAV reader, LED script parser, database serialization with optimized on-disk index sorting, and a real-time microphone streaming matcher.

---

## 💻 Directory Structure

```text
Project SyncMus/
├── shared/                       # Shared Cross-Platform Core
│   ├── include/
│   │   ├── db_format.hpp         # Packed Binary Database Spec (SongMetadata, InvertedIndexEntry, LEDKeyframe)
│   │   ├── fft.hpp               # FFTProcessor Interface (esp-dsp on ESP32, FFTW3/Cooley-Tukey on PC)
│   │   ├── fingerprint.hpp       # Peak Detector and Landmark Hash Packing
│   │   └── dr_wav.h              # Public-domain single-header WAV loader
│   └── src/
│       ├── fft.cpp               # FFT processor logic (optimized buffering & plans)
│       ├── fingerprint.cpp       # 2D Spectrogram peak pairing & băm landmark hashes
│       └── test_shared.cpp       # Unit verification for shared code
│
├── pc_tool/                      # PC Compiler & Recognition Tool (C++ & Python)
│   ├── src/
│   │   ├── main.cpp              # Database Compiler CLI (scans directory, băm, parses LEDs, packages)
│   │   ├── query_tool.cpp        # Real-time C++ Matcher (loads db, băm segment, O(log N) binary search query)
│   │   ├── wav_reader.cpp/hpp    # WAV 16kHz mono decoder using dr_wav
│   │   ├── led_parser.cpp/hpp    # Parser for keyframes formatted as [Time (ms) | R | G | B | Effect]
│   │   └── serializer.cpp/hpp    # Packs and sorts database by 32-bit Hash in ascending order
│   ├── tests/
│   │   └── test_pc.cpp           # Complete unit test suite (bit-exact băm, parser, sorting, search simulation)
│   ├── convert_mp3_to_wav.py     # Batch Python tool to convert MP3s to 16kHz Mono WAVs
│   ├── record_and_recognize.py   # Continuous Live Microphone Streaming Recognizer client (infinite loop)
│   └── CMakeLists.txt            # CMake configuration for MinGW/GCC compiler on PC
│
└── dataMP3/                      # Sound Directory containing reference MP3s and compiled binaries
```

---

## 🚀 Setup & Build Instructions (Windows PC)

The C++ tools have been compiled and verified on Windows 10/11 using **CMake** and **MinGW-w64 (GCC v15.2)**.

### Prerequisite Setup
If they are not in your system path, load the compiler and CMake directly inside your active PowerShell window:
```powershell
$env:PATH = "C:\ProgramData\mingw64\mingw64\bin;C:\Program Files\CMake\bin;" + $env:PATH
```

### 1. Convert MP3s to WAV
The băm engine takes 16kHz Mono WAV files. Run the automatic converter script:
```powershell
cd "pc_tool"
python convert_mp3_to_wav.py
```

### 2. Build the C++ Project
Configure and compile all executables (`pc_tool.exe`, `pc_tool_query.exe`, and `pc_tool_tests.exe`) using CMake:
```powershell
mkdir build
cd build
cmake -G "MinGW Makefiles" ..
cmake --build .
```

### 3. Run Unit Tests
Validate bit-exact hash packing, LED syntax parser, serialization layout, and O(log N) search accuracy:
```powershell
.\pc_tool_tests.exe
```

### 4. Compile the Reference Database
Package all processed WAV files in your sound folder into the optimized index-sorted database file `database.bin`:
```powershell
.\pc_tool.exe "C:\Users\Lirrak\Documents\Born Again\Project SyncMus\dataMP3" "database.bin"
```

### 5. Launch the Continuous Live Streaming Recognizer
Play any reference song from your phone or computer speakers and turn your PC microphone into a continuous live matching terminal:
```powershell
cd "C:\Users\Lirrak\Documents\Born Again\Project SyncMus\pc_tool"
python record_and_recognize.py
```
*Press `Ctrl+C` to cleanly exit the session at any time.*

---

## 🛠️ Roadmap: Running on ESP32-S3 via PlatformIO

To deploy the SyncMus system on the ESP32-S3 microcontroller, the following integration roadmap is recommended:

### 1. PlatformIO Configuration (`platformio.ini`)
Initialize a PlatformIO project with the **Arduino framework**, adding ESP-DSP framework dependencies:
```ini
[env:esp32-s3-devkitc-1]
platform = espressif32
board = esp32-s3-devkitc-1
framework = arduino
monitor_speed = 115200
build_flags = 
    -DESP_PLATFORM
    -O3
lib_deps =
    # Add NeoPixel or FastLED libraries for driving LEDs
    adafruit/Adafruit NeoPixel @ ^1.11.0
board_build.partitions = default_8MB.csv # Ensure generous Flash allocation for LittleFS
```

### 2. Audio Acquisition Pipeline (I2S DMA)
*   **Hardware**: Connect an **INMP441** or **ICS-43434** I2S MEMS Microphone to ESP32-S3 pins (SCK, WS, SD).
*   **DMA Configuration**: Initialize the ESP32 I2S peripheral using the Espressif standard driver:
    *   Sample Rate: `16000 Hz`
    *   Bits per sample: `32-bit` or `16-bit`
    *   Channels: `1 (Mono)`
*   **Task Scheduling**: Read continuous samples into a circular buffer on a dedicated FreeRTOS Core 1 task using `i2s_read` DMA transfers.

### 3. Hardware-Accelerated DSP and FFT
*   In `FFTProcessor` (`shared/src/fft.cpp`), the ESP32 code path is already prepared to utilize Espressif's hardware-accelerated **`esp-dsp`** library:
    ```cpp
    #ifdef ESP_PLATFORM
    dsps_fft2r_fc32(esp_dsp_buffer, n_fft);
    #endif
    ```
*   This uses radix-2 vector optimization running on the Xtensa LX7 dual-core vector instructions, speeding up the 1024-point Hann window and FFT calculation by 10x-15x compared to standard software fallback.

### 4. LittleFS Flash Database & $O(\log N)$ Binary Search
*   **Database Upload**: Upload the generated `database.bin` to the ESP32-S3 internal Flash SPIFFS or LittleFS partition using the PlatformIO `Upload Filesystem Image` tool.
*   **Zero-RAM Search Execution**: 
    Because our inverted index inside `database.bin` is **sorted ascendingly on disk**, the ESP32-S3 does **not** need to load the database into RAM (which would crash due to RAM limit).
    Instead, it performs standard binary search directly on the file system by seeking (`fseek`) to the exact byte offsets, reading the records, and validating:
    $$\text{Seek Offset} = \text{Metadata Offset} + (\text{Middle Index} \times 8 \text{ Bytes})$$
    A lookup takes only $O(\log N)$ reads (approx. 14-16 `fseek`/`fread` operations for 100,000 hashes), requiring **virtually zero heap memory**.

### 5. Addressable LED Drive & Tempo Matching
*   **LED Driver**: Use Adafruit NeoPixel or FastLED to write synced animation frames on a WS2812B led strip.
*   **Kịch bản Synchronization**:
    Once a song is identified and the alignment offset $\Delta t = t_{\text{original}} - t_{\text{query}}$ is calculated, start a continuous millisecond timer:
    $$\text{Playback Position (ms)} = \text{Current Time} - \text{Recording Start} + (t_{\text{anchor\_peak}} + \Delta t) \times 32 \text{ ms}$$
    Query the LittleFS database sequentially or using a small binary search for the corresponding `LEDKeyframe` within the current `Playback Position (ms)` window and drive the colors and flash effects on the strip.
