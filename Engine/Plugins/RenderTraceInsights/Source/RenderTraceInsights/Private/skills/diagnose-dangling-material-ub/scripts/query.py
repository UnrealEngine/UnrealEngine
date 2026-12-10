#!/usr/bin/env python3
# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
"""Runs SQL against a database written by RenderTrace.ExportMaterialCacheTrace and prints the result as a table.

Usage:
    query.py <db> "<sql>"            run the statements given inline
    query.py <db> --file <query.sql> run the statements in a file
In both cases the result of the last statement that returns rows is printed.
    query.py <db> --schema           print the meta table, then every table and view with its columns and row count

Output is capped (--limit rows, --width characters per cell) so results stay readable.
"""

import argparse
import os
import sqlite3
import sys

MIN_WIDTH = 4


def open_read_only(path):
    """Opens the database read-only. The plain path is used rather than a file URI, which would misread network paths and special
    characters; connect() would create a missing file, so the file is checked first, and query_only blocks writes."""
    if not os.path.isfile(path):
        raise FileNotFoundError(f'no database file at {path}')
    connection = sqlite3.connect(path)
    connection.execute('PRAGMA query_only = ON')
    return connection


def make_output_safe():
    """Names and paths from the database can contain characters the console encoding can't represent (e.g. cp1252 when the output
    is piped on Windows). Replace those instead of failing."""
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, 'reconfigure'):
            stream.reconfigure(errors='replace')


def split_statements(text):
    """Splits SQL text into statements. sqlite3.complete_statement knows about string literals, quoted identifiers, comments and
    trigger bodies, so only semicolons which really end a statement split it."""
    statements = []
    current = ''
    for character in text:
        current += character
        if character == ';' and sqlite3.complete_statement(current):
            statements.append(current.strip())
            current = ''
    if current.strip():
        statements.append(current.strip())
    return statements


def int_at_least(minimum):
    def parse(text):
        value = int(text)
        if value < minimum:
            raise argparse.ArgumentTypeError(f'must be at least {minimum}')
        return value
    return parse


def print_table(columns, rows, total, width):
    def cell(value):
        text = 'NULL' if value is None else str(value)
        return text if len(text) <= width else text[:width - 3] + '...'

    cells = [[cell(value) for value in row] for row in rows]
    widths = [len(name) for name in columns]
    for row in cells:
        for index, text in enumerate(row):
            widths[index] = max(widths[index], len(text))

    print(' | '.join(name.ljust(widths[index]) for index, name in enumerate(columns)))
    print('-+-'.join('-' * w for w in widths))
    for row in cells:
        print(' | '.join(text.ljust(widths[index]) for index, text in enumerate(row)))
    if total > len(rows):
        print(f'... {total - len(rows)} more rows (showing {len(rows)} of {total}; use --limit to change)')
    else:
        print(f'({total} rows)')


def run_script(connection, text, limit, width):
    """Runs every statement in the text. Trailing comments and statements like PRAGMA return no rows, so the last result set is
    printed rather than the result of the last statement."""
    last_result = None
    for statement in split_statements(text):
        cursor = connection.execute(statement)
        if cursor.description is not None:
            last_result = cursor
    print_cursor(last_result, limit, width)


def print_cursor(cursor, limit, width):
    if cursor is None or cursor.description is None:
        print('(statement executed, no result set)')
        return
    columns = [description[0] for description in cursor.description]
    rows = []
    total = 0
    for row in cursor:
        total += 1
        if len(rows) < limit:
            rows.append(row)
    print_table(columns, rows, total, width)


def print_schema(connection):
    print('== meta')
    for key, value in connection.execute('SELECT key, value FROM meta'):
        print(f'{key}: {value}')
    print()

    objects = connection.execute("SELECT type, name FROM sqlite_master WHERE type IN ('table', 'view') ORDER BY type, name").fetchall()
    for object_type, name in objects:
        columns = [f'{column[1]} {column[2]}'.strip() for column in connection.execute(f'PRAGMA table_info("{name}")')]
        if object_type == 'table':
            count = connection.execute(f'SELECT COUNT(*) FROM "{name}"').fetchone()[0]
            print(f'== table {name} ({count} rows)')
        else:
            print(f'== view {name}')
        print('   ' + ', '.join(columns))


def main():
    make_output_safe()
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('db')
    parser.add_argument('sql', nargs='?')
    parser.add_argument('--file')
    parser.add_argument('--schema', action='store_true')
    parser.add_argument('--limit', type=int_at_least(0), default=200)
    parser.add_argument('--width', type=int_at_least(MIN_WIDTH), default=160)
    args = parser.parse_args()
    if not args.schema and not args.file and not args.sql:
        parser.error('pass a SQL statement, --file or --schema')

    connection = None
    try:
        connection = open_read_only(args.db)
        if args.schema:
            print_schema(connection)
        elif args.file:
            # utf-8-sig also accepts files saved with a byte order mark (e.g. by Windows PowerShell 5 -Encoding UTF8).
            with open(args.file, encoding='utf-8-sig') as file:
                run_script(connection, file.read(), args.limit, args.width)
        else:
            # Inline SQL can hold several statements too; connection.execute() only accepts one.
            run_script(connection, args.sql, args.limit, args.width)
    except (sqlite3.Error, sqlite3.Warning) as error:
        # Python 3.11 and earlier raise sqlite3.Warning, which isn't an sqlite3.Error, for some misuse such as several statements in
        # one execute() call.
        print(f'SQL error: {error}', file=sys.stderr)
        return 1
    except UnicodeDecodeError as error:
        print(f'Error: {args.file} is not UTF-8 text: {error}', file=sys.stderr)
        return 1
    except OSError as error:
        print(f'Error: {error}', file=sys.stderr)
        return 1
    finally:
        if connection is not None:
            connection.close()
    return 0


if __name__ == '__main__':
    sys.exit(main())
