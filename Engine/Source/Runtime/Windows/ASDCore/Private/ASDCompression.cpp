// Copyright Epic Games, Inc. All Rights Reserved.

#include "ASDCompression.h"

#include "ASDCoreLog.h"

#include "Compression/OodleDataCompression.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace ASDCore
{

bool CompressFile(const FString& FilePath, uint32 Magic)
{
	TArray64<uint8> UncompressedData;
	if (!FFileHelper::LoadFileToArray(UncompressedData, *FilePath))
	{
		UE_LOG(LogASDCore, Error, TEXT("Failed to read file for compression: %s"), *FilePath);
		return false;
	}

	const int64 UncompressedSize     = UncompressedData.Num();
	const int64 CompressedBufferSize = FOodleDataCompression::CompressedBufferSizeNeeded(UncompressedSize);

	TArray64<uint8> CompressedData;
	CompressedData.SetNumUninitialized(CompressedBufferSize);

	const double CompressStart = FPlatformTime::Seconds();
	const int64 CompressedSize = FOodleDataCompression::CompressParallel(
		CompressedData.GetData(), CompressedBufferSize,
		UncompressedData.GetData(), UncompressedSize,
		FOodleDataCompression::ECompressor::Kraken,
		FOodleDataCompression::ECompressionLevel::Optimal2,
		false,             // CompressIndependentChunks = false for best ratio
		32 * 1024 * 1024   // MinChunkSize = 32 MB for better ratio vs parallelism tradeoff
	);

	if (CompressedSize <= 0)
	{
		UE_LOG(LogASDCore, Error, TEXT("Kraken compression failed for: %s"), *FilePath);
		return false;
	}

	const FString OutputPath = FilePath + TEXT(".oodle");

	FCompressedHeader Header;
	Header.Magic            = Magic;
	Header.Version          = ASDCompressedVersion;
	Header.UncompressedSize = UncompressedSize;
	Header.CompressedSize   = CompressedSize;

	TArray64<uint8> OutputData;
	OutputData.SetNumUninitialized(sizeof(FCompressedHeader) + CompressedSize);
	FMemory::Memcpy(OutputData.GetData(),                              &Header,                  sizeof(FCompressedHeader));
	FMemory::Memcpy(OutputData.GetData() + sizeof(FCompressedHeader),  CompressedData.GetData(), CompressedSize);

	if (!FFileHelper::SaveArrayToFile(OutputData, *OutputPath))
	{
		UE_LOG(LogASDCore, Error, TEXT("Failed to write compressed file: %s"), *OutputPath);
		return false;
	}

	const double CompressSeconds = FPlatformTime::Seconds() - CompressStart;
	const double Ratio           = (double)UncompressedSize / (double)CompressedSize;
	const double EncodeMBps      = (UncompressedSize / (1024.0 * 1024.0)) / FMath::Max(CompressSeconds, 0.001);
	UE_LOG(LogASDCore, Display, TEXT("  Compressed: %s (%.1f MB -> %.1f MB, %.1f:1, %.1fs, %.1f MB/s)"),
		*FPaths::GetCleanFilename(OutputPath),
		UncompressedSize / (1024.0 * 1024.0),
		CompressedSize   / (1024.0 * 1024.0),
		Ratio, CompressSeconds, EncodeMBps);

	// Delete the original -- only keep the compressed version. Best-effort: a leftover
	// uncompressed file just risks duplicate work, not corruption (callers always read
	// the .oodle variant).
	if (!IFileManager::Get().Delete(*FilePath))
	{
		UE_LOG(LogASDCore, Warning, TEXT("Failed to delete original after compression: %s"), *FilePath);
	}
	return true;
}

bool DecompressFile(const FString& CompressedPath, const FString& OutputPath, uint32 ExpectedMagic)
{
	TArray64<uint8> FileData;
	if (!FFileHelper::LoadFileToArray(FileData, *CompressedPath))
	{
		UE_LOG(LogASDCore, Error, TEXT("Failed to read compressed file: %s"), *CompressedPath);
		return false;
	}

	if (FileData.Num() < (int64)sizeof(FCompressedHeader))
	{
		UE_LOG(LogASDCore, Error, TEXT("Compressed file too small: %s"), *CompressedPath);
		return false;
	}

	FCompressedHeader Header;
	FMemory::Memcpy(&Header, FileData.GetData(), sizeof(Header));

	if (Header.Magic != ExpectedMagic)
	{
		UE_LOG(LogASDCore, Error, TEXT("Invalid compressed file magic in: %s"), *CompressedPath);
		return false;
	}

	if (Header.Version != ASDCompressedVersion)
	{
		UE_LOG(LogASDCore, Error, TEXT("Unsupported compressed file version %u (expected %u) in: %s"),
			Header.Version, ASDCompressedVersion, *CompressedPath);
		return false;
	}

	const uint8* CompressedData = FileData.GetData() + sizeof(FCompressedHeader);
	const int64 CompressedSize   = Header.CompressedSize;
	const int64 UncompressedSize = Header.UncompressedSize;

	// Validate compressed data fits within the file.
	// Written as subtraction to avoid any possibility of signed overflow in the addition.
	if (CompressedSize <= 0 || CompressedSize > FileData.Num() - int64(sizeof(FCompressedHeader)))
	{
		UE_LOG(LogASDCore, Error, TEXT("Invalid compressed size in: %s"), *CompressedPath);
		return false;
	}

	// Validate uncompressed size is reasonable (max 4 GB)
	static constexpr int64 MAX_UNCOMPRESSED_SIZE = 4LL * 1024 * 1024 * 1024;
	if (UncompressedSize <= 0 || UncompressedSize > MAX_UNCOMPRESSED_SIZE)
	{
		UE_LOG(LogASDCore, Error, TEXT("Invalid uncompressed size (%lld) in: %s"), UncompressedSize, *CompressedPath);
		return false;
	}

	TArray64<uint8> UncompressedData;
	UncompressedData.SetNumUninitialized(UncompressedSize);

	if (!FOodleDataCompression::Decompress(
		UncompressedData.GetData(), UncompressedSize,
		CompressedData, CompressedSize))
	{
		UE_LOG(LogASDCore, Error, TEXT("Kraken decompression failed for: %s"), *CompressedPath);
		return false;
	}

	IFileManager::Get().MakeDirectory(*FPaths::GetPath(OutputPath), true);

	if (!FFileHelper::SaveArrayToFile(UncompressedData, *OutputPath))
	{
		UE_LOG(LogASDCore, Error, TEXT("Failed to write decompressed file: %s"), *OutputPath);
		return false;
	}

	UE_LOG(LogASDCore, Display, TEXT("  Decompressed: %s (%.1f MB -> %.1f MB)"),
		*FPaths::GetCleanFilename(OutputPath),
		CompressedSize   / (1024.0 * 1024.0),
		UncompressedSize / (1024.0 * 1024.0));

	return true;
}

} // namespace ASDCore
