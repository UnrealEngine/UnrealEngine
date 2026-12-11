# Closed-Function Coverage

Last updated: 2026-12-02

A target built with `bAutoRTFMCoverage` records which AutoRTFM-enabled functions
actually executed in closed (transactional) context. The point is triage rather
than safety. A direct call from closed code to a disabled function is already a
compile error, so the build tells you where the edges are; what it cannot tell
you is which of those edges production actually takes, or anything at all about
reachability through virtual dispatch and function pointers.

Such a target must be built with debug information, and UnrealBuildTool fails
the build when it is not. A Windows image without it has no linker build id,
so it records no coverage (see [The coverage file](#the-coverage-file)), and on
every platform the coverage index is built from it. A build that turns debug
information off can pass `-ForceDebugInfo` to turn it back on.

On Windows, UnrealBuildTool also keeps debug information for every module and
for generated code of such a target, even where the target turns it off for
some of them, because a PE image names its internal-linkage flags only through
debug information (see [The coverage file](#the-coverage-file)). A Windows
sample-based PGO profile build links DWARF debug information rather than writing
a PDB, so its images have no linker build id, and UnrealBuildTool refuses to
build one with coverage.

The compiler side is described in
`Engine/Source/Programs/EpicClang/Docs/AutoRTFM.md`, under Closed-Function
Coverage. This document covers the runtime and the coverage file.

## Images

Coverage is recorded per linked image. Every executable or shared library that
contains an instrumented translation unit carries its own run of flag bytes, its
own bias, and one registration record, so a modular build records coverage per
module and a monolithic build records it for the whole program. The runtime
writes one coverage file per image, and nothing in the runtime treats the two
kinds of build differently.

The record is `autortfm_coverage_image` in `Public/AutoRTFM/CAPI.h`. The
compiler emits it and fills in where the image's flags start and stop, where
its bias is and where its sentinel flag is. A constructor in the image passes it to
`autortfm_coverage_register_image`, and registers
`autortfm_coverage_unregister_image` with `atexit`, which runs when a shared
library is unloaded as well as when the process exits. The runtime keeps all its
state for the image in the record's remaining fields, so registering needs no
allocation and works before `autortfm_initialize` has run.

## What the runtime owns

The runtime keeps the list of registered images, writes each one's coverage file,
and nothing else.

It has no dependency on Core. A coverage file takes its build version,
changelist and build URL from the `autortfm_coverage_options` that Core fills
from `BuildSettings` and passes to `autortfm_initialize`, so it names its build the
way the rest of the engine does. `BuildSettings` has no target identity, so
`AutoRTFM.Build.cs` passes that in a preprocessor definition.

| File | Contents |
|---|---|
| `Public/AutoRTFM/Coverage.h` | What a program needs to collect the coverage files of its own process (see [Collecting a process's coverage files](#collecting-a-processs-coverage-files)). |
| `Private/Coverage.h` | The coverage file header layout, and the runtime's entry points. |
| `Private/CoveragePlatform.h` | Everything the exporter needs from the operating system and the object format. |
| `Private/Coverage.cpp` | The image list, the exporter, the `autortfm_coverage_*` functions and the functions of `Public/AutoRTFM/Coverage.h`, with no platform conditionals of their own. |
| `Private/Windows/CoveragePlatform.cpp` | The Windows implementation. |
| `Private/Linux/CoveragePlatform.cpp` | The Linux implementation. |

`bAutoRTFMCoverage` takes effect only on a platform that builds with the
AutoRTFM compiler. Windows and Linux are the platforms the runtime supports.
Anything else fails at a `#error` in `Coverage.cpp` when coverage is enabled,
rather than failing to link against an implementation that does not exist.
Adding a platform means adding one `Private/<Platform>/CoveragePlatform.cpp`,
which UnrealBuildTool compiles only for that platform. The compiler already
brackets a MachO section, so a Mac runtime would only need the file.

## When an image is exported

`Coverage::Initialize`, which `autortfm_initialize` calls, exports every image
that has registered so far. That is every image in a monolithic build, and every
module loaded at start-up in a modular one. A process that defers its exports
until it forks exports nothing, as [A parent that only forks](#a-parent-that-only-forks)
describes.

A module loaded later registers from its constructor and is exported on the way
into the next transaction, where `autortfm_transact` checks a flag the
registration set. That keeps file creation out of the constructor, which on
Windows runs under the loader lock. Nothing is lost by waiting. An image's bias
is zero until it is exported, so a mark made before then lands on the flag
itself, and exporting starts the coverage file from the flags as they stand.
A child that the process forks exports every image again, into files of its
own, as [Forked processes](#forked-processes) describes.

Unregistering removes the image from the list. A mapped image's mapping is
flushed to its file, and left in place, because unmapping would race any thread
still marking through a bias it has already loaded, which at process exit would
be a crash rather than a lost mark. The flush matters on a file system that
writes a mapping back lazily, such as a Windows drive mounted into WSL, where a
reader could otherwise see the file without its marks well after the process
has exited. A module that is loaded and unloaded between two transactions was
never exported, so it is written out in full as it unregisters. An image that
was exported but could not be mapped has nothing more to write (see
[Failures](#failures)).

An image that is loaded again later carries on from the marks its earlier load
made when its path resolves to the same file, because its export finds the
coverage file that load wrote and keeps it (see below). A name that spells
`${UNIQUE_ID}` expands to a new ID for every export, so the image starts a fresh
file, and the earlier load's marks remain in the file that load wrote.

## Existing coverage files

An export that finds a file already at its path keeps that file when its
header is identical, byte for byte, to the header the image would write, and
its size matches. The header names the image's linker build id, its build, its
run kind and its layout, so such a file was written by this same image in a run
of the same kind, whether by an earlier load in this process or by another
process. Every mark it holds records a function that really ran, and keeping
it only adds true coverage. The exporter maps the file as it stands and folds
in the image's own marks, storing only marks, and never rewrites its flags,
because another process may be marking the same file through a mapping of its
own.

A coverage file whose name has no `${UNIQUE_ID}` therefore accumulates the
coverage of every run of the image that uses the same path, until something
deletes it. Two processes running the same image with the same path share one
file and both mark it.

Any other file at the path is replaced. On Linux the old file is unlinked first,
so a process still marking it through a mapping keeps its mapping intact. The
process that was marking the old file carries on marking it, but the file is no
longer in the directory, so its later marks are lost to anything that reads the
directory. On Windows a file that any process has mapped cannot be truncated,
so the export raises an ensure and skips that image rather than disturb the
other process (see [Failures](#failures)).

## Getting the data out

The exporter creates the image's coverage file and backs the image's flags with
a shared mapping of it. An external agent then reads the file at any time with
the process doing no work at all, and the record survives a crash. There is no
background thread and nothing is copied periodically. The file is closed as soon
as it is mapped, so a process with hundreds of modules holds hundreds of
mappings rather than hundreds of open descriptors.

A coverage file can be copied at any time while the process runs, and the copy
is always a valid coverage file. Its header never changes after the export, and
a flag only ever goes from `0xFF` to `0x00`, so a copy can only lack marks made
while it was being taken. The file must not be deleted while the process is
alive, because marks made through a mapping of a deleted file are lost. Nor must
it be truncated, because on Linux the next mark through the mapping then raises
`SIGBUS`, which crashes the process.

The mapping goes wherever the system puts it, and the instrumentation reaches it
through the image's bias, a displacement the exporter publishes once and every
mark in the image adds to its flag's address. It costs a load and an add per
mark, and in exchange the whole array is backed on every platform with nothing
left to copy out. compiler-rt reaches the profiling counters the same way on ELF
and COFF, through `__llvm_profile_counter_bias` and the compiler's
`-runtime-counter-relocation`.

The exporter writes the flags as they stand into the file, then the header, and
only then maps the file. A freshly sized file reads as zeros, which would mean
every function had run, so writing the header last means a reader that arrives
early sees no magic and refuses the file instead. The exporter then publishes the
bias, and folds in anything that arrived on the flags in between, which is what a
thread holding a stale bias would have written. A mark that lands in the
microseconds after that is lost, and the function that lost it marks again the
next time it runs.

## Failures

Coverage is collected from production servers, so no failure to record it stops
the process. Every kind of failure that loses coverage raises an ensure, which
the crash reporter records and alerts on, and the process carries on without
that image's coverage. Each kind is reported the first time it happens in a
process, as every ensure is, so a second image that fails the same way loses
its coverage without a report of its own. The exporter only runs once
`autortfm_initialize` has bound the runtime's ensure callback, so these are
always reported. They are:

- a coverage file that cannot be created, replaced, sized or written, in
  which case an image exported again in a forked child goes on marking the
  file it shares with its parent,
- an image with no linker build id (see [The coverage file](#the-coverage-file)),
- a coverage file that cannot be mapped, in which case a fresh file holds the
  image's coverage as it stood when exported, a file that was kept is left as
  it was, and the image records no further coverage,
- a setting that is set but too long to use, which leaves the files where
  nobody collects them, or without a run kind,
- a coverage file path that is longer than 1023 characters once its
  substitutions are expanded, in which case the image writes no file at all,
  because the path cut short could lose the part that names the image and
  replace another image's file,
- an image whose registration record has a layout this runtime cannot read,
  or whose sentinel does not lie among its flags. Registration can run before
  `autortfm_initialize`, so such an image is counted, and the next export
  reports it.

No failure leaves a file that misreads. A file whose flags or header could not
be written is never mapped, because on a full disk its blocks may never have
been allocated and the first mark through the mapping would raise `SIGBUS`. It
is deleted instead, because a file that is not there cannot be misread. If the
delete fails, the ordering still protects the file. When the flags could not be
written the header never was, so the file has no magic and is refused. When
the header was only partly written, the flags before it are complete, so the
file can lack labels, or carry a garbled build id that pairs it with no index,
but it never misstates which functions ran. A file written as its image
unregisters may be written at exit, where nothing may report, so a failure
there is silent, and the same ordering applies to it.

Once the bias is published the array itself is unreachable, so Linux hands its
pages back with `madvise`, the way compiler-rt's `lprofReleaseMemoryPagesToOS`
does, which returns about 4 MB per process on the server build. Windows cannot,
because an image's pages cannot be released independently of the image. A page
that no mark reached before the export stays clean from that point and so costs
address space rather than memory. A page that was marked before the export is a
private copy-on-write copy of the image's page, and it keeps costing memory for
as long as the image stays loaded.

No locking is needed on the marking path. The array only ever moves from `0xFF`
to `0x00`, so replaying a mark is safe at any time and in any order, and a
coverage file that races with a mark either sees it or does not need to. The
image list is guarded by a mutex, which registration, unregistration and
exporting take and marking never does.

## Configuration

| Environment variable | Effect |
|---|---|
| `AUTORTFM_COVERAGE_DIR` | Directory to write the coverage files into. Defaults to the working directory, which for an Unreal program is wherever start-up left it rather than where it was launched from. |
| `AUTORTFM_COVERAGE_FILE` | Name of each image's coverage file within that directory. Defaults to `${TARGET_NAME}/${IMAGE_NAME}.rtfmcovdat`. An absolute path is taken as it stands and the directory above is not used. |
| `AUTORTFM_COVERAGE_RUN_KIND` | The run kind written into every coverage file's header, such as `production` for a live or development server, `internal` for an internal server or a playtest, and `test` for an automated test. `rtfmcov` reads any run kind of lowercase letters, digits, `-` and `_`, and refuse any other. Left empty when unset, or when the value is longer than 31 characters. |
| `AUTORTFM_COVERAGE_DISABLE` | Set to anything to skip the exporter entirely. The flags are still present and still marked, and nothing is written. |

They are read once, when the runtime is initialized. Setting the directory or
the file leaves the other at its default, so a host can name a directory once
for everything it runs and a program can still be given a name of its own. Any
directory the path names that does not exist yet is created.

`AUTORTFM_COVERAGE_DIR` and `AUTORTFM_COVERAGE_FILE` may both spell four
substitutions, and the default name is made of the first two.

| Substitution | Expands to |
|---|---|
| `${TARGET_NAME}` | The executable's name, without directory or extension. |
| `${IMAGE_NAME}` | The image's name, without directory or extension. A shared library's `.so` and any version after it are dropped too. For the executable this is the same as `${TARGET_NAME}`. |
| `${PROCESS_ID}` | This process's identifier. |
| `${UNIQUE_ID}` | 32 hexadecimal digits that no other export has used, in this process or any other. They are made of the process identifier, the wall-clock time in nanoseconds and a count of the process's exports. Every `${UNIQUE_ID}` in one path expands to the same digits. |

Anything else of that shape is left exactly as it was written, so a mistyped
name shows up in the file listing rather than quietly dropping the part of the
path that was meant to make it unique.

Every image needs a file of its own, so a name that does not spell
`${IMAGE_NAME}` has `-${IMAGE_NAME}` added before its extension for every image
but the executable. A name chosen for a monolithic build therefore still names
the executable's file exactly, and a modular build given the same name cannot
have its modules overwrite one another.

The default gives each program a directory holding one file per image, because
that is what reads well in a listing and a process id means nothing to anyone
once the process has exited. Nothing in the name says which build a file came
from either, because the header inside does.

To give every export a file of its own, spell `${UNIQUE_ID}`:

```
AUTORTFM_COVERAGE_DIR=/var/lib/autortfm-coverage
AUTORTFM_COVERAGE_FILE='${IMAGE_NAME}-${UNIQUE_ID}.rtfmcovdat'
```

Without it, exports of the same image that resolve to the same path share one
file, as [Existing coverage files](#existing-coverage-files) describes.

### Forked processes

A child that a process forks after `autortfm_initialize` exports every image
again, into coverage files of its own, on the way into its first transaction.
Each of the child's files starts from the marks the parent had made when the
child exported it, and from then on the child marks only its own files and the
parent only its own. Only closed code marks, and closed code only runs inside a
transaction, so nothing the child runs is lost by waiting for its first one,
and the fork itself creates no file, which keeps a child that goes on to call
`exec` cheap. The runtime registers handlers with `pthread_atfork` to do this,
and they hold the image list's mutex across the fork, so that a child never
inherits it locked by a thread that does not exist in the child.

A child never reads the configuration again, because it inherits the parent's,
but it expands the path again, so `${PROCESS_ID}` and `${UNIQUE_ID}` name the
child's own files. The host can therefore give every process a directory of its
own, and delete it once that process has exited and the directory has been
copied.

```
AUTORTFM_COVERAGE_DIR='/var/lib/autortfm-coverage/${PROCESS_ID}'
AUTORTFM_COVERAGE_FILE='${IMAGE_NAME}.rtfmcovdat'
```

A path that spells neither resolves in the child to the parent's file, which
the child's export keeps, as [Existing coverage files](#existing-coverage-files)
describes, so the parent and the child mark the same file again. Such a file
follows the rules in [Getting the data out](#getting-the-data-out) until the
last process marking it has exited.

The mapping the child inherited is left in place, as unregistering leaves one,
because a thread may still mark through a bias it loaded before the export. A
mark that lands there reaches the parent's file, which records a function that
really ran, and it reaches the child's file too when the export folds it in.
If the child's export fails, the image goes on marking the parent's file, and
the export raises an ensure (see [Failures](#failures)).

A process brought back from a snapshot of another process's memory is not
forked, so nothing tells the runtime that it is a different process. It calls
`autortfm_coverage_reexport_images`, from `Public/AutoRTFM/CAPI.h`, once it is
running, which makes the same export as a fork does, on the way into the next
transaction. A dedicated server restored from a snapshot of its parent process runs
the engine's ordinary child code without forking, through
`FUnixPlatformProcess::WaitAndFork` with `-WaitAndForkSkipFork`, and that path
makes the call.

### A parent that only forks

A process that only forks the processes that do the work can write no coverage
files of its own, by setting `bDeferExportUntilFork` in the
`autortfm_coverage_options` it passes to `autortfm_initialize`, from
`Public/AutoRTFM/CAPI.h`. Such a process exports
nothing and writes nothing, even as an image unregisters, so every one of its
marks lands on the image's own flags, as a mark made before an export does.
Each child inherits those flags, and its first transaction exports every image
into files of its own that start from them. The parent's marks therefore reach
every child it forks later, and only the marks it makes after its last fork are
lost. A call to `autortfm_coverage_reexport_images` ends the deferral, which is
how a process restored from a snapshot of such a parent, or one that becomes
the worker without forking, writes its coverage.

The engine makes the call in a dedicated server started with `-WaitAndFork`, on
Linux, whose children are the game servers. Without it, the parent's files would
stay in its coverage directory, where nothing collects them, until the host
deletes them. A process that fakes forking never forks, so it exports as usual.

### Collecting a process's coverage files

A program that collects the coverage files of its own process, such as a server
that packs them into an archive at the end of its match and has them uploaded,
uses `Public/AutoRTFM/Coverage.h`. The header exists only when
`AUTORTFM_COVERAGE` is set, which `AutoRTFM.Build.cs` makes a public definition
of every coverage build, so that such code is compiled into no other build.

`AutoRTFM::Coverage::GetProcessDirectory` gives the full path of the directory
that holds every coverage file the process writes and no other process's. That
is `AUTORTFM_COVERAGE_DIR` with its substitutions expanded and, when it is
relative, joined to the working directory, which is what the runtime's own
relative paths are resolved against. Only a directory that spells
`${PROCESS_ID}` belongs to one process, and one that spells `${IMAGE_NAME}` or
`${UNIQUE_ID}` names more than one directory, so for any other directory, and
when `AUTORTFM_COVERAGE_FILE` is absolute, it returns false. The program must
then leave the files alone, because they may belong to other processes too.

The directory can hold files that are not complete coverage files, such as a
file the runtime is still exporting, which has no header yet. Every file in it
is a candidate whatever its name, because `AUTORTFM_COVERAGE_FILE` chooses the
names, and `AutoRTFM::Coverage::IsCompleteFile` says whether a copy of one is a
complete coverage file of the format this runtime writes. The process's own
mappings keep its files open for writing, so on Windows a copy must be read
with write access shared.
`AutoRTFM::Coverage::GetRunKind` gives the run kind the runtime writes into
every coverage file of the process, which is empty when none was set.

A copy taken while the process runs lacks only the marks the process makes
afterwards, as [Getting the data out](#getting-the-data-out) describes. Deleting
the directory loses those marks, so a program deletes it only once it has no
further use for the process's coverage.

## The coverage file

The file starts with `FFileHeader` from `Private/Coverage.h`. The bitmap starts
at `BitmapFileOffset`, because the runtime maps the file from there. That is the
first page boundary after the header on Linux, and the first multiple of the
allocation granularity (64 KiB) on Windows, because a view of a file can only
start at such an offset. The bitmap holds one flag per instrumented function in
the image, and `FlagCount` says how many there are.

`FlagEncoding` says how each flag is stored. The runtime always writes
`EFlagEncoding::Bytes`, one byte per flag, where `0x00` means the function ran
in closed context and `0xFF` means it did not. A byte store needs no
read-modify-write, so threads marking neighbouring functions never race.
`EFlagEncoding::Bits` stores one bit per flag, clear when the function ran and
set when it did not, and is what `rtfmcov` writes. The bitmap is read a
byte at a time in file order, never as wider words, so byte order does not
arise. Within a byte, bit 0 is the least significant bit, so flag N is
`(Bitmap[N / 8] >> (N % 8)) & 1`, and the first flag is the lowest bit of the
first byte. Bits past the last flag are written as zero and ignored. A packed
coverage file is never mapped, so its bitmap follows the header directly.
Everything that reads a coverage file reads both.

A flag's position is its identity. The function it belongs to is whichever
`__RTFM.$covered.` symbol sits at that offset into the coverage section of the
image that produced the coverage file, which is what the coverage index records
once at build time and `rtfmcov` reads back.

One flag of every image belongs to no function. The compiler gives each image a
sentinel flag, `__RTFM.$coverage_sentinel`, which nothing ever marks, so a
coverage file in which it is set cannot have come from a real run, and every
reader refuses such a file. The sentinel's place among the flags is whatever the
linker gives it, so the registration record carries its address, and
`SentinelFlag` holds its position, which is its byte offset from the image's
first flag. Recording the position in the header is what lets a reader check a
coverage file on its own, without the image or its coverage index. A reader
that pairs the file with a coverage index also checks that the two give the
sentinel the same position, because the index takes it from the linked image.

The header identifies the image, the build and the run, and carries a handful
of labels. `LinkerBuildId` identifies the image, because it is the only field
that distinguishes one link of one image from another, and everything that pairs
a coverage file with an index or with another coverage file checks it. The build
version and target identify the build, and `RunKind` says what kind of run
produced the coverage, such as production, an internal server or an automated
test. `rtfmcov` merges coverage files only when all of these match, so the
coverage of each run kind is kept apart from the others' and they can be
compared. The changelist, build URL and image
name are labels, so that a coverage file can be described to a person
without its build having to be looked up elsewhere. The remaining fields
describe the layout, and nothing else is carried, because nothing else is used.

Unlike the rest of the header, the run kind is not compiled in. It comes from
`AUTORTFM_COVERAGE_RUN_KIND` when the process starts, because the same binary can
run on a live server, on an internal server and in an automated test.

Every flag has to be nameable for the report to be worth acting on, since a flag
that is set records a function that ran. The compiler gives every flag debug info
so that a PE build names the internal-linkage ones too, and `rtfmcov` refuses to
report against a link that cannot name them all rather than dropping the ones
it cannot. See `Engine/Source/Programs/EpicClang/Docs/AutoRTFM.md` for why COFF
needs that and ELF does not.

Nothing in the header says where that section is, because the image already
does and the reader needs the right image regardless. `rtfmcov` takes the
section address from the image, one byte in on PE where the opening bracket sits.
Recording it instead would mean deriving a link-time address at runtime, which
Windows cannot do: the loader rewrites `OptionalHeader.ImageBase` in the mapped
image to wherever it loaded the image, so the preferred base is simply not there
to read.

That also means a coverage file is only meaningful against the exact link it
came from, which is what `LinkerBuildId` is for. `BuildVersion` cannot do the
job, because a rebuild, a second architecture and a different configuration of
one changelist all share it, and every module of one build shares it too.

An image with no linker build id therefore writes no coverage file, rather than
one that could be paired with the wrong index or merged with another image's
coverage, and its export raises an ensure (see [Failures](#failures)). On ELF
the id is the `.note.gnu.build-id` note, which the runtime looks for in every
`PT_NOTE` segment, because the linker gives notes of different alignment
segments of their own. On PE it is the GUID and age of the CodeView record in
the debug directory, which an image linked without debug information lacks.
Only a PDB 7.0 (`RSDS`) record that is loaded with the image is accepted,
because no other carries a GUID.

The header layout is a file format shared with `rtfmcov`, so field order, sizes
and offsets have to change together with `rtfmcov`'s reader, and
`FormatVersion` bumped. Both sides assert their own size against 4096 so a
mismatch fails loudly rather than silently misparsing. The registration record
is a layout shared with the compiler in the same way, and carries a version of
its own that the runtime checks before reading anything else.

## Reading a coverage file

`rtfmcov report` resolves coverage files to function names and source
locations, using the `.rtfmcovidx` coverage index that UnrealBuildTool writes
for each image of a target built with `bAutoRTFMCoverage`. UnrealBuildTool packs
a target's coverage indexes into one `.rtfmcovidx.tar` index archive beside the
target's main executable, and `--index-dir` can name that archive.
