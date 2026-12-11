// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Coverage.h"

#include "BuildMacros.h"

#if AUTORTFM_COVERAGE

#if !AUTORTFM_PLATFORM_WINDOWS && !AUTORTFM_PLATFORM_LINUX
#error AutoRTFM coverage supports Windows and Linux only. Add Private/<Platform>/CoveragePlatform.cpp to support another.
#endif

#include "CoveragePlatform.h"
#include "Utils.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

#ifndef AUTORTFM_COVERAGE_TARGET_ID
#define AUTORTFM_COVERAGE_TARGET_ID ""
#endif

namespace AutoRTFM::Coverage
{

std::atomic<bool> GHasPendingImages = false;

namespace
{

// Where an image is in its life, held in autortfm_coverage_image::State.
enum EImageState : uint32_t
{
	// Not in the list. This is what the compiler initializes the record to, and
	// what unregistering returns it to.
	Unregistered = 0,

	// In the list and waiting to be exported. An image that was exported, and that
	// this process must export again into a file of its own, is pending too, and
	// keeps its previous View until the new one replaces it.
	Pending,

	// In the list, with a coverage file written. View is the mapping that backs
	// the flags, or null when the platform could make none, in which case the
	// image's later marks stay in its own array and never reach the file.
	Exported,

	// In the list, and deliberately not exported, because coverage is disabled,
	// the image has no flags or no linker build id, its file's path is too long,
	// or its file could not be created.
	Skipped,
};

// How long each of the strings the exporter composes may be. A path is made of
// a directory and a name, so those two are sized to fit one between them.
constexpr size_t PathCapacity = 1024;
constexpr size_t DirectoryCapacity = PathCapacity - NameCapacity;

// Room for a process id in decimal, which is the longest thing a substitution
// expands to that is not itself a name.
constexpr size_t NumberCapacity = 32;

// The substitutions a coverage path may spell. The executable name and the image
// name are what the default path is made of. The process id gives each process
// files of its own, and the unique id names a file that no other export, in
// this process or any other, has named.
constexpr char TargetNameToken[] = "${TARGET_NAME}";
constexpr char ImageNameToken[] = "${IMAGE_NAME}";
constexpr char ProcessIdToken[] = "${PROCESS_ID}";
constexpr char UniqueIdToken[] = "${UNIQUE_ID}";

// How many paths this process has expanded, which tells apart the unique ids of
// exports made within one tick of the wall clock. Guarded by GMutex, which every
// expansion runs under.
uint32_t GExpansionCount = 0;

// The default coverage file name, within AUTORTFM_COVERAGE_DIR. One directory
// per program keeps a modular build's hundreds of files together.
constexpr char DefaultFileName[] = "${TARGET_NAME}/${IMAGE_NAME}.rtfmcovdat";

// Every registered image, whatever its state. Images register from their own
// constructors, which the loader serializes, but exporting runs on whichever
// thread next enters a transaction, so both go through the mutex. std::mutex is
// constant-initialized, so it is usable from an image constructor that runs
// before any of this module's own dynamic initialization.
std::mutex GMutex;
autortfm_coverage_image* GImages = nullptr;

// How many images registered with a record this runtime cannot read. They record
// no coverage, and registration may run before the runtime can report anything,
// so they are counted here and reported by the next export. Guarded by GMutex.
uint32_t GRejectedImages = 0;
uint32_t GReportedRejectedImages = 0;

// Set by Initialize, after which a newly registered image is exported on the
// next ProcessPendingImages rather than waiting for Initialize.
bool GInitialized = false;

// Set by Initialize from autortfm_coverage_options::bDeferExportUntilFork, and
// cleared in a forked child and by autortfm_coverage_reexport_images. While it
// is set nothing is exported or written, and marks land on the images' own flag
// arrays, which a forked child inherits. Guarded by GMutex.
bool GExportDeferred = false;

// The configuration, read from the environment once by Initialize.
bool GDisabled = false;
char GDirectory[DirectoryCapacity] = {};
char GFileTemplate[PathCapacity] = {};
char GRunKind[sizeof(FFileHeader::RunKind)] = {};

// The build labels, copied from autortfm_coverage_options::BuildInfo by
// Initialize.
int32_t GChangelist = 0;
char GBuildVersion[sizeof(FFileHeader::BuildVersion)] = {};
char GBuildURL[sizeof(FFileHeader::BuildURL)] = {};

AUTORTFM_DISABLE void CopyString(char* Destination, size_t Capacity, const char* Source)
{
	if (Capacity == 0)
	{
		return;
	}

	std::memset(Destination, 0, Capacity);

	if (!Source)
	{
		return;
	}

	const size_t Length = std::strlen(Source);
	std::memcpy(Destination, Source, Length < Capacity - 1 ? Length : Capacity - 1);
}

// Copies a UTF-8 label into Destination, cutting it short at a whole character
// so that it fits with its terminator, which is how rtfmcov writes the same
// labels into the coverage index.
AUTORTFM_DISABLE void CopyLabel(char* Destination, size_t Capacity, const char* Source)
{
	CopyString(Destination, Capacity, Source);
	if (Capacity == 0 || !Source)
	{
		return;
	}

	const size_t Length = std::strlen(Destination);
	if (Source[Length] == '\0')
	{
		return;
	}

	// The label was cut short. Find the lead byte of its last character, and drop
	// that character if not all of its bytes fit.
	size_t Lead = Length;
	while (Lead > 0 && (static_cast<unsigned char>(Destination[Lead - 1]) & 0xC0) == 0x80)
	{
		--Lead;
	}
	if (Lead == 0)
	{
		return;
	}
	--Lead;

	const unsigned char LeadByte = static_cast<unsigned char>(Destination[Lead]);
	const size_t CharacterLength = LeadByte >= 0xF0 ? 4 : LeadByte >= 0xE0 ? 3 : LeadByte >= 0xC0 ? 2 : 1;
	if (Length - Lead < CharacterLength)
	{
		std::memset(Destination + Lead, 0, Length - Lead);
	}
}

// Whether Path names a place on its own, rather than one to be reached from
// somewhere else. A leading separator answers for both platforms, and a drive
// letter answers for the one that has them.
AUTORTFM_DISABLE bool IsAbsolute(const char* Path)
{
	if (Path[0] == '/' || Path[0] == '\\')
	{
		return true;
	}

	const bool bLetter = (Path[0] >= 'A' && Path[0] <= 'Z') || (Path[0] >= 'a' && Path[0] <= 'z');
	return bLetter && Path[1] == ':' && (Path[2] == '/' || Path[2] == '\\');
}

AUTORTFM_DISABLE bool IsSeparator(char C)
{
	return C == '/' || C == '\\';
}

// Appends Text to Out, which has room for Capacity characters counting its
// terminator, and returns how long Out would be had everything fitted, the way
// snprintf does. Everything that does not fit is dropped, so a path too long to
// spell is cut short rather than running off the end of the buffer, and the
// length returned is what tells the caller that it was.
AUTORTFM_DISABLE size_t Append(char* Out, size_t Capacity, size_t Written, const char* Text, size_t Length)
{
	const size_t Held = Written < Capacity - 1 ? Written : Capacity - 1;
	const size_t Room = Capacity - 1 - Held;
	const size_t Copied = Length < Room ? Length : Room;

	std::memcpy(Out + Held, Text, Copied);
	Out[Held + Copied] = '\0';
	return Written + Length;
}

// Expands the substitutions above, copying Template into Out. Returns false when
// the expanded path does not fit, in which case Out holds as much of it as does.
//
// A token this does not know is copied through exactly as it was written. The
// path is something its author composed on purpose, and a name they can see in
// the output of `ls` is easier to correct than one silently emptied of the part
// that was meant to make it unique.
AUTORTFM_DISABLE bool ExpandPath(const char* Template, const char* ImageName, char* Out, size_t Capacity)
{
	if (Capacity == 0)
	{
		return false;
	}

	char Name[NameCapacity] = {};
	if (!GetExecutableName(Name, sizeof(Name)))
	{
		// Nothing here can name the program, and a file that says so is easier to
		// account for than one that is silently not written at all.
		CopyString(Name, sizeof(Name), "autortfm");
	}

	char Process[NumberCapacity] = {};
	std::snprintf(Process, sizeof(Process), "%llu",
		static_cast<unsigned long long>(GetProcessId()));

	// No two live processes share an id, a reused id comes back at a later time,
	// and the count separates exports made within one tick, so together they
	// name a file nothing else has. Every ${UNIQUE_ID} in one path is the same.
	char Unique[NumberCapacity + 1] = {};
	std::snprintf(Unique, sizeof(Unique), "%08x%016llx%08x",
		static_cast<unsigned>(GetProcessId()),
		static_cast<unsigned long long>(GetWallClockNanoseconds()),
		static_cast<unsigned>(GExpansionCount++));

	Out[0] = '\0';

	size_t Written = 0;
	for (const char* Cursor = Template; *Cursor != '\0';)
	{
		if (Cursor[0] != '$' || Cursor[1] != '{')
		{
			Written = Append(Out, Capacity, Written, Cursor, 1);
			++Cursor;
			continue;
		}

		if (std::strncmp(Cursor, TargetNameToken, sizeof(TargetNameToken) - 1) == 0)
		{
			Written = Append(Out, Capacity, Written, Name, std::strlen(Name));
			Cursor += sizeof(TargetNameToken) - 1;
			continue;
		}

		if (std::strncmp(Cursor, ImageNameToken, sizeof(ImageNameToken) - 1) == 0)
		{
			Written = Append(Out, Capacity, Written, ImageName, std::strlen(ImageName));
			Cursor += sizeof(ImageNameToken) - 1;
			continue;
		}

		if (std::strncmp(Cursor, ProcessIdToken, sizeof(ProcessIdToken) - 1) == 0)
		{
			Written = Append(Out, Capacity, Written, Process, std::strlen(Process));
			Cursor += sizeof(ProcessIdToken) - 1;
			continue;
		}

		if (std::strncmp(Cursor, UniqueIdToken, sizeof(UniqueIdToken) - 1) == 0)
		{
			Written = Append(Out, Capacity, Written, Unique, std::strlen(Unique));
			Cursor += sizeof(UniqueIdToken) - 1;
			continue;
		}

		Written = Append(Out, Capacity, Written, Cursor, 2);
		Cursor += 2;
	}

	return Written < Capacity;
}

// Reads AUTORTFM_COVERAGE_DISABLE, AUTORTFM_COVERAGE_DIR,
// AUTORTFM_COVERAGE_FILE and AUTORTFM_COVERAGE_RUN_KIND. Naming the directory or
// the file leaves the other at its default, so a host can set the directory once
// for everything it runs and a program can still be given a name of its own.
AUTORTFM_DISABLE void ReadConfiguration()
{
	GDisabled = HasEnvironmentVariable("AUTORTFM_COVERAGE_DISABLE");

	// A setting that is set but too long to use is ignored, which puts the
	// coverage files somewhere nobody collects them from, or leaves them without
	// the run kind that collection requires, so each is an ensure. This runs from
	// Initialize, once the runtime's ensure callback is bound.
	const bool bDirectory = GetEnvironmentValue("AUTORTFM_COVERAGE_DIR", GDirectory, sizeof(GDirectory));
	const bool bFile = GetEnvironmentValue("AUTORTFM_COVERAGE_FILE", GFileTemplate, sizeof(GFileTemplate));
	const bool bRunKind = GetEnvironmentValue("AUTORTFM_COVERAGE_RUN_KIND", GRunKind, sizeof(GRunKind));
	AUTORTFM_ENSURE_MSG(bDirectory || !HasEnvironmentVariable("AUTORTFM_COVERAGE_DIR"),
		"AUTORTFM_COVERAGE_DIR is longer than %zu characters, so it is ignored", sizeof(GDirectory) - 1);
	AUTORTFM_ENSURE_MSG(bFile || !HasEnvironmentVariable("AUTORTFM_COVERAGE_FILE"),
		"AUTORTFM_COVERAGE_FILE is longer than %zu characters, so it is ignored", sizeof(GFileTemplate) - 1);
	AUTORTFM_ENSURE_MSG(bRunKind || !HasEnvironmentVariable("AUTORTFM_COVERAGE_RUN_KIND"),
		"AUTORTFM_COVERAGE_RUN_KIND is longer than %zu characters, so no run kind is recorded", sizeof(GRunKind) - 1);

	if (!bFile)
	{
		CopyString(GFileTemplate, sizeof(GFileTemplate), DefaultFileName);
	}

	// A run kind too long to record is left out rather than cut short, because
	// what is left of it could be another run kind's name.
	if (!bRunKind)
	{
		GRunKind[0] = '\0';
	}
}

// Works out where an image's coverage file goes.
//
// A name that is already absolute is taken as it stands, the way joining a path
// anywhere else works, so a caller who wants to say exactly where a file goes
// can, whatever the directory around it says.
//
// Every image needs a file of its own, so a name that does not mention
// ${IMAGE_NAME} has it added before the extension for every image but the
// executable's. A name written for a monolithic build therefore still names the
// executable's file exactly, and a modular build given the same name cannot have
// its modules overwrite one another.
//
// The whole path then goes through ExpandPath, so the substitutions mean the
// same thing wherever they are written, including in the directory.
//
// Returns false when the path does not fit in Out, in which case Out holds as
// much of it as does. A path cut short can lose the part that names the image,
// and then two images would share one file, so such a path must not be used.
// The template is given room for the longest directory and name together, so
// cutting short only ever happens here at the end, where it is detected.
AUTORTFM_DISABLE bool ResolvePath(const FImageInfo& Info, char* Out, size_t Capacity)
{
	// Both platforms accept a forward slash, and one is only wanted where there
	// is a directory that does not already end in a separator.
	const char* const Directory = IsAbsolute(GFileTemplate) ? "" : GDirectory;
	const size_t DirectoryLength = std::strlen(Directory);
	const bool bSeparator = DirectoryLength > 0 && !IsSeparator(Directory[DirectoryLength - 1]);

	char Template[DirectoryCapacity + 1 + PathCapacity] = {};
	std::snprintf(Template, sizeof(Template), "%s%s%s", Directory, bSeparator ? "/" : "", GFileTemplate);

	if (!Info.bIsMainImage && !std::strstr(Template, ImageNameToken))
	{
		const char* Leaf = Template;
		for (const char* Cursor = Template; *Cursor != '\0'; ++Cursor)
		{
			if (IsSeparator(*Cursor))
			{
				Leaf = Cursor + 1;
			}
		}

		const char* const Dot = std::strrchr(Leaf, '.');
		const size_t Stem = Dot ? static_cast<size_t>(Dot - Template) : std::strlen(Template);

		char Spliced[sizeof(Template) + sizeof(ImageNameToken)] = {};
		std::snprintf(Spliced, sizeof(Spliced), "%.*s-%s%s",
			static_cast<int>(Stem), Template, ImageNameToken, Template + Stem);
		return ExpandPath(Spliced, Info.Name, Out, Capacity);
	}

	return ExpandPath(Template, Info.Name, Out, Capacity);
}

// Creates every directory above Path that does not exist yet, so that a default
// path with a directory per program works without anyone making it first.
AUTORTFM_DISABLE void MakeParentDirectories(const char* Path)
{
	char Prefix[PathCapacity] = {};
	CopyString(Prefix, sizeof(Prefix), Path);

	// The first character is skipped so that the root of an absolute path is not
	// itself made, and a drive letter's colon is never followed by a separator
	// this loop would stop at before the root.
	for (char* Cursor = Prefix + 1; *Cursor != '\0'; ++Cursor)
	{
		if (!IsSeparator(*Cursor) || Cursor[-1] == ':')
		{
			continue;
		}

		const char Separator = *Cursor;
		*Cursor = '\0';
		MakeDirectory(Prefix);
		*Cursor = Separator;
	}
}

AUTORTFM_DISABLE uint64_t Size(const autortfm_coverage_image& Image)
{
	return (Image.Start && Image.Stop > Image.Start) ? static_cast<uint64_t>(Image.Stop - Image.Start) : 0;
}

AUTORTFM_DISABLE void FillHeader(FFileHeader& Header, const autortfm_coverage_image& Image, const FImageInfo& Info, uint64_t FlagCount, uint64_t BitmapFileOffset)
{
	std::memcpy(Header.Magic, FileMagic, sizeof(Header.Magic));
	Header.FormatVersion = FormatVersion;
	Header.FlagEncoding = static_cast<uint32_t>(EFlagEncoding::Bytes);
	Header.FlagCount = FlagCount;
	Header.BitmapFileOffset = BitmapFileOffset;

	static_assert(sizeof(Header.LinkerBuildId) == sizeof(Info.BuildId));
	Header.LinkerBuildIdSize = Info.BuildIdSize;
	std::memcpy(Header.LinkerBuildId, Info.BuildId, sizeof(Header.LinkerBuildId));

	Header.Changelist = GChangelist;
	CopyString(Header.BuildVersion, sizeof(Header.BuildVersion), GBuildVersion);
	CopyString(Header.TargetId, sizeof(Header.TargetId), AUTORTFM_COVERAGE_TARGET_ID);
	CopyString(Header.BuildURL, sizeof(Header.BuildURL), GBuildURL);
	CopyString(Header.ImageName, sizeof(Header.ImageName), Info.Name);
	CopyString(Header.RunKind, sizeof(Header.RunKind), GRunKind);
	Header.SentinelFlag = static_cast<uint64_t>(Image.Sentinel - Image.Start);
}

// Describes the image a record belongs to. The record lives in its own image,
// which is what lets the platform find that image from the record's address.
AUTORTFM_DISABLE FImageInfo DescribeImage(const autortfm_coverage_image& Image)
{
	FImageInfo Info;
	if (!GetImageInfo(&Image, Info) || Info.Name[0] == '\0')
	{
		// Nothing can name the image, so its file is named after where its record
		// sits, which at least keeps it apart from every other image's.
		std::snprintf(Info.Name, sizeof(Info.Name), "image-%llx",
			static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(&Image)));
	}
	return Info;
}

// Copies every mark in Flags into View. Only marks are stored, never an unmarked
// flag, so a mark another process has made in a shared View is never undone.
// Coverage only moves from 0xFF to 0x00, so replaying a mark is safe at any time.
AUTORTFM_DISABLE void FoldMarks(uint8_t* View, const uint8_t* Flags, uint64_t Bytes)
{
	for (uint64_t Index = 0; Index < Bytes; ++Index)
	{
		if (Flags[Index] != 0xFF)
		{
			View[Index] = Flags[Index];
		}
	}
}

// Where an image's marks are now. That is the mapping of its coverage file once
// it has one, and the image's own flag array until then.
AUTORTFM_DISABLE const uint8_t* CurrentFlags(const autortfm_coverage_image& Image)
{
	return Image.View ? Image.View : Image.Start;
}

// Points an image's marks at View, a mapping of its coverage file, and folds in
// the marks held wherever they landed before, which is the image's array or,
// when the image is exported again, its previous mapping.
AUTORTFM_DISABLE void PublishView(autortfm_coverage_image& Image, uint8_t* View)
{
	const uint64_t Bytes = Size(Image);
	uint8_t* const Previous = Image.View;

	// Every mark lands in the mapping from here on. The bias is read with a plain
	// load, so publishing it is a release store against a racing plain read,
	// exactly as compiler-rt does for __llvm_profile_counter_bias.
	__atomic_store_n(Image.Bias, static_cast<int64_t>(View - Image.Start), __ATOMIC_RELEASE);

	// The array or the previous mapping holds every mark made before the bias was
	// published, including those of a thread that read the bias before the store
	// above. A mark that lands after this fold is lost, and the function that lost
	// it marks again the next time it runs.
	FoldMarks(View, Previous ? Previous : Image.Start, Bytes);

	if (!Previous)
	{
		// Nothing reads the array from here on, so its memory goes back.
		ReleaseBitmapPages(Image.Start, Bytes);
	}

	// A previous mapping is deliberately left in place, for the same reason that
	// unregistering leaves one, because a thread may still mark through a bias it
	// has already loaded.
	Image.View = View;
}

// Brings an image's coverage file up to date with the flag array, and when bMap
// is set maps the file over the flags, so that every later mark goes to the
// file. Returns false when the file could not be created, prepared or written.
// A matching file that cannot be mapped is left as it was, which loses the
// image's marks but never adds a false one.
//
// A file already at the path is carried on with when its header is identical,
// byte for byte, to the one this image would write, and its size matches. Such
// a file was written by this same image in a run of the same kind, whether by an
// earlier load in this process or by another process, so every mark it holds
// records a function that really ran, and keeping them only adds true coverage.
// Its flags are never rewritten, because another process may be marking it
// through a mapping of its own, and the image's marks are folded in instead.
// Any other file at the path is replaced.
AUTORTFM_DISABLE bool WriteImage(autortfm_coverage_image& Image, const FImageInfo& Info, bool bMap, const char* Path)
{
	const uint64_t Bytes = Size(Image);

	// A mapping can only start at a page aligned file offset, which is the only
	// constraint on where the bitmap goes.
	const uint64_t BitmapFileOffset = AlignUp(sizeof(FFileHeader), GetPageSize());
	const uint64_t FileSize = BitmapFileOffset + Bytes;

	MakeParentDirectories(Path);

	FFile File;
	if (!OpenFile(Path, File))
	{
		return false;
	}

	FFileHeader Header{};
	FillHeader(Header, Image, Info, Bytes, BitmapFileOffset);

	FFileHeader Existing{};
	const uint64_t ExistingSize = GetFileSize(File);
	if (ExistingSize == FileSize && ReadAt(File, 0, &Existing, sizeof(Existing)) &&
		std::memcmp(&Existing, &Header, sizeof(Header)) == 0)
	{
		uint8_t* const View = PrepareFile(File, FileSize) ? MapView(File, BitmapFileOffset, Bytes) : nullptr;
		if (View && bMap)
		{
			PublishView(Image, View);
		}
		else if (View)
		{
			// A file that is not mapped for the image's own marks is mapped just long
			// enough to fold them in, because writing the flags would undo marks
			// another process has made since they were read.
			FoldMarks(View, CurrentFlags(Image), Bytes);
			FlushView(View, Bytes);
			UnmapView(View, Bytes);
		}

		CloseFile(File);
		return true;
	}

	if (ExistingSize != 0 && !RecreateFile(Path, File))
	{
		return false;
	}

	if (!PrepareFile(File, FileSize))
	{
		CloseFile(File);
		return false;
	}

	// A freshly sized file reads as zeros, and a zero flag means covered, so the
	// flags go in before the header does. A reader that gets there first sees no
	// magic and refuses the file, rather than reading every function as run.
	//
	// The image's own code may have run closed before it was exported, which is
	// certain for a module loaded after Initialize, so the file starts from the
	// flags as they stand rather than from an unmarked array. An image exported
	// again after a fork starts from its previous mapping, which is where its
	// marks have been landing.
	bool bWritten = WriteAt(File, BitmapFileOffset, CurrentFlags(Image), Bytes);
	if (bWritten)
	{
		bWritten = WriteAt(File, 0, &Header, sizeof(Header));
	}

	if (!bWritten)
	{
		// The flags or the header were not all written, so the file may hold
		// zeros, which read as covered, and blocks that were never allocated,
		// which a full disk cannot back. It is never mapped, because the first mark
		// through such a mapping could raise SIGBUS. It is deleted instead, because
		// a file that is not there cannot be misread. The file is closed first,
		// since Windows cannot delete a file that is still open. If the delete
		// fails, the ordering still protects the file. Without its flags the file
		// has no header, and a header that is only partly written follows complete
		// flags, so the file can lose its labels or garble its build id, but never
		// misstates which functions ran.
		CloseFile(File);
		RemoveFile(Path);
		return false;
	}

	uint8_t* const View = bMap ? MapView(File, BitmapFileOffset, Bytes) : nullptr;
	if (View)
	{
		PublishView(Image, View);
	}

	CloseFile(File);
	return true;
}

// Exports one pending image. Must be called with GMutex held.
//
// An image exported again, after a fork or by autortfm_coverage_reexport_images,
// already has a mapping of the file it marked before, which a forked child
// shares with its parent. When this export fails, the image carries on marking
// that file, which still records only functions that really ran, so the image
// stays exported rather than skipped.
AUTORTFM_DISABLE void ExportLocked(autortfm_coverage_image& Image, char* PathOut, size_t PathCapacityOut)
{
	uint8_t* const Previous = Image.View;
	const EImageState Failed = Previous ? Exported : Skipped;
	const char* const Consequence = Previous ? "its marks go on to the file it marked before" : "it records no coverage";

	if (GDisabled || Size(Image) == 0)
	{
		Image.State = Skipped;
		return;
	}

	const FImageInfo Info = DescribeImage(Image);

	// Every failure below loses coverage, so each is an ensure, which the crash
	// reporter records and alerts on, while the process carries on without that
	// image's coverage. Exporting only happens once Initialize has bound the
	// runtime's log and ensure callbacks.
	//
	// Every reader keys a coverage file on its linker build id, because a flag's
	// meaning belongs to one link of one image. A file without one could be paired
	// with the wrong coverage index, or merged with another image's coverage, so
	// an image that cannot be identified writes no file at all.
	if (Info.BuildIdSize == 0)
	{
		AUTORTFM_ENSURE_MSG(false, "Coverage cannot identify image '%s', which has no linker build id, so %s", Info.Name, Consequence);
		Image.State = Failed;
		return;
	}

	// A path cut short could name another image's file, and writing it would
	// replace that image's live coverage, so the image writes nothing.
	if (!ResolvePath(Info, PathOut, PathCapacityOut))
	{
		AUTORTFM_ENSURE_MSG(false, "Coverage file path for image '%s' is longer than %zu characters, cut short as '%s', so %s", Info.Name, PathCapacityOut - 1, PathOut, Consequence);
		Image.State = Failed;
		return;
	}

	if (!WriteImage(Image, Info, /* bMap */ true, PathOut))
	{
		AUTORTFM_ENSURE_MSG(false, "Coverage file '%s' could not be created or written, so for image '%s' %s", PathOut, Info.Name, Consequence);
		Image.State = Failed;
		return;
	}

	// Without a mapping, a fresh file holds the image's coverage as it stood when
	// exported, and a file that was kept is left as it was. Either way the
	// image's later marks never reach the file. They stay in its own array, or go
	// on to its previous mapping when it had one.
	AUTORTFM_ENSURE_MSG(Image.View && Image.View != Previous,
		"Coverage file '%s' could not be mapped, so image '%s' %s", PathOut, Info.Name,
		Previous ? "goes on marking the file it marked before" : "records no further coverage");
	Image.State = Exported;
}

// Reports any image rejected since the last report. Must be called with GMutex
// held, once Initialize has bound the runtime's ensure callback.
AUTORTFM_DISABLE void ReportRejectedImagesLocked()
{
	AUTORTFM_ENSURE_MSG(GRejectedImages == GReportedRejectedImages,
		"%u image%s registered a coverage record whose layout this runtime cannot read, so %s no coverage",
		GRejectedImages, GRejectedImages == 1 ? "" : "s", GRejectedImages == 1 ? "it records" : "they record");
	GReportedRejectedImages = GRejectedImages;
}

// Exports every pending image. Must be called with GMutex held. Returns how many
// images it exported, and leaves in FirstPath the path of the first whose export
// created a file.
AUTORTFM_DISABLE size_t ExportAllPendingLocked(char* FirstPath, size_t FirstPathCapacity)
{
	size_t Count = 0;
	for (autortfm_coverage_image* Image = GImages; Image; Image = Image->Next)
	{
		if (Image->State != Pending)
		{
			continue;
		}

		char Path[PathCapacity] = {};
		ExportLocked(*Image, Path, sizeof(Path));
		if (Image->State != Exported)
		{
			continue;
		}

		if (FirstPath[0] == '\0')
		{
			CopyString(FirstPath, FirstPathCapacity, Path);
		}
		++Count;
	}
	return Count;
}

// Makes every exported image pending again, so that the next export gives this
// process coverage files of its own, starting from the marks its mappings hold,
// or from the marks on its flag arrays when its exports were deferred. Must be
// called with GMutex held. It creates no file and reports nothing, so that it
// is safe in a child between fork and exec, and the files are made on the way
// into the next transaction. Nothing is lost by waiting, because only closed
// code marks, and closed code only runs inside a transaction.
AUTORTFM_DISABLE void ReexportLocked()
{
	GExportDeferred = false;

	if (!GInitialized || GDisabled)
	{
		return;
	}

	bool bAnyPending = false;
	for (autortfm_coverage_image* Image = GImages; Image; Image = Image->Next)
	{
		if (Image->State == Exported)
		{
			Image->State = Pending;
		}
		bAnyPending |= Image->State == Pending;
	}

	if (bAnyPending)
	{
		GHasPendingImages.store(true, std::memory_order_release);
	}
}

// A child inherits its parent's mappings, so without these the parent and every
// child it forks would mark the same files. The mutex is held across the fork,
// so that the child never inherits it locked by a thread that does not exist in
// the child, and the child gets files of its own on its first transaction.
AUTORTFM_DISABLE void BeforeFork()
{
	GMutex.lock();
}

AUTORTFM_DISABLE void AfterForkInParent()
{
	GMutex.unlock();
}

AUTORTFM_DISABLE void AfterForkInChild()
{
	ReexportLocked();
	GMutex.unlock();
}

}  // anonymous namespace

void Initialize(const autortfm_coverage_options& Options)
{
	std::lock_guard Lock(GMutex);
	if (GInitialized)
	{
		return;
	}

	GChangelist = Options.BuildInfo.Changelist;
	CopyLabel(GBuildVersion, sizeof(GBuildVersion), Options.BuildInfo.BuildVersion);
	CopyLabel(GBuildURL, sizeof(GBuildURL), Options.BuildInfo.BuildURL);
	GExportDeferred = Options.bDeferExportUntilFork;

	ReadConfiguration();
	GInitialized = true;
	InstallForkHandlers(BeforeFork, AfterForkInParent, AfterForkInChild);

	if (GExportDeferred)
	{
		AUTORTFM_LOG("Coverage data is held back until this process forks, and each child writes it");
		return;
	}

	ReportRejectedImagesLocked();

	char FirstPath[PathCapacity] = {};
	if (const size_t Count = ExportAllPendingLocked(FirstPath, sizeof(FirstPath)))
	{
		AUTORTFM_LOG("Coverage data for %zu image%s being written, starting with '%s'",
			Count, Count == 1 ? "" : "s", FirstPath);
	}
}

void ExportPendingImages()
{
	std::lock_guard Lock(GMutex);
	GHasPendingImages.store(false, std::memory_order_relaxed);
	ReportRejectedImagesLocked();

	char FirstPath[PathCapacity] = {};
	ExportAllPendingLocked(FirstPath, sizeof(FirstPath));
}

// Initialize writes the run kind once, before anything can ask for it.
const char* GetRunKind()
{
	return GRunKind;
}

bool GetProcessDirectory(char* Out, size_t Capacity)
{
	if (Capacity == 0)
	{
		return false;
	}
	Out[0] = '\0';

	std::lock_guard Lock(GMutex);

	// The directory belongs to this process alone only when it names the
	// process, and is a single directory only when it names no image and no
	// export. An absolute file name puts every file somewhere else.
	if (!GInitialized || GDisabled || IsAbsolute(GFileTemplate)
		|| !std::strstr(GDirectory, ProcessIdToken)
		|| std::strstr(GDirectory, ImageNameToken)
		|| std::strstr(GDirectory, UniqueIdToken))
	{
		return false;
	}

	char Directory[PathCapacity] = {};
	if (!ExpandPath(GDirectory, "", Directory, sizeof(Directory)))
	{
		return false;
	}

	// Every coverage file is opened by a path made from this directory, so a
	// relative one is resolved against the working directory, as those paths are.
	char Working[PathCapacity] = {};
	if (!IsAbsolute(Directory) && !GetWorkingDirectory(Working, sizeof(Working)))
	{
		return false;
	}

	const size_t WorkingLength = std::strlen(Working);
	const bool bSeparator = WorkingLength > 0 && !IsSeparator(Working[WorkingLength - 1]);
	const int Length = std::snprintf(Out, Capacity, "%s%s%s", Working, bSeparator ? "/" : "", Directory);
	if (Length < 0 || static_cast<size_t>(Length) >= Capacity)
	{
		Out[0] = '\0';
		return false;
	}
	return true;
}

bool IsCompleteFile(const void* Data, size_t Size)
{
	FFileHeader Header;
	if (!Data || Size < sizeof(Header))
	{
		return false;
	}

	// The exporter writes the header last, so a file it is still exporting has
	// no magic yet.
	std::memcpy(&Header, Data, sizeof(Header));
	if (std::memcmp(Header.Magic, FileMagic, sizeof(Header.Magic)) != 0 || Header.FormatVersion != FormatVersion)
	{
		return false;
	}

	uint64_t BitmapSize = 0;
	switch (static_cast<EFlagEncoding>(Header.FlagEncoding))
	{
	case EFlagEncoding::Bytes:
		BitmapSize = Header.FlagCount;
		break;
	case EFlagEncoding::Bits:
		BitmapSize = Header.FlagCount / 8 + (Header.FlagCount % 8 != 0 ? 1 : 0);
		break;
	default:
		return false;
	}

	return Header.BitmapFileOffset >= sizeof(Header)
		&& Header.BitmapFileOffset <= Size
		&& BitmapSize <= Size - Header.BitmapFileOffset;
}

}  // namespace AutoRTFM::Coverage

using namespace AutoRTFM::Coverage;

extern "C" void autortfm_coverage_register_image(autortfm_coverage_image* Image) noexcept
{
	if (!Image)
	{
		return;
	}

	std::lock_guard Lock(GMutex);

	// A record from a compiler that lays it out differently cannot be read at
	// all, so the image records no coverage. Neither can one whose sentinel is
	// not among its flags, because its coverage file could not name it. This
	// runs from an image constructor, possibly before the runtime can report
	// anything, so the image is counted, and the next export reports it.
	if (Image->Version != ImageVersion || !Image->Sentinel || Image->Sentinel < Image->Start || Image->Sentinel >= Image->Stop)
	{
		++GRejectedImages;
		if (GInitialized && !GExportDeferred)
		{
			GHasPendingImages.store(true, std::memory_order_release);
		}
		return;
	}

	// Without a comdat to key it on, as under MachO or after full LTO has merged
	// every translation unit's constructor table, the constructor can run once
	// per translation unit. Registering is therefore idempotent.
	if (Image->State != Unregistered)
	{
		return;
	}

	Image->State = Pending;
	Image->Next = GImages;
	GImages = Image;

	if (GInitialized && !GExportDeferred)
	{
		GHasPendingImages.store(true, std::memory_order_release);
	}
}

extern "C" void autortfm_coverage_unregister_image(autortfm_coverage_image* Image) noexcept
{
	if (!Image || Image->Version != ImageVersion)
	{
		return;
	}

	std::lock_guard Lock(GMutex);

	if (Image->State == Unregistered)
	{
		return;
	}

	for (autortfm_coverage_image** Link = &GImages; *Link; Link = &(*Link)->Next)
	{
		if (*Link == Image)
		{
			*Link = Image->Next;
			break;
		}
	}

	// The record lives in the image, which may be about to be unloaded, so
	// whatever the image's coverage file still lacks has to be written now.
	//
	// A mapped image's marks are all in its mapping, which is flushed so that
	// they are in the file too, and the mapping is deliberately left in place.
	// Unmapping would race any thread still marking through a bias it has
	// already loaded, which at process exit is a crash rather than a lost mark,
	// and once the image is gone nothing marks through it again anyway.
	//
	// An exported image without a mapping records no further coverage, so there
	// is nothing to flush or write for it.
	//
	// An image that registered and unregistered between two transactions was
	// never exported, so it is written out as it stands. That write happens from
	// the image's own atexit handler, so it is made with file operations alone
	// and never logs.
	//
	// Loading the image again later carries on from these marks, because its
	// export finds the file this load wrote and folds its marks in.
	//
	// A process whose exports are deferred writes nothing, because its coverage
	// files are written by the children it forks.
	const bool bNeedsWrite = Image->State == Pending && GInitialized && !GDisabled && !GExportDeferred && Size(*Image) > 0;

	if (bNeedsWrite)
	{
		// An image without a linker build id, or whose path is too long, raises
		// an ensure when it is exported, but this one never was, and nothing may
		// report here, so it is simply not written.
		const FImageInfo Info = DescribeImage(*Image);
		char Path[PathCapacity] = {};
		if (Info.BuildIdSize > 0 && ResolvePath(Info, Path, sizeof(Path)))
		{
			WriteImage(*Image, Info, /* bMap */ false, Path);
		}
	}
	else if (Image->State == Exported && Image->View)
	{
		FlushView(Image->View, Size(*Image));
	}

	Image->State = Unregistered;
	Image->Next = nullptr;
}

extern "C" void autortfm_coverage_reexport_images() noexcept
{
	std::lock_guard Lock(GMutex);
	ReexportLocked();
}

#elif UE_AUTORTFM

// A build without coverage has no files to give a process of its own.
extern "C" void autortfm_coverage_reexport_images() noexcept
{
}

#endif  // AUTORTFM_COVERAGE
