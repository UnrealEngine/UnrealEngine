// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BuildDownloadSpaceEstimator.h"

#include "Async/Async.h"
#include "BuildSelectionInternal.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"
#include "Misc/Paths.h"
#include "Misc/StringBuilder.h"
#include "Serialization/CompactBinary.h"

#if PLATFORM_UNIX || PLATFORM_MAC
#include <sys/stat.h>
#endif

using UE::Zen::Build::FBuildServiceInstance;

namespace UE::BuildDownloadSpaceEstimator::Private
{
	FString BuildIdToString(const FCbObjectId& BuildId)
	{
		return FString(WriteToString<64>(BuildId));
	}
}

uint64 FBuildDownloadSpaceEstimator::SumParts(const FPartSizes& PartSizes, const TArray<FString>& PartNames)
{
	uint64 Total = 0;
	if (PartNames.IsEmpty())
	{
		for (const TPair<FString, uint64>& Pair : PartSizes)
		{
			Total += Pair.Value;
		}
		return Total;
	}

	// Guard against duplicate names in the request double counting a part.
	TSet<FString> Seen;
	for (const FString& PartName : PartNames)
	{
		bool bAlreadyCounted = false;
		Seen.Add(PartName, &bAlreadyCounted);
		if (!bAlreadyCounted)
		{
			if (const uint64* Size = PartSizes.Find(PartName))
			{
				Total += *Size;
			}
		}
	}
	return Total;
}

TOptional<uint64> FBuildDownloadSpaceEstimator::GetCachedDownloadSize(const FCbObjectId& BuildId, const TArray<FString>& PartNames) const
{
	using namespace UE::BuildDownloadSpaceEstimator::Private;

	if (const TSharedRef<FPartSizes>* Cached = Cache.Find(BuildIdToString(BuildId)))
	{
		return SumParts(**Cached, PartNames);
	}
	return TOptional<uint64>();
}

void FBuildDownloadSpaceEstimator::EstimateDownloadSize(
	const TSharedPtr<FBuildServiceInstance>& ServiceInstance,
	FStringView Namespace,
	FStringView Bucket,
	const FCbObjectId& BuildId,
	const TArray<FString>& PartNames,
	FOnEstimateComplete&& OnComplete)
{
	using namespace UE::BuildDownloadSpaceEstimator::Private;

	check(IsInGameThread());

	const FString BuildIdString = BuildIdToString(BuildId);

	if (const TSharedRef<FPartSizes>* Cached = Cache.Find(BuildIdString))
	{
		const uint64 Size = SumParts(**Cached, PartNames);
		AsyncTask(ENamedThreads::GameThread, [OnComplete = MoveTemp(OnComplete), Size]()
		{
			OnComplete(true, Size);
		});
		return;
	}

	if (!ServiceInstance)
	{
		AsyncTask(ENamedThreads::GameThread, [OnComplete = MoveTemp(OnComplete)]()
		{
			OnComplete(false, 0);
		});
		return;
	}

	TWeakPtr<FBuildDownloadSpaceEstimator> WeakThis = AsShared();
	ServiceInstance->ListBuildContents(Namespace, Bucket, BuildIdString,
		[WeakThis, BuildIdString, PartNames = TArray<FString>(PartNames), OnComplete = MoveTemp(OnComplete)](TIoStatusOr<FBuildServiceInstance::FListBuildContentsResult>&& Result) mutable
		{
			// Runs on a service worker thread; build the sizes here and hand them over on the game thread.
			const bool bSuccess = Result.IsOk();
			TSharedRef<FPartSizes> PartSizes = MakeShared<FPartSizes>();
			if (bSuccess)
			{
				FBuildServiceInstance::FListBuildContentsResult Data = Result.ConsumeValueOrDie();
				for (const TPair<FString, FBuildServiceInstance::FBuildPart>& Part : Data.BuildContents)
				{
					uint64 PartSize = 0;
					for (const FBuildServiceInstance::FBuildFile& File : Part.Value.Files)
					{
						PartSize += File.RawSize;
					}
					PartSizes->Add(Part.Key, PartSize);
				}
			}
			else
			{
				UE_LOGF(LogBuildSelection, Warning, "Failed to list build contents for build '%ls': %ls", *BuildIdString, *Result.Status().ToString());
			}

			AsyncTask(ENamedThreads::GameThread,
				[WeakThis, BuildIdString, PartNames = MoveTemp(PartNames), PartSizes, bSuccess, OnComplete = MoveTemp(OnComplete)]()
				{
					uint64 Size = 0;
					if (bSuccess)
					{
						Size = SumParts(*PartSizes, PartNames);
						if (TSharedPtr<FBuildDownloadSpaceEstimator> Pinned = WeakThis.Pin())
						{
							Pinned->Cache.Add(BuildIdString, PartSizes);
						}
					}
					OnComplete(bSuccess, Size);
				});
		});
}

void FBuildDownloadSpaceEstimator::InvalidateCache()
{
	Cache.Empty();
}

void FBuildDownloadSpaceEstimator::InvalidateCache(const FCbObjectId& BuildId)
{
	Cache.Remove(UE::BuildDownloadSpaceEstimator::Private::BuildIdToString(BuildId));
}

bool FBuildDownloadSpaceEstimator::GetDestinationDiskSpace(const FString& DestinationPath, FDestinationDiskSpace& OutSpace)
{
	if (DestinationPath.IsEmpty())
	{
		return false;
	}

	FString Path = FPaths::ConvertRelativePathToFull(DestinationPath);
	FPaths::NormalizeDirectoryName(Path);

	// The destination is usually created by the download, so query the nearest ancestor that exists.
	IFileManager& FileManager = IFileManager::Get();
	while (!Path.IsEmpty() && !FileManager.DirectoryExists(*Path))
	{
		const FString Parent = FPaths::GetPath(Path);
		if (Parent.IsEmpty() || Parent == Path)
		{
			return false;
		}
		Path = Parent;
	}
	if (Path.IsEmpty())
	{
		return false;
	}

	uint64 TotalBytes = 0;
	uint64 FreeBytes = 0;
	if (!FPlatformMisc::GetDiskTotalAndFreeSpace(Path, TotalBytes, FreeBytes))
	{
		return false;
	}

	OutSpace.ResolvedPath = MoveTemp(Path);
	OutSpace.TotalBytes = TotalBytes;
	OutSpace.FreeBytes = FreeBytes;
	return true;
}

FString FBuildDownloadSpaceEstimator::GetVolumeKey(const FString& Path)
{
	FString Normalized = Path;
	FPaths::NormalizeFilename(Normalized);
	if (Normalized.StartsWith(TEXT("//")))
	{
		TArray<FString> Components;
		Normalized.ParseIntoArray(Components, TEXT("/"));
		return Components.Num() >= 2 ? FString::Printf(TEXT("//%s/%s"), *Components[0], *Components[1]) : Normalized;
	}

#if PLATFORM_UNIX || PLATFORM_MAC
	if (Normalized.StartsWith(TEXT("/")))
	{
		// Every rooted path shares the "/" prefix, so find the mount point: the highest ancestor on the same device
		while (Normalized.Len() > 1 && Normalized.EndsWith(TEXT("/")))
		{
			Normalized.LeftChopInline(1);
		}
		struct stat PathStat;
		if (stat(TCHAR_TO_UTF8(*Normalized), &PathStat) != 0)
		{
			// Keep unknown paths apart rather than risk merging different mounts
			return Normalized;
		}
		FString MountPoint = Normalized;
		while (MountPoint.Len() > 1)
		{
			FString Parent = FPaths::GetPath(MountPoint);
			if (Parent.IsEmpty())
			{
				Parent = TEXT("/");
			}
			struct stat ParentStat;
			if (stat(TCHAR_TO_UTF8(*Parent), &ParentStat) != 0 || ParentStat.st_dev != PathStat.st_dev)
			{
				break;
			}
			MountPoint = MoveTemp(Parent);
		}
		return MountPoint;
	}
#endif

	int32 FirstSlash = INDEX_NONE;
	if (!Normalized.FindChar(TEXT('/'), FirstSlash))
	{
		return Normalized;
	}
	return FirstSlash == 0 ? FString(TEXT("/")) : Normalized.Left(FirstSlash);
}

FString FBuildDownloadSpaceEstimator::FormatSize(uint64 SizeInBytes)
{
	if (SizeInBytes < 1024)
	{
		return FString::Printf(TEXT("%llu B"), SizeInBytes);
	}

	const TCHAR* Suffix;
	double Value;
	int32 FractionalDigits;

	if (SizeInBytes < 1024ull * 1024)
	{
		Value = (double)SizeInBytes / 1024.0;
		Suffix = TEXT("KB");
		FractionalDigits = 1;
	}
	else if (SizeInBytes < 1024ull * 1024 * 1024)
	{
		Value = (double)SizeInBytes / (1024.0 * 1024.0);
		Suffix = TEXT("MB");
		FractionalDigits = 1;
	}
	else
	{
		Value = (double)SizeInBytes / (1024.0 * 1024.0 * 1024.0);
		Suffix = TEXT("GB");
		FractionalDigits = 2;
	}

	const FCulturePtr LocaleCulture = FInternationalization::Get().GetCulture(FPlatformMisc::GetDefaultLocale());
	const FNumberFormattingOptions Options = FNumberFormattingOptions()
		.SetUseGrouping(false)
		.SetMinimumFractionalDigits(FractionalDigits)
		.SetMaximumFractionalDigits(FractionalDigits);

	return FText::AsNumber(Value, &Options, LocaleCulture).ToString() + TEXT(" ") + Suffix;
}
