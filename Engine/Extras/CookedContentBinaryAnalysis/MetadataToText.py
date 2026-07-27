"""
Metadata to Text — Cooked Asset Binary Dumper

Recursively scans a directory for .uexp files, extracts the __BEGIN_/__END_
marker hierarchy from each, and writes structured text dumps preserving the
original folder layout.

Usage:
    python MetadataToText.py <input_dir> <output_dir> [--nohex] [--workers N]

Arguments:
    <input_dir>   Root folder to scan for .uexp files
    <output_dir>  Output folder for .txt dumps (mirrors input structure)
    --nohex       Disable hex dumps (hex is ON by default)
    --workers N   Number of parallel workers (default: CPU count, max 61)
"""

import sys
import os
from pathlib import Path
from concurrent.futures import ProcessPoolExecutor, as_completed

# ─────────────────────────────────────────────
# Constants
# ─────────────────────────────────────────────

BEGIN_MARKER = b"__BEGIN_"
END_MARKER = b"__END_"
SUFFIX = b"__"


# ─────────────────────────────────────────────
# Marker scanning
# ─────────────────────────────────────────────

def find_marker(data, pos, prefix):
    """Check if pos starts a __BEGIN_X__ or __END_X__ marker.
    Returns (name, marker_length) or None."""
    prefix_len = len(prefix)
    if len(data) - pos < prefix_len + 3:
        return None
    if data[pos:pos + prefix_len] != prefix:
        return None
    name_start = pos + prefix_len
    max_scan = min(name_start + 256, len(data) - 1)
    for i in range(name_start, max_scan):
        if data[i:i + 2] == SUFFIX:
            name_len = i - name_start
            if name_len > 0 and all(32 <= data[j] < 127 for j in range(name_start, i)):
                name = data[name_start:i].decode('ascii')
                return name, i + 2 - pos
    return None


def scan_markers(data):
    """
    Scan binary data for __BEGIN_/__END_ markers.
    Returns (parsed_lines, error_count).

    parsed_lines is a list of tuples:
      ("begin", depth, name)
      ("end", depth, name)
      ("data", depth, start_offset, end_offset, size)
      ("error", message)
    """
    stack = []
    pos = 0
    last_marker_end = 0
    lines = []
    errors = 0
    num_markers = 0

    while pos < len(data):
        begin = find_marker(data, pos, BEGIN_MARKER)
        end = find_marker(data, pos, END_MARKER)

        if begin:
            name, marker_len = begin

            # Data gap before this marker
            data_bytes = pos - last_marker_end
            if data_bytes > 0:
                lines.append(("data", len(stack), last_marker_end, pos, data_bytes))

            lines.append(("begin", len(stack), name))
            stack.append(name)
            pos += marker_len
            last_marker_end = pos

        elif end:
            name, marker_len = end

            # Data gap before this marker
            data_bytes = pos - last_marker_end
            if data_bytes > 0:
                lines.append(("data", len(stack), last_marker_end, pos, data_bytes))

            if stack and stack[-1] == name:
                stack.pop()
                num_markers += 1
            else:
                expected = stack[-1] if stack else "<empty stack>"
                lines.append(("error", f"END {name} does not match {expected}"))
                errors += 1

            lines.append(("end", len(stack), name))
            pos += marker_len
            last_marker_end = pos
        else:
            pos += 1

    # Trailing data after last marker
    trailing = len(data) - last_marker_end
    if trailing > 0:
        lines.append(("data", 0, last_marker_end, len(data), trailing))

    # Unclosed markers
    if stack:
        for name in reversed(stack):
            lines.append(("error", f"UNCLOSED: {name}"))
        errors += len(stack)

    return lines, num_markers, errors


# ─────────────────────────────────────────────
# Text rendering
# ─────────────────────────────────────────────

def format_hex(data, depth):
    """Format a byte range as an indented hex dump."""
    lines = []
    indent = "\t" * depth
    for offset in range(0, len(data), 16):
        chunk = data[offset:offset + 16]
        hex_left = " ".join(f"{b:02X}" for b in chunk[:8])
        hex_right = " ".join(f"{b:02X}" for b in chunk[8:])
        hex_part = f"{hex_left}  {hex_right}"
        ascii_part = "".join(chr(b) if 32 <= b < 127 else "." for b in chunk)
        lines.append(f"{indent}{offset:08X}  {hex_part:<49s} |{ascii_part}|")
    return lines


def render_text(parsed_lines, data, hex_dump=True):
    """Convert parsed lines to text output."""
    text_lines = []
    for entry in parsed_lines:
        kind = entry[0]
        if kind == "begin":
            _, depth, name = entry
            text_lines.append(f"{'	' * depth}BEGIN {name}")
        elif kind == "end":
            _, depth, name = entry
            text_lines.append(f"{'	' * depth}END {name}")
        elif kind == "data":
            _, depth, start, end, size = entry
            indent = "\t" * depth
            text_lines.append(f"{indent}[{size} bytes data]")
            if hex_dump:
                text_lines.extend(format_hex(data[start:end], depth))
        elif kind == "error":
            text_lines.append(f"!!! ERROR: {entry[1]}")
    return text_lines


# ─────────────────────────────────────────────
# Single file processing
# ─────────────────────────────────────────────

def process_file(input_path, output_path, hex_dump=True):
    """
    Process one .uexp file: scan for markers, write structured text dump.
    Returns dict with basic stats.
    """
    try:
        data = Path(input_path).read_bytes()
        file_size = len(data)

        if BEGIN_MARKER not in data:
            return {
                'input_path': str(input_path),
                'file_size': file_size,
                'skipped': True,
                'num_markers': 0,
                'errors': 0,
            }

        parsed_lines, num_markers, errors = scan_markers(data)
        text_lines = render_text(parsed_lines, data, hex_dump)

        out = Path(output_path)
        out.parent.mkdir(parents=True, exist_ok=True)

        header = [
            "# Binary Structured Dump",
            f"# Source: {input_path}",
            f"# Size: {file_size:,} bytes",
            f"# Markers found: {num_markers}",
            f"# Errors: {errors}",
            "",
        ]

        out.write_text("\n".join(header + text_lines) + "\n", encoding="utf-8")

        return {
            'input_path': str(input_path),
            'file_size': file_size,
            'skipped': False,
            'num_markers': num_markers,
            'errors': errors,
        }

    except Exception as e:
        return {
            'input_path': str(input_path),
            'file_size': 0,
            'skipped': False,
            'num_markers': 0,
            'errors': 1,
            'exception': str(e),
        }


# ─────────────────────────────────────────────
# Main
# ─────────────────────────────────────────────

def main():
    if len(sys.argv) < 3:
        print(f"Usage: python {sys.argv[0]} <input_dir> <output_dir> [--nohex] [--workers N]")
        sys.exit(1)

    input_dir = Path(sys.argv[1])
    output_dir = Path(sys.argv[2])

    if not input_dir.is_dir():
        print(f"Error: {input_dir} is not a directory")
        sys.exit(1)

    hex_dump = True
    max_workers = min(os.cpu_count() or 4, 61)

    args = sys.argv[3:]
    i = 0
    while i < len(args):
        if args[i] == "--nohex":
            hex_dump = False
        elif args[i] == "--workers" and i + 1 < len(args):
            i += 1
            max_workers = min(int(args[i]), 61)
        i += 1

    # Collect .uexp files
    print(f"Scanning {input_dir} for .uexp files...")
    uexp_files = sorted(input_dir.rglob("*.uexp"))
    total_files = len(uexp_files)
    print(f"Found {total_files:,} .uexp files")

    if not uexp_files:
        print("Nothing to process.")
        sys.exit(0)

    # Build (input, output) pairs preserving folder structure
    jobs = []
    for f in uexp_files:
        rel = f.relative_to(input_dir)
        out_path = output_dir / rel.with_suffix(".txt")
        jobs.append((str(f), str(out_path), hex_dump))

    # Process files
    total_markers = 0
    total_errors = 0
    files_with_markers = 0
    files_skipped = 0

    print(f"Processing with {max_workers} workers...")
    print(f"Hex dump: {'ON' if hex_dump else 'OFF'}")

    with ProcessPoolExecutor(max_workers=max_workers) as executor:
        futures = {
            executor.submit(process_file, inp, out, hx): inp
            for inp, out, hx in jobs
        }
        done = 0
        for future in as_completed(futures):
            done += 1
            if done % 1000 == 0 or done == total_files:
                print(f"  {done:,}/{total_files:,} files processed...")

            result = future.result()
            if result.get('skipped'):
                files_skipped += 1
            else:
                files_with_markers += 1
                total_markers += result['num_markers']
                total_errors += result['errors']

            if 'exception' in result:
                print(f"  ERROR: {result['input_path']}: {result['exception']}")

    # Summary
    print()
    print("─" * 50)
    print(f"  Files scanned:       {total_files:,}")
    print(f"  Files with markers:  {files_with_markers:,}")
    print(f"  Files skipped:       {files_skipped:,}")
    print(f"  Total markers:       {total_markers:,}")
    print(f"  Total errors:        {total_errors:,}")
    print(f"  Output directory:    {output_dir.resolve()}")
    print("─" * 50)
    print("Done.")


if __name__ == "__main__":
    main()
