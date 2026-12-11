// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM/CAPI.h"
#include "AutoRTFM/Coverage.h"
#include "AutoRTFM/Defines.h"

#include <atomic>
#include <cstdint>
#include <type_traits>

#if AUTORTFM_COVERAGE

namespace AutoRTFM::Coverage
{

// Layout of the first page of a coverage file. Every image that carries
// coverage instrumentation gets a coverage file of its own, so a modular build
// writes one per module and a monolithic build writes one.
//
// The bitmap starts at BitmapFileOffset, the first offset after this header at
// which a view of the file can start, and holds one flag per AutoRTFM-enabled
// function in the image. The runtime always writes one byte per flag, where
// 0x00 means the function's body executed in closed context and 0xFF means it
// never did. A coverage file can also hold one bit per flag, which FlagEncoding
// records, and which is how rtfmcov writes it.
//
// A flag's position within the bitmap is its identity. The function it belongs
// to is whichever `__RTFM.$covered.` symbol sits at that offset into the
// coverage section of the image that produced the coverage file. Nothing here
// records where that section is, because rtfmcov reads its address from the
// image's section table.
//
// This layout is parsed by the rtfmcov tool, so field order, sizes and offsets
// are part of the file format. Bump FormatVersion when changing any of them.
// Every field is naturally aligned, and the struct is padded to exactly 4 KiB
// so that its size is the same on every platform.
struct FFileHeader final
{
	// "RTFMCOV\0". Identifies the file and catches a truncated or wrong read.
	char Magic[8];

	// Incremented whenever this layout changes.
	uint32_t FormatVersion;

	// How the bitmap stores each flag, as an EFlagEncoding. The runtime writes
	// EFlagEncoding::Bytes, because a byte store needs no read-modify-write
	// and so cannot race with another thread marking a neighbouring function.
	uint32_t FlagEncoding;

	// The number of flags in the bitmap, which is the number of instrumented
	// functions in the image. The bitmap is this many bytes in the byte encoding
	// and this many bits, rounded up to a whole byte, in the bit encoding.
	uint64_t FlagCount;

	// File offset of the first bitmap byte. This is sizeof(FFileHeader) rounded
	// up to the system page size on Linux, which on ARM64 is not always 4 KiB,
	// and to the allocation granularity (64 KiB) on Windows, because a view of a
	// file can only start at such an offset.
	uint64_t BitmapFileOffset;

	// The image's linker build identifier, from .note.gnu.build-id on ELF or the
	// PDB GUID and age on PE. This is the key a coverage file is filed under,
	// because a byte's meaning is positional and so belongs to one link of one
	// image and no other. A rebuild, a second architecture and a different
	// configuration of one changelist share every other field here, and
	// resolving a coverage file against the wrong link produces a plausible but
	// wrong answer.
	uint32_t LinkerBuildIdSize;
	uint8_t LinkerBuildId[32];

	// The build identity. The changelist, build version and build URL come from
	// the coverage options given to autortfm_initialize, and the target
	// identity from a preprocessor definition that AutoRTFM.Build.cs injects.
	// None of them identifies a coverage file,
	// which LinkerBuildId does. They are labels, so that a coverage file can be
	// described to a person without anything else having to be consulted.
	int32_t Changelist;

	// Target.BuildVersion, which names the build a person would ask for.
	char BuildVersion[128];

	// Target name, platform, architecture and configuration. BuildVersion says
	// nothing about any of those, and two links of one changelist that differ
	// only in platform are otherwise indistinguishable here.
	char TargetId[128];

	// The job that produced the binary, which is where its debug information and
	// its coverage index are found.
	char BuildURL[256];

	// The image's file name without directory or extension, which in a modular
	// build names the module the coverage file describes.
	char ImageName[128];

	// What kind of run produced the coverage file, taken from
	// AUTORTFM_COVERAGE_RUN_KIND when the process starts, because one binary can
	// run on a live server and in an automated test alike. rtfmcov keeps coverage
	// files of different run kinds apart, so that coverage from tests never mixes
	// with coverage from production. Empty when the variable is not set.
	char RunKind[32];

	// The position of the image's sentinel flag among its flags, which is the
	// sentinel's byte offset from the image's first flag. The compiler gives
	// every image one flag that belongs to no function and that no probe ever
	// marks, so a coverage file in which that flag is set cannot have come from
	// a real run. Recording its position here lets a reader refuse such a file
	// without the image or its coverage index.
	uint64_t SentinelFlag;

	uint8_t Reserved[3344];
};

static_assert(sizeof(FFileHeader) == 4096, "FFileHeader must be exactly 4 KiB; adjust Reserved");

// The exporter carries on with an existing coverage file only when its header is
// identical to the expected one, compared with memcmp. Every byte of the header
// must therefore belong to a field, because padding bytes have no defined value.
static_assert(std::has_unique_object_representations_v<FFileHeader>, "FFileHeader must have no padding");

// The values of FFileHeader::FlagEncoding.
enum class EFlagEncoding : uint32_t
{
	// One byte per flag, 0x00 when covered and 0xFF when not.
	Bytes = 0,

	// One bit per flag, clear when covered and set when not. The bitmap is read
	// a byte at a time in file order, never as wider words, and bit 0 is a
	// byte's least significant bit, so flag N is (Bitmap[N / 8] >> (N % 8)) & 1.
	// Bits past the last flag are written as zero and ignored.
	Bits = 1,
};

// The FFileHeader::Magic of every coverage file.
constexpr char FileMagic[sizeof(FFileHeader::Magic)] = "RTFMCOV";

// The FormatVersion this runtime writes.
constexpr uint32_t FormatVersion = 2;

// The autortfm_coverage_image layout version this runtime reads.
constexpr uint32_t ImageVersion = 2;

// Exports every image registered so far, and every image registered from here
// on as soon as ProcessPendingImages next runs. Each image's coverage file is
// placed by AUTORTFM_COVERAGE_DIR and AUTORTFM_COVERAGE_FILE, and labelled with
// AUTORTFM_COVERAGE_RUN_KIND, which are all read once, here. See ResolvePath in
// Coverage.cpp.
//
// Called from autortfm_initialize, with the coverage options it was given.
// Initialize copies the build labels, which every coverage file of the process
// records. Anything an instrumented function marked before an image was
// exported landed on that image's flag array itself, and is folded in when it
// is. Repeat calls do nothing.
//
// Initialize also arranges for every child that the process forks to export
// its images again, into coverage files of the child's own, on the way into
// the child's first transaction, as autortfm_coverage_reexport_images does.
//
// With bDeferExportUntilFork set, Initialize reads the configuration but
// exports nothing, and neither does anything after it until the process forks
// or calls autortfm_coverage_reexport_images.
AUTORTFM_DISABLE void Initialize(const autortfm_coverage_options& Options);

// Set when an image registers after Initialize, which is how a module loaded
// later in the life of the process gets exported.
extern std::atomic<bool> GHasPendingImages;

// The slow half of ProcessPendingImages.
AUTORTFM_DISABLE void ExportPendingImages();

// Exports any image that registered since the last call. Called on the way into
// an outermost transaction, which is never inside a loader callback. Exporting
// from the image's own constructor instead would create files, and could log,
// under the Windows loader lock.
//
// Nothing is lost by waiting. Until an image is exported its bias is zero, so
// its marks land on its own flag array, and exporting folds them in. An image
// loaded during a transaction, whose closed code that same transaction calls,
// is therefore exported by the next outermost transaction, or written out if it
// unregisters first.
AUTORTFM_DISABLE inline void ProcessPendingImages()
{
	if (AUTORTFM_UNLIKELY(GHasPendingImages.load(std::memory_order_relaxed)))
	{
		ExportPendingImages();
	}
}

}  // namespace AutoRTFM::Coverage

#endif  // AUTORTFM_COVERAGE
