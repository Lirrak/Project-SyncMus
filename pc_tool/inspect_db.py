#!/usr/bin/env python
# -*- coding: utf-8 -*-

"""
SyncMus Database Inspector Tool (Python)
Reads, validates, and simulates a live Binary Search query on the syncmus_db.bin file,
ensuring 100% alignment with the db_format.hpp spec.
"""

import os
import sys
import struct
import time

def inspect_db():
    project_dir = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    db_path = os.path.join(project_dir, "dataMP3", "syncmus_db.bin")

    print("======================================================================")
    print("                SYNCMUS BINARY DATABASE INTEGRITY INSPECTOR           ")
    print("======================================================================")

    if not os.path.isfile(db_path):
        print(f"[Error] Database file not found at: {db_path}")
        sys.exit(1)

    file_size = os.path.getsize(db_path)

    with open(db_path, 'rb') as f:
        # 1. Read Header (6 bytes)
        header_data = f.read(6)
        if len(header_data) < 6:
            print("[Error] File too small to contain a valid header!")
            sys.exit(1)
            
        magic, num_songs = struct.unpack('<4sH', header_data)
        magic_str = magic.decode('utf-8', errors='ignore')
        
        print(f"  [Header Details]")
        print(f"  Magic Number              : '{magic_str}' (Hex: {magic.hex().upper()})")
        print(f"  Total Registered Songs    : {num_songs}")
        print(f"  File Size on Disk         : {file_size / 1024:.2f} KB ({file_size} bytes)")

        if magic_str != "SMUS":
            print("[Error] Magic bytes do not match 'SMUS'!")
            sys.exit(1)

        # 2. Read Song Metadata (num_songs * 38 bytes)
        metadata_bytes = num_songs * 38
        songs_data = f.read(metadata_bytes)
        if len(songs_data) < metadata_bytes:
            print("[Error] File truncated, cannot read full song registry!")
            sys.exit(1)

        song_list = []
        cumulative_hashes = 0
        
        print(f"\n  [Registered Song Metadata Registry]")
        print(f"  {'-'*75}")
        print(f"  {'ID':<5} | {'Song Name (UTF-8 Decoded)':<35} | {'Metadata Size':<15} | {'Hash Count':<12}")
        print(f"  {'-'*75}")
        
        for i in range(num_songs):
            offset = i * 38
            song_id, name_bytes, num_hashes = struct.unpack('<H32sI', songs_data[offset:offset+38])
            song_name = name_bytes.decode('utf-8').rstrip('\x00')
            song_list.append({
                'song_id': song_id,
                'song_name': song_name,
                'num_hashes': num_hashes
            })
            cumulative_hashes += num_hashes
            print(f"  {song_id:<5} | {song_name:<35} | {'38 bytes':<15} | {num_hashes:<12,}")
            
        print(f"  {'-'*75}")
        print(f"  Total Cumulative Hashes Expectation : {cumulative_hashes:,} entries")

        # 3. Validate Inverted Index section
        index_bytes = file_size - (6 + metadata_bytes)
        expected_index_bytes = cumulative_hashes * 8
        
        print(f"\n  [Inverted Index Integrity Check]")
        print(f"  Inverted Index Byte Offset: {6 + metadata_bytes} bytes")
        print(f"  Inverted Index Bytes Read : {index_bytes} bytes")
        print(f"  Expected Index Bytes      : {expected_index_bytes} bytes")

        if index_bytes == expected_index_bytes:
            print("  -> Status: INTEGRITY PASS (Index size exactly matches cumulative hash count!)")
        else:
            print(f"  -> Status: INTEGRITY FAIL (Expected {expected_index_bytes} bytes, but got {index_bytes})")
            sys.exit(1)

        # 4. Load the entire sorted Inverted Index
        print("\n  Loading and verifying sorted order of Inverted Index Table...")
        index_data = f.read(index_bytes)
        entries = []
        
        is_sorted = True
        last_hash = 0
        
        for i in range(cumulative_hashes):
            offset = i * 8
            hash_val, song_id, t_anchor = struct.unpack('<IHH', index_data[offset:offset+8])
            entries.append((hash_val, song_id, t_anchor))
            
            if hash_val < last_hash:
                is_sorted = False
            last_hash = hash_val
            
        if is_sorted:
            print("  -> Status: ORDER PASS (Hashes are 100% sorted in ascending order. Ready for Binary Search!)")
        else:
            print("  -> Status: ORDER FAIL (Hashes are NOT in ascending sorted order!)")
            sys.exit(1)

        # 5. Simulate a live O(log N) Binary Search query
        print("\n  [Binary Search Query Simulation]")
        # Let's pick a hash from the middle of the database to query
        sample_index = cumulative_hashes // 2
        target_hash, actual_song_id, actual_t_anchor = entries[sample_index]
        
        print(f"  Target Hash to Query      : 0x{target_hash:08X} ({target_hash})")
        
        # Binary search implementation in Python
        start_time = time.perf_counter()
        
        # Perform standard binary search to find the lower bound
        low = 0
        high = len(entries) - 1
        found_idx = -1
        
        while low <= high:
            mid = (low + high) // 2
            mid_hash = entries[mid][0]
            
            if mid_hash == target_hash:
                found_idx = mid
                high = mid - 1 # Keep moving left to find the first occurrence
            elif mid_hash < target_hash:
                low = mid + 1
            else:
                high = mid - 1
                
        duration = (time.perf_counter() - start_time) * 1000000 # convert to microseconds
        
        if found_idx != -1:
            print(f"  -> Status: MATCH FOUND in {duration:.2f} microseconds!")
            
            # Scan for all matches with this same hash value
            idx = found_idx
            match_num = 1
            while idx < len(entries) and entries[idx][0] == target_hash:
                h_val, s_id, t_anc = entries[idx]
                s_name = next((s['song_name'] for s in song_list if s['song_id'] == s_id), "Unknown")
                print(f"     Match #{match_num}: Song ID = {s_id} ('{s_name}'), Original t_anchor = {t_anc} frames")
                idx += 1
                match_num += 1
        else:
            print("  -> Status: MATCH NOT FOUND!")

    print("======================================================================")

if __name__ == '__main__':
    inspect_db()
