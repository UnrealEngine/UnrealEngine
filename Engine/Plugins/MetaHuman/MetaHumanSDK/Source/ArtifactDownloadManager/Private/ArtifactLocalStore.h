// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Misc/DateTime.h"
#include "Misc/Optional.h"
#include "Templates/ValueOrError.h"

#include "ArtifactDownloadManagerCommon.h"

namespace UE::ArtifactDownloadManager
{
/** Characters of the sha256 in a part file's name. */
inline constexpr int32 PartHashLength = 8;
} // namespace UE::ArtifactDownloadManager

/** What the record file next to a target says is on disk. */
struct FArtifactRecord
{
	FString ItemId;

	/** The exact version the service picked. */
	FString Version;

	/** Bytes in the target. */
	int64 Size = 0;

	FString Sha256;

	/** The plugin that asked for the file. */
	FString PluginName;

	/** UTC. Written for people reading the file, never read back. */
	FDateTime WrittenAt;
};

/** The files next to a target. Touches no other name. Game thread only. */
class FArtifactLocalStore
{
public:
	/** <TargetPath>.artifact */
	static FString RecordPath(const FString& TargetPath);

	/** <TargetPath>.artifact.tmp */
	static FString RecordTempPath(const FString& TargetPath);

	/** <TargetPath>.old */
	static FString OldPath(const FString& TargetPath);

	/** <TargetPath>.<first 8 of Sha256, lowercase>.part. Empty unless Sha256 starts with 8 hex. */
	static FString PartPath(const FString& TargetPath, const FString& Sha256);

	/** The record, if it can be read, is for ItemId and has the target's size on disk. */
	static TOptional<FArtifactRecord> ReadTrustedRecord(const FString& ItemId, const FString& TargetPath);

	/** Deletes stale files and other-hash parts, all kept for empty KeepSha256. Puts back a lone .old. */
	static FArtifactResult CleanStale(const FString& TargetPath, const FString& KeepSha256);

	/** True when a part for Sha256 is on disk. Empty Sha256: a part for any hash. */
	static bool HasPart(const FString& TargetPath, const FString& Sha256);

	/** Makes the folder and gives the bytes to resume from. Deletes a part over ExpectedSize. */
	static TValueOrError<int64, FArtifactError> PreparePart(const FString& TargetPath, const FString& Sha256, const int64 ExpectedSize);

	/** True when the part for Sha256 is gone or never existed. */
	static bool DeletePart(const FString& TargetPath, const FString& Sha256);

	/** Swaps in the verified part, then writes the record. Errors keep the old target and the part. */
	static FArtifactResult Replace(const FString& TargetPath, const FArtifactRecord& Record);

	/** Writes the record through its temp file and a rename. False when either fails. */
	static bool WriteRecord(const FString& TargetPath, const FArtifactRecord& Record);
};
