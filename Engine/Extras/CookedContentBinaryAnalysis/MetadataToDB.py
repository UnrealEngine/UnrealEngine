"""
Metadata to SQLite Database

Reads .uexp files, extracts marker content, and stores each instance
in a SQLite database with one table per marker tag. Each entry contains
the SHA256 hash and size of content from tag BEGIN to END (no raw bytes stored).

Usage:
    python MetadataToDB.py <input_dir> <output.db> [--workers N]
"""

import sys
import os
import hashlib
import sqlite3
import re
from pathlib import Path
from collections import defaultdict
from concurrent.futures import ProcessPoolExecutor, as_completed

BEGIN_PREFIX = b"__BEGIN_"
END_PREFIX = b"__END_"
SUFFIX = b"__"


def find_marker(data, pos, prefix):
    """Find a marker at pos, return (name, marker_length) or None."""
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


def scan_file(file_path):
    """
    Scan a .uexp file for all marker instances.
    Returns list of (full_path, content_hash, content_size, content_hex).
    content_hex is the raw bytes as hex string for specific tags, None otherwise.
    """
    try:
        data = Path(file_path).read_bytes()
    except Exception:
        return []

    if BEGIN_PREFIX not in data:
        return []

    results = []
    stack = []  # (name, data_start)
    pos = 0

    while pos < len(data):
        begin = find_marker(data, pos, BEGIN_PREFIX)
        end = find_marker(data, pos, END_PREFIX)

        if begin:
            name, marker_len = begin
            stack.append((name, pos + marker_len))
            pos += marker_len

        elif end:
            name, marker_len = end
            if stack and stack[-1][0] == name:
                data_start = stack.pop()
                content = data[data_start:pos]
                content_hash = hashlib.sha256(content).hexdigest()

                # Build full path
                full_path = "/".join(s[0] for s in stack) + ("/" if stack else "") + name

                # Store raw hex for small fixed-size tags (<=32 bytes)
                content_hex = content.hex() if len(content) <= 32 else None

                results.append((full_path, content_hash, len(content), content_hex))
            pos += marker_len
        else:
            pos += 1

    return results


def process_file(file_path):
    """Wrapper for multiprocessing. Returns (file_path, [(path, hash, size, hex), ...])."""
    instances = scan_file(file_path)
    return (str(file_path), instances)


def sanitize_table_name(path):
    """Convert a marker path to a valid SQLite table name."""
    name = re.sub(r'[^a-zA-Z0-9_]', '_', path)
    # Ensure doesn't start with a digit
    if name and name[0].isdigit():
        name = 't_' + name
    # Truncate if too long (SQLite has no hard limit but keep it reasonable)
    if len(name) > 200:
        name = name[:180] + '_' + hashlib.md5(path.encode()).hexdigest()[:16]
    return name


def main():
    if len(sys.argv) < 3:
        print(f"Usage: python {sys.argv[0]} <input_dir> <output.db> [--workers N]")
        sys.exit(1)

    input_dir = Path(sys.argv[1])
    db_path = Path(sys.argv[2])

    if not input_dir.is_dir():
        print(f"Error: {input_dir} is not a directory")
        sys.exit(1)

    max_workers = min(os.cpu_count() or 4, 61)
    for i, arg in enumerate(sys.argv):
        if arg == "--workers" and i + 1 < len(sys.argv):
            max_workers = min(int(sys.argv[i + 1]), 61)

    # Collect .uexp files
    print(f"Scanning {input_dir} for .uexp files...")
    uexp_files = sorted(input_dir.rglob("*.uexp"))
    print(f"Found {len(uexp_files):,} .uexp files")

    if not uexp_files:
        print("Nothing to process.")
        sys.exit(0)

    # Process files and collect all instances
    # Group by tag path: path -> [(file, content, hash, size), ...]
    tag_instances = defaultdict(list)
    total_instances = 0
    files_with_markers = 0
    total_files = len(uexp_files)

    print(f"Processing with {max_workers} workers...")
    with ProcessPoolExecutor(max_workers=max_workers) as executor:
        futures = {executor.submit(process_file, str(f)): f for f in uexp_files}
        done = 0
        for future in as_completed(futures):
            done += 1
            if done % 5000 == 0 or done == total_files:
                print(f"  {done:,}/{total_files:,} files processed...")

            file_path, instances = future.result()
            if instances:
                files_with_markers += 1
                for full_path, content_hash, content_size, content_hex in instances:
                    tag_instances[full_path].append((file_path, content_hash, content_size, content_hex))
                    total_instances += 1

    print(f"\nCollected {total_instances:,} marker instances across {len(tag_instances):,} unique tags")
    print(f"Files with markers: {files_with_markers:,}/{total_files:,}")

    # Create SQLite database
    if db_path.exists():
        db_path.unlink()
        print(f"Removed existing database: {db_path}")

    print(f"\nCreating database: {db_path}")
    conn = sqlite3.connect(str(db_path))
    cursor = conn.cursor()

    # Create a mapping table: tag_path -> table_name
    cursor.execute("""
        CREATE TABLE _tag_directory (
            tag_path TEXT PRIMARY KEY,
            table_name TEXT NOT NULL,
            instance_count INTEGER,
            unique_hashes INTEGER,
            total_bytes INTEGER
        )
    """)

    # Create a table for each tag and insert instances
    tags_sorted = sorted(tag_instances.keys())
    for tag_idx, tag_path in enumerate(tags_sorted, 1):
        instances = tag_instances[tag_path]
        table_name = sanitize_table_name(tag_path)

        if tag_idx % 50 == 0 or tag_idx == len(tags_sorted):
            print(f"  Writing tag {tag_idx:,}/{len(tags_sorted):,}: {tag_path} ({len(instances):,} instances)")

        # Check if any instance has content_hex
        has_hex = any(h is not None for _, _, _, h in instances)

        # Create table
        if has_hex:
            cursor.execute(f"""
                CREATE TABLE [{table_name}] (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    file_path TEXT NOT NULL,
                    content_hash TEXT NOT NULL,
                    content_size INTEGER NOT NULL,
                    content_value TEXT
                )
            """)
        else:
            cursor.execute(f"""
                CREATE TABLE [{table_name}] (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    file_path TEXT NOT NULL,
                    content_hash TEXT NOT NULL,
                    content_size INTEGER NOT NULL
                )
            """)

        # Create index on hash for fast dedup queries
        cursor.execute(f"CREATE INDEX [idx_{table_name}_hash] ON [{table_name}] (content_hash)")

        # Batch insert
        if has_hex:
            cursor.executemany(
                f"INSERT INTO [{table_name}] (file_path, content_hash, content_size, content_value) VALUES (?, ?, ?, ?)",
                [(fp, ch, cs, hx) for fp, ch, cs, hx in instances]
            )
        else:
            cursor.executemany(
                f"INSERT INTO [{table_name}] (file_path, content_hash, content_size) VALUES (?, ?, ?)",
                [(fp, ch, cs) for fp, ch, cs, _ in instances]
            )

        # Compute stats for directory
        unique_hashes = len(set(ch for _, ch, _, _ in instances))
        total_bytes = sum(cs for _, _, cs, _ in instances)

        cursor.execute(
            "INSERT INTO _tag_directory (tag_path, table_name, instance_count, unique_hashes, total_bytes) VALUES (?, ?, ?, ?, ?)",
            (tag_path, table_name, len(instances), unique_hashes, total_bytes)
        )

        conn.commit()

    # Summary
    cursor.execute("SELECT COUNT(*), SUM(instance_count), SUM(total_bytes) FROM _tag_directory")
    tag_count, total_inst, total_bytes = cursor.fetchone()

    conn.close()

    db_size = db_path.stat().st_size
    print(f"\nDone.")
    print(f"  Tags (tables):       {tag_count:,}")
    print(f"  Total instances:     {total_inst:,}")
    print(f"  Total content:       {total_bytes / (1024*1024):,.2f} MB")
    print(f"  Database size:       {db_size / (1024*1024):,.2f} MB")
    print(f"  Path:                {db_path.resolve()}")


if __name__ == "__main__":
    main()
