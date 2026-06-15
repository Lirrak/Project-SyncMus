#!/usr/bin/env python
# -*- coding: utf-8 -*-

import os
import sys
import numpy as np
from scipy.io import wavfile

# Add prototype folder to path to import AudioFingerprinter
sys.path.append(os.path.join(os.path.dirname(__file__), "prototype"))
from fingerprint_prototype import AudioFingerprinter

def convert_all():
    project_dir = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    data_dir = os.path.join(project_dir, "dataMP3")
    
    print(f"Scanning for MP3 files in: {data_dir}")
    mp3_files = [f for f in os.listdir(data_dir) if f.lower().endswith('.mp3')]
    
    if not mp3_files:
        print("[Error] No MP3 files found.")
        return

    fingerprinter = AudioFingerprinter()
    
    for filename in mp3_files:
        mp3_path = os.path.join(data_dir, filename)
        wav_filename = os.path.splitext(filename)[0] + ".wav"
        wav_path = os.path.join(data_dir, wav_filename)
        
        print(f"Converting '{filename}' -> '{wav_filename}'...")
        try:
            audio = fingerprinter.read_audio(mp3_path)
            # Normalize to 16-bit PCM for WAV format
            audio_16bit = np.clip(audio * 32767.0, -32768, 32767).astype(np.int16)
            wavfile.write(wav_path, fingerprinter.sample_rate, audio_16bit)
            print(f"  [Success] Saved to: {wav_path}")
        except Exception as e:
            print(f"  [Error] Failed to convert {filename}: {e}")

if __name__ == '__main__':
    convert_all()
