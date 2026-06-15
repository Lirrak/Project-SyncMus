#!/usr/bin/env python
# -*- coding: utf-8 -*-

"""
SyncMus Database Builder (Compiler) Tool
Indexes all MP3 files inside dataMP3/ and exports a packed binary database
complying with the exact specification in 'db_format.hpp'.
"""

import os
import sys
import struct
import numpy as np
from prototype.fingerprint_prototype import AudioFingerprinter, pack_hash

def build_database():
    project_dir = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    data_dir = os.path.join(project_dir, "dataMP3")
    output_bin_path = os.path.join(data_dir, "syncmus_db.bin")

    print("======================================================================")
    print("               SYNCMUS DATABASE BUILDER (COMPILER)                    ")
    print("======================================================================")

    if not os.path.isdir(data_dir):
        print(f"[Error] dataMP3 directory not found at: {data_dir}")
        sys.exit(1)

    # 1. Scan for MP3 files
    mp3_files = sorted([f for f in os.listdir(data_dir) if f.lower().endswith('.mp3')])
    if not mp3_files:
        print(f"[Error] No MP3 files found in: {data_dir}")
        sys.exit(1)

    print(f"Found {len(mp3_files)} MP3 songs to compile.")

    # 2. Instantiate the prototype fingerprinter
    fingerprinter = AudioFingerprinter()

    song_metadata_list = []
    all_inverted_index_entries = []

    # 3. Index each song
    for idx, filename in enumerate(mp3_files, start=1):
        filepath = os.path.join(data_dir, filename)
        song_name = os.path.splitext(filename)[0]
        
        print(f"\n[{idx}/{len(mp3_files)}] Processing: '{song_name}'...")
        
        try:
            # Read audio and compute spectrogram
            audio = fingerprinter.read_audio(filepath)
            magnitude_db = fingerprinter.compute_spectrogram(audio)
            
            # Detect peaks
            peaks = fingerprinter.detect_peaks(magnitude_db)
            
            # Generate hashes
            hashes = fingerprinter.generate_hashes(peaks)
            
            print(f"  -> Extracted {len(peaks)} peaks, registered {len(hashes)} hashes.")

            # Record metadata
            # song_id, song_name (truncated/padded to 32 bytes), num_hashes
            song_name_bytes = song_name.encode('utf-8')[:31].ljust(32, b'\x00')
            song_metadata_list.append({
                'song_id': idx,
                'song_name_bytes': song_name_bytes,
                'num_hashes': len(hashes)
            })

            # Record inverted index entries
            for hash_val, t_anchor in hashes:
                all_inverted_index_entries.append({
                    'hash_value': hash_val,
                    'song_id': idx,
                    't_anchor': t_anchor
                })
                
        except Exception as e:
            print(f"  [Error] Failed to process song '{song_name}': {e}")
            continue

    # 4. Sort inverted index entries by hash_value in ascending order
    print(f"\nSorting {len(all_inverted_index_entries)} total hashes by 32-bit key...")
    all_inverted_index_entries.sort(key=lambda x: x['hash_value'])

    # 5. Serialize into binary file (Little-Endian)
    print(f"Writing packed binary database to: {output_bin_path}...")
    try:
        with open(output_bin_path, 'wb') as f:
            # 5.1 Write Header: Magic Number "SMUS" (4B) | num_songs (2B)
            header_data = struct.pack('<4sH', b'SMUS', len(song_metadata_list))
            f.write(header_data)

            # 5.2 Write Song Metadata Table (each song metadata is 38 bytes)
            for song in song_metadata_list:
                meta_data = struct.pack('<H32sI', song['song_id'], song['song_name_bytes'], song['num_hashes'])
                f.write(meta_data)

            # 5.3 Write Inverted Index Table (each entry is 8 bytes)
            for entry in all_inverted_index_entries:
                entry_data = struct.pack('<IHH', entry['hash_value'], entry['song_id'], entry['t_anchor'])
                f.write(entry_data)

        print("\n======================================================================")
        print(f"  SUCCESSFULLY COMPILED BINARY DATABASE!                              ")
        print(f"  File size: {os.path.getsize(output_bin_path) / 1024:.2f} KB         ")
        print(f"  Output path: {output_bin_path}                                      ")
        print("======================================================================")

    except Exception as e:
        print(f"[Error] Failed to write binary database: {e}")
        sys.exit(1)

if __name__ == '__main__':
    build_database()
