# VerseCmd Runtime Tests

Every `.verse` file under this directory is a script that the test harness runs through VerseCmd (`verse.exe`),
checking its exit code, output and files against the expectations in its `<versecmd-test>` tags.

## Directory structure

```
Tests/
  API/              # VerseCmd natives: Print, Exit, Args, Env, time, random
    IO/             # File I/O and stdin
  Language/         # Script structure: prefix and statements, Args and Env, script errors
  Integration/      # Programs combining several natives
```

## Running a script

A script can be run directly; relative script paths resolve against the current directory:

```
verse.exe path/to/test.verse arg1 arg2
```

## `<versecmd-test>` tags

Each tag is TOML written in `#` comment lines between `<versecmd-test>` and `</versecmd-test>`, and defines one run of
the script. A file with several tags runs once per tag; a file without tags runs once with no arguments, expecting exit
code zero.

```verse
# <versecmd-test>
# name = "with_args"
# args = ["hello", "world"]
# [expect]
# stdout_matches = ["^hello\\nworld$"]
# </versecmd-test>
```

All fields are optional:

```toml
name = "test_name"              # Test name (defaults to the file name without extension)
args = ["arg1", "arg2"]         # Arguments passed to the script after its path
stdin = "input text\n"          # Data written to stdin (default: no stdin)
timeout = 60                    # Timeout in seconds (default: 60)

[env]                           # Environment variables set for the process
VAR1 = "value1"

[setup_files]                   # Files created in the sandbox before the run
"input.txt" = "file content"

[expect]
exit = 0                        # Expected exit code (default: 0)
stdout_matches = ["pattern"]    # Python regexes that must match stdout
stderr_matches = ["pattern"]    # Python regexes that must match stderr
files_exist = ["output.txt"]    # Files that must exist in the sandbox after the run
files_not_exist = ["temp.txt"]  # Files that must not exist in the sandbox after the run

[expect.files_match]            # Regexes that must match a file's contents
"output.txt" = ["^expected"]
```

Each run gets a fresh temporary sandbox directory as its working directory, so file paths in a script and in its tags
are relative to the sandbox.

## What belongs here

Tests here need `verse.exe`: VerseCmd's natives, and scripts actually running. Compile-time behavior of scripts, such
as which members belong to the prefix and the script errors, is tested by the `script` macro in
`Engine/Source/Programs/VerseTestScriptCmd/Tests/Script.versetest`, and general language behavior belongs in the
VerseTestScriptCmd suite.
