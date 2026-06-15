#!/usr/bin/env python
# -*- coding: utf-8 -*-

import os
import sys
import time
import subprocess

def check_dependencies():
    print("[Info] Checking dependencies for microphone recording...")
    required_packages = []
    
    try:
        import sounddevice
    except ImportError:
        print("  -> 'sounddevice' package is missing.")
        required_packages.append("sounddevice")
        
    try:
        import soundfile
    except ImportError:
        print("  -> 'soundfile' package is missing.")
        required_packages.append("soundfile")

    if required_packages:
        print(f"[Info] Automatically installing required packages: {required_packages}...")
        try:
            subprocess.check_call([sys.executable, "-m", "pip", "install"] + required_packages)
            print("[Success] Dependencies installed successfully!")
        except Exception as e:
            print(f"[Error] Failed to install packages via pip: {e}")
            print("Please run manually: pip install sounddevice soundfile")
            sys.exit(1)

def record_audio_stream(filepath, duration=7, sample_rate=16000):
    import sounddevice as sd
    import soundfile as sf

    print(f"\n[Microphone] Recording {duration} seconds...")
    try:
        # Record 1-channel (Mono) float32 audio
        recording = sd.rec(int(duration * sample_rate), samplerate=sample_rate, channels=1, dtype='float32')
        sd.wait() # Wait until recording is finished
        
        # Save to WAV file
        sf.write(filepath, recording, sample_rate)
        return True
    except Exception as e:
        print(f"[Error] Failed to record from microphone: {e}")
        return False

def query_cpp_engine(db_bin, query_wav):
    # Locate C++ query binary
    script_dir = os.path.dirname(os.path.abspath(__file__))
    cpp_bin = os.path.join(script_dir, "build", "pc_tool_query.exe")
    
    if not os.path.exists(cpp_bin):
        cpp_bin_release = os.path.join(script_dir, "build", "Release", "pc_tool_query.exe")
        cpp_bin_debug = os.path.join(script_dir, "build", "Debug", "pc_tool_query.exe")
        if os.path.exists(cpp_bin_release):
            cpp_bin = cpp_bin_release
        elif os.path.exists(cpp_bin_debug):
            cpp_bin = cpp_bin_debug
        else:
            print(f"[Error] Compiled C++ query binary not found. Please compile pc_tool first!")
            sys.exit(1)
            
    # Run the C++ executable
    env = os.environ.copy()
    mingw_bin = r"C:\ProgramData\mingw64\mingw64\bin"
    if os.path.exists(mingw_bin):
        env["PATH"] = mingw_bin + os.pathsep + env.get("PATH", "")
        
    try:
        result = subprocess.run([cpp_bin, db_bin, query_wav], env=env, text=True)
        if result.returncode != 0:
            print(f"[Warning] C++ matching engine exited with return code: {result.returncode}")
    except Exception as e:
        print(f"[Error] Failed to execute C++ query binary: {e}")

def main():
    print("======================================================================")
    print("         SYNCMUS CONTINUOUS AUDIO STREAMING RECOGNIZER (ON-DEMAND)    ")
    print("======================================================================")
    print("  How it works:")
    print("  1. The tool records audio in continuous 7-second chunks.")
    print("  2. Each chunk is instantly processed by our high-speed C++ engine.")
    print("  3. Identification results are displayed in real-time.")
    print("  4. Press Ctrl+C at any time to exit the streaming session safely.")
    print("======================================================================\n")

    # 1. Verify dependencies
    check_dependencies()

    # 2. Paths
    script_dir = os.path.dirname(os.path.abspath(__file__))
    db_bin = os.path.join(script_dir, "build", "database.bin")
    query_wav = os.path.join(script_dir, "build", "query_mic.wav")

    if not os.path.exists(db_bin):
        print(f"[Error] Packed database not found at: {db_bin}")
        print("Please compile the database using pc_tool first!")
        sys.exit(1)

    # 3. Infinite Streaming Loop
    loop_count = 1
    input("\n>>> Press [ENTER] to turn ON Live Streaming Recognizer...")
    print("\n[Streaming] Live session started. Listening...")

    try:
        while True:
            print(f"\n--- [Cycle #{loop_count}] ----------------------------------------------")
            # Record
            success = record_audio_stream(query_wav, duration=7)
            
            # Query C++ Engine
            if success:
                query_cpp_engine(db_bin, query_wav)
                
                # Clean up temporary query wave file
                try:
                    os.remove(query_wav)
                except OSError:
                    pass
            
            loop_count += 1
            time.sleep(0.5) # Brief breathing room between streams
            
    except KeyboardInterrupt:
        print("\n\n======================================================================")
        print("  [Streaming] Live session terminated by user. Goodbye!")
        print("======================================================================")
        # Clean up temporary file if it exists
        if os.path.exists(query_wav):
            try:
                os.remove(query_wav)
            except OSError:
                pass

if __name__ == '__main__':
    main()
