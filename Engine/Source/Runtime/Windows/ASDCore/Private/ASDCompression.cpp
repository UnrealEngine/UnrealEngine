// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ASDCompression.h"

#include "ASDCoreLog.h"
#include "ASDUtils.h"

#include "Compression/OodleDataCompression.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/FileHelper.h"

namespace ASDCore
{

//--------------------------------------------------------------------------------------------------
// File-local types and helpers
//--------------------------------------------------------------------------------------------------

struct FCompressedHeader
{
	uint32 Magic;
	uint32 Version;
	int64  UncompressedSize;
	int64  CompressedSize;
};

static constexpr uint32 ASDCompressedVersion = 1;

// Sanity ceiling on the allocation triggered by an attacker-controlled header field,
// AND a known operational limit. Current production SODB ~1.9 GB, PSDB ~1.2 GB (2026-05).
// Kraken-Optimal2 encode cost at >4 GB is unmeasured -- if you hit this cap, measure
// encode time at the new size on a representative artifact before bumping the constant.
static constexpr int64 MAX_UNCOMPRESSED_SIZE = 4LL * 1024 * 1024 * 1024;

// True if Magic matches any payload-type tag we know how to compress/decompress.
// Used to distinguish "raw file (unknown leading bytes)" from "ASD-compressed but with
// a different payload tag than the caller expected" -- the latter is a routing bug we
// want to surface loudly rather than silently no-op past.
static bool IsKnownASDMagic(uint32 Magic)
{
	return Magic == PSDBCompressedMagic || Magic == SODBCompressedMagic;
}

// Result of the cheap on-disk probe. We need three outcomes, not two: "compressed with
// expected magic" (proceed), "raw or unreadable file" (no-op), and "compressed but with
// a known-wrong magic" (hard error -- caller passed an SODB to a PSDB decompress or vice
// versa, indicating an upstream routing bug).
enum class EProbeResult : uint8
{
	NotCompressed,        // No header, short file, IO error, or unknown leading magic
	CompressedExpected,   // Leading magic matches ExpectedMagic
	CompressedWrongMagic, // Leading magic is a known ASD magic but not the expected one
};

// Cheap on-disk probe: reads only the leading magic field, not the whole file. Used by
// DecompressFileInPlace to short-circuit the no-op path before the GB-scale LoadFileToArray.
// `OutActualMagic` is populated only when the result is CompressedWrongMagic, for logging.
static EProbeResult ProbeCompressedFile(const FString& FilePath, uint32 ExpectedMagic, uint32& OutActualMagic)
{
	OutActualMagic = 0;

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	TUniquePtr<IFileHandle> Handle(PlatformFile.OpenRead(*FilePath));
	if (!Handle)
	{
		return EProbeResult::NotCompressed;
	}

	uint32 LeadingMagic = 0;
	if (!Handle->Read(reinterpret_cast<uint8*>(&LeadingMagic), sizeof(LeadingMagic)))
	{
		return EProbeResult::NotCompressed;
	}

	if (LeadingMagic == ExpectedMagic)
	{
		return EProbeResult::CompressedExpected;
	}
	if (IsKnownASDMagic(LeadingMagic))
	{
		OutActualMagic = LeadingMagic;
		return EProbeResult::CompressedWrongMagic;
	}
	return EProbeResult::NotCompressed;
}

// Format a 4-byte ASD magic as its source-code char tag (e.g. "PSDB") for diagnostics.
// Magics are constructed via byte-shift of ASCII chars, so this round-trips cleanly.
static FString FormatMagic(uint32 Magic)
{
	const TCHAR Chars[5] = {
		static_cast<TCHAR>((Magic >> 24) & 0xFF),
		static_cast<TCHAR>((Magic >> 16) & 0xFF),
		static_cast<TCHAR>((Magic >>  8) & 0xFF),
		static_cast<TCHAR>((Magic      ) & 0xFF),
		TCHAR('\0'),
	};
	return FString(Chars);
}

bool CompressBuffer(
	TArrayView64<const uint8> UncompressedBytes,
	uint32                  Magic,
	int64                   MinChunkSize,
	ECompressRecipe          Recipe,
	TArray64<uint8>&        OutCompressedFile)
{
	OutCompressedFile.Reset();
	const int64 UncompressedSize = UncompressedBytes.Num();
	if (UncompressedSize <= 0 || UncompressedSize > MAX_UNCOMPRESSED_SIZE)
	{
		UE_LOGF(LogASDCore, Error, "Invalid uncompressed memory buffer size (%lld); supported range is 1 byte through 4 GiB", UncompressedSize);
		return false;
	}
	const int64 CompressedBufferSize = FOodleDataCompression::CompressedBufferSizeNeeded(UncompressedSize);
	if (CompressedBufferSize <= 0 || CompressedBufferSize > MAX_int64 - int64(sizeof(FCompressedHeader)))
	{
		UE_LOGF(LogASDCore, Error, "Invalid Oodle compression allocation size (%lld)", CompressedBufferSize);
		return false;
	}

	TArray64<uint8> CompressedData;
	CompressedData.SetNumUninitialized(CompressedBufferSize);

	const double CompressStart = FPlatformTime::Seconds();
	const bool bOptimal2Parallel = Recipe == ECompressRecipe::Optimal2Parallel;
	const FOodleDataCompression::ECompressionLevel Level = bOptimal2Parallel
		? FOodleDataCompression::ECompressionLevel::Optimal2
		: FOodleDataCompression::ECompressionLevel::Normal;
	const TCHAR* RecipeName = bOptimal2Parallel ? TEXT("Optimal2Parallel") : TEXT("NormalSingleThreaded");

	int64 CompressedSize = 0;
	if (bOptimal2Parallel)
	{
		CompressedSize = FOodleDataCompression::CompressParallel(
			CompressedData.GetData(), CompressedBufferSize,
			UncompressedBytes.GetData(), UncompressedSize,
			FOodleDataCompression::ECompressor::Kraken, Level, false, MinChunkSize);
	}
	else
	{
		CompressedSize = FOodleDataCompression::Compress(
			CompressedData.GetData(), CompressedBufferSize,
			UncompressedBytes.GetData(), UncompressedSize,
			FOodleDataCompression::ECompressor::Kraken, Level);
	}

	if (CompressedSize <= 0 || CompressedSize > CompressedBufferSize)
	{
		UE_LOGF(LogASDCore, Error, "Kraken compression failed for: memory buffer");
		return false;
	}

	FCompressedHeader Header;
	Header.Magic            = Magic;
	Header.Version          = ASDCompressedVersion;
	Header.UncompressedSize = UncompressedSize;
	Header.CompressedSize   = CompressedSize;

	OutCompressedFile.SetNumUninitialized(sizeof(FCompressedHeader) + CompressedSize);
	FMemory::Memcpy(OutCompressedFile.GetData(),                              &Header,                  sizeof(FCompressedHeader));
	FMemory::Memcpy(OutCompressedFile.GetData() + sizeof(FCompressedHeader),  CompressedData.GetData(), CompressedSize);

	const double CompressSeconds = FPlatformTime::Seconds() - CompressStart;
	const double Ratio           = (double)UncompressedSize / (double)CompressedSize;
	const double EncodeMBps      = (UncompressedSize / (1024.0 * 1024.0)) / FMath::Max(CompressSeconds, 0.001);
	UE_LOGF(LogASDCore, Display,
		"  Compressed memory buffer (%.1f MB -> %.1f MB, %.1f:1, %.1fs, %.1f MB/s, recipe=%ls, level=%ls, mode=%ls, chunk=%lld MB)",
		UncompressedSize / (1024.0 * 1024.0),
		CompressedSize / (1024.0 * 1024.0),
		Ratio, CompressSeconds, EncodeMBps,
		RecipeName,
		bOptimal2Parallel ? TEXT("Optimal2") : TEXT("Normal"),
		bOptimal2Parallel ? TEXT("parallel") : TEXT("plain"),
		bOptimal2Parallel ? (long long)(MinChunkSize >> 20) : 0LL);

	return true;
}

bool DecompressBuffer(
	TArrayView64<const uint8> CompressedFile,
	uint32                  ExpectedMagic,
	TArray64<uint8>&        OutBytes)
{
	OutBytes.Reset();
	if (CompressedFile.Num() < int64(sizeof(FCompressedHeader)))
	{
		UE_LOGF(LogASDCore, Error, "Compressed memory buffer is too small");
		return false;
	}

	FCompressedHeader Header;
	FMemory::Memcpy(&Header, CompressedFile.GetData(), sizeof(Header));

	if (Header.Magic != ExpectedMagic)
	{
		UE_LOGF(LogASDCore, Error, "Invalid compressed memory buffer magic");
		return false;
	}

	if (Header.Version != ASDCompressedVersion)
	{
		UE_LOGF(LogASDCore, Error, "Unsupported compressed memory buffer version %u (expected %u)",
			Header.Version, ASDCompressedVersion);
		return false;
	}

	const uint8* CompressedData   = CompressedFile.GetData() + sizeof(FCompressedHeader);
	const int64  CompressedSize   = Header.CompressedSize;
	const int64  UncompressedSize = Header.UncompressedSize;

	// Subtraction form to avoid signed overflow in the equivalent addition.
	if (CompressedSize <= 0 || CompressedSize > CompressedFile.Num() - int64(sizeof(FCompressedHeader)))
	{
		UE_LOGF(LogASDCore, Error, "Invalid compressed size in memory buffer");
		return false;
	}

	if (UncompressedSize <= 0 || UncompressedSize > MAX_UNCOMPRESSED_SIZE)
	{
		UE_LOGF(LogASDCore, Error, "Invalid uncompressed memory buffer size (%lld); supported range is 1 byte through 4 GiB", UncompressedSize);
		return false;
	}

	OutBytes.SetNumUninitialized(UncompressedSize);

	if (!FOodleDataCompression::Decompress(
		OutBytes.GetData(), UncompressedSize,
		CompressedData, CompressedSize))
	{
		UE_LOGF(LogASDCore, Error, "Kraken decompression failed for memory buffer");
		return false;
	}

	UE_LOGF(LogASDCore, Display, "  Decompressed memory buffer (%.1f MB -> %.1f MB)",
		CompressedSize   / (1024.0 * 1024.0),
		UncompressedSize / (1024.0 * 1024.0));

	return true;
}

bool CompressFileInPlace(
	const FString& FilePath,
	uint32 Magic,
	int64 MinChunkSize,
	ECompressRecipe Recipe)
{
	TArray64<uint8> UncompressedData;
	if (!FFileHelper::LoadFileToArray(UncompressedData, *FilePath))
	{
		UE_LOGF(LogASDCore, Error, "Failed to read file for compression: %ls", *FilePath);
		return false;
	}

	TArray64<uint8> OutputData;
	if (!CompressBuffer(UncompressedData, Magic, MinChunkSize, Recipe, OutputData))
	{
		return false;
	}

	return WriteBufferToFileAtomically(OutputData, FilePath);
}

bool DecompressFileInPlace(const FString& FilePath, uint32 ExpectedMagic)
{
	// Cheap header probe first: skip the GB-scale LoadFileToArray when the file is
	// already uncompressed. Callers (RegisterPSDBs, ReadSODBEntries, coordinator
	// EXE-direct guard) invoke this unconditionally on every run, so the no-op path
	// must not pay full IO cost.
	uint32 ActualMagic = 0;
	const EProbeResult Probe = ProbeCompressedFile(FilePath, ExpectedMagic, ActualMagic);
	if (Probe == EProbeResult::NotCompressed)
	{
		UE_LOGF(LogASDCore, Verbose, "DecompressFileInPlace: no-op (already uncompressed): %ls", *FilePath);
		return true;
	}
	if (Probe == EProbeResult::CompressedWrongMagic)
	{
		// File is ASD-compressed but with a different payload tag than the caller asked for.
		// This is a routing bug somewhere upstream (e.g. PSDB landed in an SODB slot); silently
		// no-op'ing would let downstream readers crash on opaque bytes. Fail loudly here so
		// the offending caller surfaces in the log.
		UE_LOGF(LogASDCore, Error,
			"DecompressFileInPlace: %ls is ASD-compressed with magic '%ls' but caller expected '%ls' -- upstream routing bug",
			*FilePath, *FormatMagic(ActualMagic), *FormatMagic(ExpectedMagic));
		return false;
	}

	TArray64<uint8> FileData;
	if (!FFileHelper::LoadFileToArray(FileData, *FilePath))
	{
		UE_LOGF(LogASDCore, Error, "Failed to read file for in-place decompression: %ls", *FilePath);
		return false;
	}

	TArray64<uint8> UncompressedData;
	if (!DecompressBuffer(FileData, ExpectedMagic, UncompressedData))
	{
		return false;
	}

	return WriteBufferToFileAtomically(UncompressedData, FilePath);
}

} // namespace ASDCore
