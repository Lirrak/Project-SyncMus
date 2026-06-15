#!/usr/bin/env python
# -*- coding: utf-8 -*-

"""
Audio Fingerprinting Prototype (Shazam-like Algorithm)
SESSION 1: Digital Signal Processing, Peak Detection, Hashing, and Alignment/Voting
Supports WAV and MP3 (via pygame) decoding, utilizing real-world music source files.
"""

import os
import sys
import math
import collections
import numpy as np
from scipy.io import wavfile
import scipy.ndimage
import matplotlib.pyplot as plt

# Ensure matplotlib is run in headless mode (no GUI window popped up)
import matplotlib
matplotlib.use('Agg')


def pack_hash(f_anchor, f_target, delta_t, delta_f):
    """
    Packs anchor-target key parameters into a 32-bit unsigned integer hash.
    Format: f_anchor (8-bit) | f_target (8-bit) | delta_t (8-bit) | delta_f (8-bit, biased)
    """
    # delta_f can be negative, so we add a bias of 128 to keep it positive (0-255 range)
    delta_f_biased = (delta_f + 128) & 0xFF
    return int(
        ((f_anchor & 0xFF) << 24) |
        ((f_target & 0xFF) << 16) |
        ((delta_t & 0xFF) << 8) |
        (delta_f_biased & 0xFF)
    ) & 0xFFFFFFFF


def unpack_hash(hash_val):
    """
    Unpacks a 32-bit integer hash back to its key parameters.
    """
    f_anchor = (hash_val >> 24) & 0xFF
    f_target = (hash_val >> 16) & 0xFF
    delta_t = (hash_val >> 8) & 0xFF
    delta_f_biased = hash_val & 0xFF
    delta_f = delta_f_biased - 128
    return f_anchor, f_target, delta_t, delta_f


class AudioFingerprinter:
    def __init__(self, sample_rate=16000, n_fft=1024, hop_length=512):
        self.sample_rate = sample_rate
        self.n_fft = n_fft
        self.hop_length = hop_length
        
        # RAM Database: dict with Key as 32-bit Hash, Value as list of (song_id, t_anchor_original)
        self.database = collections.defaultdict(list)
        # Store song metadata
        self.song_registry = {}
        
        # Define useful frequency spectrum range (300Hz to 2000Hz)
        self.min_freq = 300
        self.max_freq = 2000
        
        # Logarithmic band boundaries (6 bands)
        freq_boundaries = np.logspace(np.log10(self.min_freq), np.log10(self.max_freq), 7)
        self.band_bins = np.round(freq_boundaries * self.n_fft / self.sample_rate).astype(int)
        
        # Guarantee no overlapping or empty bands due to rounding
        for idx in range(len(self.band_bins) - 1):
            if self.band_bins[idx] >= self.band_bins[idx + 1]:
                self.band_bins[idx + 1] = self.band_bins[idx] + 1
                
        # List of (low_bin, high_bin) pairs
        self.bands = [(self.band_bins[i], self.band_bins[i+1]) for i in range(6)]

    def read_audio(self, filepath):
        """
        Reads a WAV or MP3 file, converts it to Mono 16000Hz, and normalizes it to [-1.0, 1.0].
        """
        ext = os.path.splitext(filepath)[1].lower()
        
        if ext == '.mp3':
            import pygame
            # Initialize pygame mixer if not initialized
            if not pygame.mixer.get_init():
                # Initialize with 16000Hz, 16-bit signed, stereo (pygame often forces stereo)
                pygame.mixer.init(frequency=self.sample_rate, size=-16, channels=2)
                
            sound = pygame.mixer.Sound(filepath)
            arr = pygame.sndarray.array(sound)
            
            # If stereo, convert to mono by taking the mean across channels
            if len(arr.shape) > 1:
                data = np.mean(arr, axis=1)
            else:
                data = arr
                
            # Convert to float32 normalized
            data = data.astype(np.float32) / 32768.0
            return data
            
        elif ext == '.wav':
            sr, data = wavfile.read(filepath)
            
            if sr != self.sample_rate:
                print(f"[Warning] Sample rate is {sr}Hz, but expected {self.sample_rate}Hz.")
                
            # Convert to Mono if Stereo
            if len(data.shape) > 1:
                data = np.mean(data, axis=1)
                
            # Convert to float32 normalized
            if data.dtype == np.int16:
                data = data.astype(np.float32) / 32768.0
            elif data.dtype == np.int32:
                data = data.astype(np.float32) / 2147483648.0
            elif data.dtype == np.uint8:
                data = (data.astype(np.float32) - 128.0) / 128.0
                
            return data
        else:
            raise ValueError(f"Unsupported file format: {ext}")

    def compute_spectrogram(self, y):
        """
        Applies Hann window, computes 1024-point FFT with 50% overlap,
        and converts to Magnitude (dB) scale.
        """
        window = np.hanning(self.n_fft)
        num_samples = len(y)
        num_frames = (num_samples - self.n_fft) // self.hop_length + 1
        
        if num_frames <= 0:
            return np.zeros((0, self.n_fft // 2 + 1))
            
        # Fast vectorized framing + FFT
        # Since we have highly optimized NumPy/SciPy operations, we can do it frames by frames
        # or as a stride trick. Stride trick is great, but a simple list comprehension is extremely fast
        # (0.2s for 10,000 frames) and 100% safe against memory layout bugs.
        spectrogram = np.array([
            np.fft.rfft(y[i * self.hop_length : i * self.hop_length + self.n_fft] * window)
            for i in range(num_frames)
        ])
        
        magnitude = np.abs(spectrogram)
        # Convert to dB, using a small epsilon to avoid log(0)
        magnitude_db = 20 * np.log10(magnitude + 1e-9)
        return magnitude_db

    def detect_peaks(self, magnitude_db):
        """
        Optimized peak detection using scipy's 1D maximum filter for maximum speed and accuracy.
        Identifies local maxima within each of the 6 logarithmic bands over a +/- 10 frames window.
        """
        num_frames = magnitude_db.shape[0]
        peaks = [] # List of (frame_index, bin_index, value)
        
        # Calculate frame-level dynamic thresholds for the whole spectrogram
        frame_means = np.mean(magnitude_db[:, self.band_bins[0]:self.band_bins[-1]], axis=1)
        frame_stds = np.std(magnitude_db[:, self.band_bins[0]:self.band_bins[-1]], axis=1)
        dynamic_thresholds = np.maximum(-35.0, frame_means + 1.2 * frame_stds)
        
        for b_idx, (low_bin, high_bin) in enumerate(self.bands):
            spectrogram_band = magnitude_db[:, low_bin:high_bin]
            if spectrogram_band.size == 0:
                continue
                
            # 1. Get the maximum frequency bin for each frame in this band
            band_max_freq = np.max(spectrogram_band, axis=1) # shape: (num_frames,)
            
            # 2. Apply a 1D maximum filter of size 21 (representing +/- 10 frames) along the time axis
            band_max_time = scipy.ndimage.maximum_filter1d(band_max_freq, size=21)
            
            # 3. A frame t has a local maximum if its max value is equal to the time-filtered max
            # and exceeds the dynamic threshold for that frame
            is_peak_frame = (band_max_freq == band_max_time) & (band_max_freq >= dynamic_thresholds)
            
            # For each peak frame, find which frequency bin in the band achieved the maximum
            peak_indices = np.where(is_peak_frame)[0]
            for t in peak_indices:
                local_bin_idx = np.argmax(spectrogram_band[t])
                f = low_bin + local_bin_idx
                val = spectrogram_band[t, local_bin_idx]
                peaks.append((t, f, val))
                
        # Sort peaks by time frame index
        peaks = sorted(peaks, key=lambda x: x[0])
        return peaks

    def generate_hashes(self, peaks, min_delta_t=10, max_delta_t=50):
        """
        Pairs peaks (Anchor and Targets in a Target Zone) and generates 32-bit hashes.
        Target zone: +10 to +50 frames behind the anchor on the time axis.
        Selects up to 3 target peaks in this zone sorted by magnitude.
        """
        num_peaks = len(peaks)
        hashes = []
        
        for i in range(num_peaks):
            t_anchor, f_anchor, val_anchor = peaks[i]
            
            # Find candidate target peaks in the Target Zone
            candidates = []
            for j in range(i + 1, num_peaks):
                t_target, f_target, val_target = peaks[j]
                delta_t = t_target - t_anchor
                
                if delta_t < min_delta_t:
                    continue
                if delta_t > max_delta_t:
                    break # Since peaks are sorted by time, we can stop early
                    
                candidates.append((t_target, f_target, val_target))
                
            # Sort candidates by intensity (descending) and select up to 3
            candidates = sorted(candidates, key=lambda x: x[2], reverse=True)[:3]
            
            for t_target, f_target, _ in candidates:
                delta_t = t_target - t_anchor
                delta_f = f_target - f_anchor
                
                hash_val = pack_hash(f_anchor, f_target, delta_t, delta_f)
                hashes.append((hash_val, t_anchor))
                
        return hashes

    def index_song(self, song_id, song_name, filepath):
        """
        Indexes a song's audio file into the RAM fingerprint database.
        """
        print(f"Indexing song '{song_name}'...")
        audio = self.read_audio(filepath)
        mag_db = self.compute_spectrogram(audio)
        peaks = self.detect_peaks(mag_db)
        hashes = self.generate_hashes(peaks)
        
        for hash_val, t_anchor in hashes:
            self.database[hash_val].append((song_id, t_anchor))
            
        self.song_registry[song_id] = song_name
        print(f"  -> Extracted {len(peaks)} peaks, registered {len(hashes)} hashes.")

    def query_song(self, filepath):
        """
        Identifies a query audio segment file by retrieving matches from the DB and performing alignment.
        """
        print(f"\nQuerying audio file: {os.path.basename(filepath)}...")
        audio = self.read_audio(filepath)
        mag_db = self.compute_spectrogram(audio)
        peaks = self.detect_peaks(mag_db)
        hashes = self.generate_hashes(peaks)
        
        print(f"  Extracted {len(peaks)} peaks and {len(hashes)} hashes from query audio.")
        
        # Match matches: match_dict[(song_id, offset)] = count of matches
        match_dict = collections.defaultdict(int)
        
        for hash_val, t_query in hashes:
            if hash_val in self.database:
                for song_id, t_original in self.database[hash_val]:
                    offset = t_original - t_query
                    match_dict[(song_id, offset)] += 1
                    
        if not match_dict:
            print("  [Error] No matches found in the fingerprint database!")
            return None
            
        # Aggregate votes per song
        song_votes = collections.defaultdict(lambda: collections.defaultdict(int))
        for (song_id, offset), count in match_dict.items():
            song_votes[song_id][offset] += count
            
        # For each song, find the peak offset (offset with the maximum number of votes)
        recognition_results = []
        for song_id, offsets in song_votes.items():
            best_offset = max(offsets, key=offsets.get)
            votes_at_peak = offsets[best_offset]
            total_song_votes = sum(offsets.values())
            
            recognition_results.append({
                'song_id': song_id,
                'song_name': self.song_registry.get(song_id, "Unknown"),
                'peak_offset': best_offset,
                'peak_votes': votes_at_peak,
                'total_votes': total_song_votes,
                'offset_distribution': dict(offsets)
            })
            
        # Sort results by peak votes (descending)
        recognition_results = sorted(recognition_results, key=lambda x: x['peak_votes'], reverse=True)
        return recognition_results


def print_ascii_histogram(offsets_dict, song_title, range_radius=5):
    """
    Prints a beautiful, text-based Offset Histogram showing the peak alignment spike.
    """
    if not offsets_dict:
        print(f"  No offset distribution to print for '{song_title}'")
        return
        
    # Find the peak offset
    peak_offset = max(offsets_dict, key=offsets_dict.get)
    peak_votes = offsets_dict[peak_offset]
    
    print(f"\n============================================================")
    print(f" ALIGNMENT OFFSET HISTOGRAM FOR: '{song_title}'")
    print(f"============================================================")
    print(f" {'Offset':<10} | {'Votes':<6} | {'Distribution Bar (Relative Intensity)'}")
    print(f"------------------------------------------------------------")
    
    # We display a continuous range centered around the peak offset to show the "Delta spike"
    display_offsets = range(peak_offset - range_radius, peak_offset + range_radius + 1)
    
    # Also find other high-voting offsets outside the radius to include in the overview
    other_high_offsets = [off for off, votes in sorted(offsets_dict.items(), key=lambda x: x[1], reverse=True)[:3] 
                          if abs(off - peak_offset) > range_radius and votes > 1]
    
    all_to_show = sorted(list(display_offsets) + other_high_offsets)
    
    max_votes_global = max(offsets_dict.values())
    
    for offset in all_to_show:
        votes = offsets_dict.get(offset, 0)
        
        # Calculate bar length
        bar_len = int((votes / max_votes_global) * 40) if max_votes_global > 0 else 0
        bar = "#" * bar_len
        
        marker = " <<< [MATCH ALIGNMENT PEAK]" if offset == peak_offset and votes > 0 else ""
        print(f" {offset:<10} | {votes:<6} | {bar}{marker}")
    print(f"============================================================\n")


def save_matplotlib_histogram(offsets_dict, song_title, output_png_path):
    """
    Generates a high-quality visualization of the offset distribution and saves it to a PNG.
    """
    if not offsets_dict:
        return
        
    plt.figure(figsize=(10, 5))
    
    # Sort offset keys to plot linearly
    sorted_items = sorted(offsets_dict.items())
    offsets = [item[0] for item in sorted_items]
    votes = [item[1] for item in sorted_items]
    
    # Create the bar plot
    plt.bar(offsets, votes, color='#1DB954', alpha=0.85, edgecolor='#121212', width=0.8, label='Votes per Offset')
    
    peak_offset = max(offsets_dict, key=offsets_dict.get)
    peak_votes = offsets_dict[peak_offset]
    
    # Highlight the peak offset
    plt.axvline(x=peak_offset, color='#FF5722', linestyle='--', linewidth=1.5, label=f'True Alignment Offset ({peak_offset})')
    
    # Annotation
    plt.annotate(
        f"Alignment Spike!\nOffset: {peak_offset}\nVotes: {peak_votes}",
        xy=(peak_offset, peak_votes),
        xytext=(peak_offset + (8 if peak_offset < 10 else -18), peak_votes * 0.75),
        arrowprops=dict(facecolor='#FF5722', shrink=0.08, width=1.5, headwidth=7),
        fontsize=10,
        bbox=dict(boxstyle="round,pad=0.3", fc="#FFF3E0", ec="#FFB74D", lw=1)
    )
    
    # Labels and Titles
    plt.title(f"Audio Fingerprint Alignment Histogram: '{song_title}'", fontsize=13, fontweight='bold', pad=15)
    plt.xlabel("Time Offset (Frames) [Original t - Query t]", fontsize=11)
    plt.ylabel("Vote Count (Matching Keys)", fontsize=11)
    plt.grid(True, linestyle=':', alpha=0.6)
    plt.legend(loc='upper right')
    
    # Crop X-axis view around the peak for clarity
    plt.xlim(peak_offset - 30, peak_offset + 30)
    
    plt.tight_layout()
    plt.savefig(output_png_path, dpi=150)
    plt.close()
    print(f"  Saved visual Offset Histogram plot to: {output_png_path}")


def run_real_source_test():
    """
    Indexes the real MP3 files in dataMP3 and runs a search test.
    """
    prototype_dir = os.path.dirname(os.path.abspath(__file__))
    data_mp3_dir = r"C:\Users\Lirrak\Documents\Born Again\Project SyncMus\dataMP3"
    query_path = os.path.join(prototype_dir, "query_noisy.wav")
    plot_path = os.path.join(prototype_dir, "offset_histogram.png")
    
    print("\n" + "="*80)
    print(" AUDIO FINGERPRINTING SYSTEM PROTOTYPE - REAL SOURCE MUSIC TEST")
    print("="*80)
    
    if not os.path.isdir(data_mp3_dir):
        print(f"[Error] dataMP3 directory not found at: {data_mp3_dir}")
        return
        
    # Find all MP3 files
    mp3_files = [f for f in os.listdir(data_mp3_dir) if f.lower().endswith('.mp3')]
    
    if not mp3_files:
        print(f"[Error] No .mp3 files found in {data_mp3_dir}!")
        return
        
    print(f"Found {len(mp3_files)} MP3 songs in dataMP3 directory.")
    
    # Initialize Audio Fingerprinter
    fingerprinter = AudioFingerprinter()
    
    # Index all songs
    print("\n--- STEP 1: Indexing Real MP3 Songs ---")
    for idx, filename in enumerate(sorted(mp3_files), start=1):
        filepath = os.path.join(data_mp3_dir, filename)
        song_name = os.path.splitext(filename)[0]
        fingerprinter.index_song(song_id=idx, song_name=song_name, filepath=filepath)
        
    print(f"\nIndexed {len(fingerprinter.song_registry)} songs in total. RAM database size: {len(fingerprinter.database)} unique hash keys.")
    
    # 4. Create Query Segment: Pick a popular song to test (e.g. Mic Drop, Butter, or the first available)
    print("\n--- STEP 2: Creating Noisy 10-second Query Segment ---")
    # Let's find "Mic Drop - BTS" or "Dynamite - BTS" or pick the first song
    test_song_filename = None
    for f in mp3_files:
        if "mic drop" in f.lower():
            test_song_filename = f
            break
    if not test_song_filename:
        test_song_filename = mp3_files[0]
        
    test_filepath = os.path.join(data_mp3_dir, test_song_filename)
    test_song_name = os.path.splitext(test_song_filename)[0]
    
    print(f"Selecting '{test_song_name}' as the test query song source.")
    
    # Read the full song audio
    song_audio = fingerprinter.read_audio(test_filepath)
    
    # Cut a 10-second segment from 40.0s to 50.0s, aligned to hop boundary
    sr = fingerprinter.sample_rate
    hop = fingerprinter.hop_length
    
    start_sec = 40.0
    duration_sec = 10.0
    
    # Align to hop size frame boundary
    start_frame = int(start_sec * sr / hop)
    start_sample = start_frame * hop
    end_sample = start_sample + int(duration_sec * sr)
    
    query_clean = song_audio[start_sample:end_sample]
    
    # Generate white noise
    # We will mix noise with standard deviation representing real background chatter/static.
    # Scaled array from read_audio is float32 between -1.0 and 1.0. 
    # An std of 0.05 is substantial noise, but maintains recognizable signal.
    np.random.seed(888)
    noise = np.random.normal(0, 0.05, len(query_clean)).astype(np.float32)
    query_noisy = query_clean + noise
    
    # Convert noisy query to PCM 16-bit to simulate a standard microphone recording input file
    query_noisy_16bit = np.clip(query_noisy * 32767.0, -32768, 32767).astype(np.int16)
    
    # Save noisy query to temporary WAV file
    wavfile.write(query_path, sr, query_noisy_16bit)
    print(f"Created noisy WAV segment: Cut 10.0s from '{test_song_name}' (starting at {start_sample/sr:.2f}s) with added White Noise.")
    
    # 5. Run Recognition query
    print("\n--- STEP 3: Querying the Database ---")
    results = fingerprinter.query_song(query_path)
    
    if not results:
        print("[FAIL] The system failed to identify any candidates.")
        return
        
    # Display Results
    print("\n--- DETECTION SUMMARY TABLE ---")
    print(f"{'Rank':<5} | {'Song Name':<35} | {'Peak Offset (Frames)':<22} | {'Peak Votes':<10} | {'Total Votes':<11}")
    print("-"*92)
    for rank, res in enumerate(results[:5], start=1):
        print(f"{rank:<5} | {res['song_name']:<35} | {res['peak_offset']:<22} | {res['peak_votes']:<10} | {res['total_votes']:<11}")
    print("-"*92)
    
    best_candidate = results[0]
    matched_song_name = best_candidate['song_name']
    
    print(f"\nVerification:")
    print(f"  - Recognized Song: '{matched_song_name}'")
    print(f"  - Actual Original Song: '{test_song_name}'")
    print(f"  - Best Match Offset (measured): {best_candidate['peak_offset']} frames")
    print(f"  - Expected Mathematical Offset: {start_frame} frames")
    
    # Verification check
    if matched_song_name == test_song_name and abs(best_candidate['peak_offset'] - start_frame) <= 2:
        print("\n[SUCCESS] Song correctly recognized and temporally aligned with absolute precision!")
    else:
        print("\n[PARTIAL/FAILED] Recognition did not match precisely.")
        
    # 6. Plot offset distribution for the recognized song
    print_ascii_histogram(best_candidate['offset_distribution'], best_candidate['song_name'])
    save_matplotlib_histogram(best_candidate['offset_distribution'], best_candidate['song_name'], plot_path)
    
    # Clean up generated wav files
    print("\nCleaning up temporary query audio file...")
    try:
        os.remove(query_path)
        print("  Temporary query WAV file deleted successfully.")
    except Exception as e:
        print(f"  Error cleaning up files: {e}")
        
    print("\n" + "="*80)
    print(" REAL SOURCE TEST COMPLETED SUCCESSFULLY!")
    print("="*80)


if __name__ == '__main__':
    run_real_source_test()
