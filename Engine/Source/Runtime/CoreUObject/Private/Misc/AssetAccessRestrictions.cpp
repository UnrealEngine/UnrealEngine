// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AssetAccessRestrictions.h"

#include "Async/Mutex.h"
#include "Async/ParallelFor.h"
#include "Async/SharedLock.h"
#include "Async/SharedMutex.h"
#include "Async/UniqueLock.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Char.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Optional.h"
#include "Misc/PathViews.h"
#include "Misc/Paths.h"
#include "Misc/StringBuilder.h"
#include "String/ParseLines.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Package.h"

#include <atomic>

TDelegate<bool(FName /*MountPoint*/)> UE::AssetAccessRestrictions::IsMountPointAllowedToReferenceEpicInternalAssets;

TDelegate<bool(FName, FName)> UE::AssetAccessRestrictions::IsMountPointAllowedToReferencePrivateAssetsFromOverride;

#if WITH_EDITOR
std::atomic<bool> UE::AssetAccessRestrictions::Private::GHasPackageAccessSpecifierOverrides = false;

namespace UE::AssetAccessRestrictions::Private
{
	struct FPackageAccessSpecifierOverrides
	{
		UE::FSharedMutex Lock;
		TMap<FName, EAssetAccessSpecifier> PackageAccessSpecifiers;
	};

	static FPackageAccessSpecifierOverrides& GetPackageAccessSpecifierOverrides()
	{
		static FPackageAccessSpecifierOverrides Instance;
		return Instance;
	}

	// Lock-free filter of the packages that may have an override, so queries for every other package don't contend for the lock.
	// Bits are only ever set, so a removed override just costs its package a lookup under the lock.
	// Two bits per package in 2^21 bits (256 KB) keep false positives around 1% with 100k overrides.
	static constexpr uint32 OverrideFilterBitsLog2 = 21;
	static std::atomic<uint64> GOverrideFilter[(1u << OverrideFilterBitsLog2) / 64];

	/** The package name's hash, computed once per query for both the filter and the overrides map */
	struct FOverrideHash
	{
		uint32 Hash;
		uint32 FilterBits[2];

		explicit FOverrideHash(FName PackageName)
			: Hash(GetTypeHash(PackageName))
		{
			// The second filter bit uses the high bits of a multiplicative rehash, so it is independent of the first
			FilterBits[0] = Hash & ((1u << OverrideFilterBitsLog2) - 1);
			FilterBits[1] = (Hash * 0x9E3779B9u) >> (32 - OverrideFilterBitsLog2);
		}
	};

	static bool MayHaveOverride(const FOverrideHash& OverrideHash)
	{
		for (const uint32 Bit : OverrideHash.FilterBits)
		{
			if ((GOverrideFilter[Bit / 64].load(std::memory_order_acquire) & (uint64(1) << (Bit % 64))) == 0)
			{
				return false;
			}
		}
		return true;
	}

	static void AddToOverrideFilter(const FOverrideHash& OverrideHash)
	{
		for (const uint32 Bit : OverrideHash.FilterBits)
		{
			GOverrideFilter[Bit / 64].fetch_or(uint64(1) << (Bit % 64), std::memory_order_release);
		}
	}

	/** Returns the access that its override gives a package without an access specifier flag, if any */
	static TOptional<EAssetAccessSpecifier> FindPackageAccessSpecifierOverride(FName PackageName, uint32 PackageFlags)
	{
		// Compiled-in and runtime generated packages (eg, generated Verse packages) never get an access specifier flag, and must stay public.
		// Cooked packages already have the access they were cooked with as a flag, which cooked builds also read, so an override must not contradict it.
		if ((PackageFlags & (PKG_CompiledIn | PKG_RuntimeGenerated | PKG_Cooked)) != 0 || !GHasPackageAccessSpecifierOverrides.load(std::memory_order_acquire))
		{
			return {};
		}

		const FOverrideHash OverrideHash(PackageName);
		if (!MayHaveOverride(OverrideHash))
		{
			return {};
		}

		FPackageAccessSpecifierOverrides& Overrides = GetPackageAccessSpecifierOverrides();
		UE::TSharedLock ReadLock(Overrides.Lock);
		if (const EAssetAccessSpecifier* PackageAccessSpecifier = Overrides.PackageAccessSpecifiers.FindByHash(OverrideHash.Hash, PackageName))
		{
			return *PackageAccessSpecifier;
		}
		return {};
	}
}
#endif // WITH_EDITOR

bool UE::AssetAccessRestrictions::IsMountPointAllowedToReferencePrivateAssetsFrom(FName MountPoint, FName ReferencedMountPoint)
{
	// Identical mount points MUST allow direct references, so the override isn't allowed to prevent this
	if (MountPoint == ReferencedMountPoint)
	{
		return true;
	}

	if (IsMountPointAllowedToReferencePrivateAssetsFromOverride.IsBound())
	{
		return IsMountPointAllowedToReferencePrivateAssetsFromOverride.Execute(MountPoint, ReferencedMountPoint);
	}

	return false;
}

namespace UE::AssetAccessRestrictions::Private
{
	/** Applies several maps of overrides under one lock, as loading many overrides files would otherwise contend for it */
	static void SetPackageAccessSpecifierOverrides(TConstArrayView<const TMap<FName, EAssetAccessSpecifier>*> PackageAccessSpecifierMaps)
	{
#if WITH_EDITOR
		int32 NumPackageAccessSpecifiers = 0;
		for (const TMap<FName, EAssetAccessSpecifier>* PackageAccessSpecifiers : PackageAccessSpecifierMaps)
		{
			NumPackageAccessSpecifiers += PackageAccessSpecifiers->Num();
		}

		FPackageAccessSpecifierOverrides& Overrides = GetPackageAccessSpecifierOverrides();
		UE::TUniqueLock WriteLock(Overrides.Lock);
		Overrides.PackageAccessSpecifiers.Reserve(Overrides.PackageAccessSpecifiers.Num() + NumPackageAccessSpecifiers);
		for (const TMap<FName, EAssetAccessSpecifier>* PackageAccessSpecifiers : PackageAccessSpecifierMaps)
		{
			for (const TPair<FName, EAssetAccessSpecifier>& PackageAccessSpecifier : *PackageAccessSpecifiers)
			{
				// Unflagged packages are already Public
				if (PackageAccessSpecifier.Value == EAssetAccessSpecifier::Public)
				{
					Overrides.PackageAccessSpecifiers.Remove(PackageAccessSpecifier.Key);
				}
				else
				{
					// The filter is updated first, so a query never misses an override that is already in the map
					AddToOverrideFilter(FOverrideHash(PackageAccessSpecifier.Key));
					Overrides.PackageAccessSpecifiers.Add(PackageAccessSpecifier.Key, PackageAccessSpecifier.Value);
				}
			}
		}
		GHasPackageAccessSpecifierOverrides.store(!Overrides.PackageAccessSpecifiers.IsEmpty(), std::memory_order_release);
#endif // WITH_EDITOR
	}
}

void UE::AssetAccessRestrictions::SetPackageAccessSpecifierOverrides(const TMap<FName, EAssetAccessSpecifier>& PackageAccessSpecifiers)
{
	Private::SetPackageAccessSpecifierOverrides({ &PackageAccessSpecifiers });
}

void UE::AssetAccessRestrictions::Private::RemovePackageAccessSpecifierOverride(FName PackageName)
{
#if WITH_EDITOR
	if (!GHasPackageAccessSpecifierOverrides.load(std::memory_order_acquire))
	{
		return;
	}

	const FOverrideHash OverrideHash(PackageName);
	if (MayHaveOverride(OverrideHash))
	{
		FPackageAccessSpecifierOverrides& Overrides = GetPackageAccessSpecifierOverrides();
		UE::TUniqueLock WriteLock(Overrides.Lock);
		Overrides.PackageAccessSpecifiers.RemoveByHash(OverrideHash.Hash, PackageName);
		GHasPackageAccessSpecifierOverrides.store(!Overrides.PackageAccessSpecifiers.IsEmpty(), std::memory_order_release);
	}
#endif // WITH_EDITOR
}

namespace UE::AssetAccessRestrictions::Private
{
	static FStringView AssetAccessSpecifierToOverrideString(EAssetAccessSpecifier AccessSpecifier)
	{
		switch (AccessSpecifier)
		{
		case EAssetAccessSpecifier::Private:
			return TEXTVIEW("Private");
		case EAssetAccessSpecifier::Public:
			return TEXTVIEW("Public");
		case EAssetAccessSpecifier::EpicInternal:
			return TEXTVIEW("EpicInternal");
		default:
			return FStringView();
		}
	}

	static bool TryParseOverrideAssetAccessSpecifier(FStringView String, EAssetAccessSpecifier& OutAccessSpecifier)
	{
		for (const EAssetAccessSpecifier AccessSpecifier : { EAssetAccessSpecifier::Private, EAssetAccessSpecifier::Public, EAssetAccessSpecifier::EpicInternal })
		{
			if (String.Equals(AssetAccessSpecifierToOverrideString(AccessSpecifier), ESearchCase::IgnoreCase))
			{
				OutAccessSpecifier = AccessSpecifier;
				return true;
			}
		}
		return false;
	}
}

bool UE::AssetAccessRestrictions::ParsePackageAccessSpecifierOverrides(FStringView MountPoint, FStringView Text, TMap<FName, EAssetAccessSpecifier>& OutPackageAccessSpecifiers, TArray<FString>& OutErrors)
{
	const int32 NumErrors = OutErrors.Num();
	int32 LineNumber = 0;
	TStringBuilder<256> PackageNameBuilder;
	UE::String::ParseLines(Text, [MountPoint, &OutPackageAccessSpecifiers, &OutErrors, &LineNumber, &PackageNameBuilder](FStringView Line)
	{
		++LineNumber;
		if (Line.IsEmpty() || Line.StartsWith(TEXT('#')))
		{
			return;
		}

		int32 SeparatorIndex = 0;
		while (SeparatorIndex < Line.Len() && !FChar::IsWhitespace(Line[SeparatorIndex]))
		{
			++SeparatorIndex;
		}
		const FStringView RelativePackagePath = Line.Left(SeparatorIndex);
		const FStringView AccessSpecifierString = Line.RightChop(SeparatorIndex).TrimStart();

		EAssetAccessSpecifier AccessSpecifier = EAssetAccessSpecifier::Count;
		int32 ExtensionIndex = INDEX_NONE;
		if (RelativePackagePath.StartsWith(TEXT('/')) || RelativePackagePath.EndsWith(TEXT('/')) || RelativePackagePath.FindChar(TEXT('.'), ExtensionIndex))
		{
			OutErrors.Add(FString::Printf(TEXT("Line %d: '%.*s' must be a package path relative to its mount point, without leading or trailing slashes or an extension"),
				LineNumber, RelativePackagePath.Len(), RelativePackagePath.GetData()));
			return;
		}
		if (!Private::TryParseOverrideAssetAccessSpecifier(AccessSpecifierString, AccessSpecifier))
		{
			OutErrors.Add(FString::Printf(TEXT("Line %d: '%.*s' is not Private, Public or EpicInternal"),
				LineNumber, AccessSpecifierString.Len(), AccessSpecifierString.GetData()));
			return;
		}

		PackageNameBuilder.Reset();
		PackageNameBuilder << TEXT('/') << MountPoint << TEXT('/') << RelativePackagePath;
		const FName PackageName(PackageNameBuilder.ToView());
		if (const EAssetAccessSpecifier* ExistingAccessSpecifier = OutPackageAccessSpecifiers.Find(PackageName))
		{
			if (*ExistingAccessSpecifier != AccessSpecifier)
			{
				OutErrors.Add(FString::Printf(TEXT("Line %d: '%.*s' is already listed with a different access specifier"),
					LineNumber, RelativePackagePath.Len(), RelativePackagePath.GetData()));
			}
			return;
		}
		OutPackageAccessSpecifiers.Add(PackageName, AccessSpecifier);
	}, UE::String::EParseLinesOptions::Trim);

	return OutErrors.Num() == NumErrors;
}

FString UE::AssetAccessRestrictions::FormatPackageAccessSpecifierOverrides(FStringView MountPoint, const TMap<FName, EAssetAccessSpecifier>& PackageAccessSpecifiers)
{
	TStringBuilder<64> MountPointPrefix;
	MountPointPrefix << TEXT('/') << MountPoint << TEXT('/');

	TArray<TPair<FString, EAssetAccessSpecifier>> Lines;
	Lines.Reserve(PackageAccessSpecifiers.Num());
	for (const TPair<FName, EAssetAccessSpecifier>& PackageAccessSpecifier : PackageAccessSpecifiers)
	{
		FString PackageName = PackageAccessSpecifier.Key.ToString();
		if (PackageName.StartsWith(MountPointPrefix.ToView()) && !Private::AssetAccessSpecifierToOverrideString(PackageAccessSpecifier.Value).IsEmpty())
		{
			Lines.Emplace(PackageName.RightChop(MountPointPrefix.Len()), PackageAccessSpecifier.Value);
		}
	}

	// Ordinal sorting keeps the output stable across machines, so each change is a minimal line diff
	Lines.Sort([](const TPair<FString, EAssetAccessSpecifier>& Left, const TPair<FString, EAssetAccessSpecifier>& Right)
	{
		return Left.Key.Compare(Right.Key, ESearchCase::CaseSensitive) < 0;
	});

	FString Result;
	for (const TPair<FString, EAssetAccessSpecifier>& Line : Lines)
	{
		Result += Line.Key;
		Result += TEXT(' ');
		Result += Private::AssetAccessSpecifierToOverrideString(Line.Value);
		Result += TEXT('\n');
	}
	return Result;
}

EAssetAccessSpecifier UE::AssetAccessRestrictions::Private::GetDefaultAssetAccessSpecifier(FName PackageName, uint32 PackageFlags)
{
#if WITH_EDITOR
	if (const TOptional<EAssetAccessSpecifier> AccessSpecifierOverride = FindPackageAccessSpecifierOverride(PackageName, PackageFlags))
	{
		return AccessSpecifierOverride.GetValue();
	}
#endif // WITH_EDITOR

	// Packages saved before access specifiers existed have no access specifier flag, and must remain public
	return EAssetAccessSpecifier::Public;
}

int32 UE::AssetAccessRestrictions::RemovePackageAccessSpecifierOverrides(FStringView MountPoint, FStringView Text, const TSet<FName>& PackageNames, FString& OutText)
{
	OutText.Reset(Text.Len());
	int32 NumRemoved = 0;
	TStringBuilder<256> PackageNameBuilder;
	while (!Text.IsEmpty())
	{
		// Split off one line with its terminator (CRLF, CR or LF), so kept lines are copied unchanged
		int32 LineLen = 0;
		while (LineLen < Text.Len() && Text[LineLen] != TEXT('\r') && Text[LineLen] != TEXT('\n'))
		{
			++LineLen;
		}
		int32 LineWithTerminatorLen = LineLen;
		if (LineWithTerminatorLen < Text.Len() && Text[LineWithTerminatorLen] == TEXT('\r'))
		{
			++LineWithTerminatorLen;
		}
		if (LineWithTerminatorLen < Text.Len() && Text[LineWithTerminatorLen] == TEXT('\n'))
		{
			++LineWithTerminatorLen;
		}

		const FStringView Line = Text.Left(LineLen).TrimStart();
		bool bRemoveLine = false;
		if (!Line.IsEmpty() && !Line.StartsWith(TEXT('#')))
		{
			int32 SeparatorIndex = 0;
			while (SeparatorIndex < Line.Len() && !FChar::IsWhitespace(Line[SeparatorIndex]))
			{
				++SeparatorIndex;
			}

			PackageNameBuilder.Reset();
			PackageNameBuilder << TEXT('/') << MountPoint << TEXT('/') << Line.Left(SeparatorIndex);
			const FName PackageName(PackageNameBuilder.ToView(), FNAME_Find);
			bRemoveLine = !PackageName.IsNone() && PackageNames.Contains(PackageName);
		}

		if (bRemoveLine)
		{
			++NumRemoved;
		}
		else
		{
			OutText.Append(Text.Left(LineWithTerminatorLen));
		}
		Text.RightChopInline(LineWithTerminatorLen);
	}
	return NumRemoved;
}

FString UE::AssetAccessRestrictions::GetPackageAccessSpecifierOverridesFilename(FStringView PluginBaseDir)
{
	return FPaths::Combine(FString(PluginBaseDir), TEXT("Config"), TEXT("AssetAccessSpecifierOverrides.txt"));
}

namespace UE::AssetAccessRestrictions::Private
{
	/** An overrides file as this process last read or wrote it */
	struct FPackageAccessSpecifierOverridesFileState
	{
		FString Filename;
		FString Text;

		/** The overrides this process applied from the file, less those removed since, which are the only lines it may remove */
		TMap<FName, EAssetAccessSpecifier> PackageAccessSpecifiers;

		/**
		 * The file's timestamp and size (-1 for a missing file) when this process last read or wrote it, which tell whether it changed on disk since.
		 * Timestamps can have a precision of a second (eg, on Windows), so the size also catches a change of length made in the same second.
		 */
		FDateTime ModificationTime;
		int64 FileSize = -1;
	};

	/** Each overrides file is read on its first load, then again only by an edit that finds it changed on disk, so loads and edits start from its state here */
	struct FPackageAccessSpecifierOverridesFileStates
	{
		UE::FMutex Lock;
		TMap<FName, FPackageAccessSpecifierOverridesFileState> StatesByMountPoint;
	};

	static FPackageAccessSpecifierOverridesFileStates& GetPackageAccessSpecifierOverridesFileStates()
	{
		static FPackageAccessSpecifierOverridesFileStates Instance;
		return Instance;
	}

	static void StatPackageAccessSpecifierOverridesFile(const FString& Filename, FDateTime& OutModificationTime, int64& OutFileSize)
	{
		const FFileStatData StatData = FPlatformFileManager::Get().GetPlatformFile().GetStatData(*Filename);
		const bool bFileExists = StatData.bIsValid && !StatData.bIsDirectory;
		OutModificationTime = bFileExists ? StatData.ModificationTime : FDateTime::MinValue();
		OutFileSize = bFileExists ? StatData.FileSize : -1;
	}

	/** The file is stat'd before it's read, so a change made while it's read is still seen as a change */
	static void ReadPackageAccessSpecifierOverridesFile(FPackageAccessSpecifierOverridesFileState& State)
	{
		StatPackageAccessSpecifierOverridesFile(State.Filename, State.ModificationTime, State.FileSize);
		State.Text.Reset();
		if (State.FileSize >= 0)
		{
			FFileHelper::LoadFileToString(State.Text, *State.Filename, FFileHelper::EHashOptions::None, FILEREAD_Silent);
		}
	}

	/**
	 * Reads the file again if it changed on disk (eg, synced) since this process last read or wrote it, so an edit doesn't undo the change,
	 * and returns whether it did. An unchanged file only costs a stat.
	 */
	static bool ReadPackageAccessSpecifierOverridesFileIfChanged(FPackageAccessSpecifierOverridesFileState& State)
	{
		FDateTime ModificationTime;
		int64 FileSize = -1;
		StatPackageAccessSpecifierOverridesFile(State.Filename, ModificationTime, FileSize);
		if (FileSize == State.FileSize && ModificationTime == State.ModificationTime)
		{
			return false;
		}

		ReadPackageAccessSpecifierOverridesFile(State);
		return true;
	}

	/**
	 * Lists PackageAccessSpecifiers, the overrides of the file as just read, and applies what changed since its overrides were last listed:
	 * the overrides of new and changed lines are applied, and those of removed lines are removed.
	 * The overrides of IgnoredPackageNames are left as they are, as the caller is removing their lines.
	 */
	static void ApplyPackageAccessSpecifierOverridesFileChange(FPackageAccessSpecifierOverridesFileState& State, const TMap<FName, EAssetAccessSpecifier>& PackageAccessSpecifiers,
		const TSet<FName>& IgnoredPackageNames)
	{
		TMap<FName, EAssetAccessSpecifier> ChangedPackageAccessSpecifiers;
		for (const TPair<FName, EAssetAccessSpecifier>& ListedPackageAccessSpecifier : State.PackageAccessSpecifiers)
		{
			if (!PackageAccessSpecifiers.Contains(ListedPackageAccessSpecifier.Key) && !IgnoredPackageNames.Contains(ListedPackageAccessSpecifier.Key))
			{
				ChangedPackageAccessSpecifiers.Add(ListedPackageAccessSpecifier.Key, EAssetAccessSpecifier::Public);
			}
		}
		for (const TPair<FName, EAssetAccessSpecifier>& PackageAccessSpecifier : PackageAccessSpecifiers)
		{
			const EAssetAccessSpecifier* ListedAccessSpecifier = State.PackageAccessSpecifiers.Find(PackageAccessSpecifier.Key);
			if ((!ListedAccessSpecifier || *ListedAccessSpecifier != PackageAccessSpecifier.Value) && !IgnoredPackageNames.Contains(PackageAccessSpecifier.Key))
			{
				ChangedPackageAccessSpecifiers.Add(PackageAccessSpecifier.Key, PackageAccessSpecifier.Value);
			}
		}

		if (!ChangedPackageAccessSpecifiers.IsEmpty())
		{
			SetPackageAccessSpecifierOverrides({ &ChangedPackageAccessSpecifiers });
		}
		State.PackageAccessSpecifiers = PackageAccessSpecifiers;
	}

	/** Writes Text to the file, or deletes it when bKeepFile is false, then records the file as it now is on disk */
	static EPackageAccessSpecifierOverridesFileResult WritePackageAccessSpecifierOverridesFile(FPackageAccessSpecifierOverridesFileState& State, FString&& Text, bool bKeepFile)
	{
		IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
		const bool bFileExists = PlatformFile.FileExists(*State.Filename);
		EPackageAccessSpecifierOverridesFileResult Result = EPackageAccessSpecifierOverridesFileResult::Unchanged;
		if (bFileExists || bKeepFile)
		{
			if (bFileExists && PlatformFile.IsReadOnly(*State.Filename) && !PlatformFile.SetReadOnly(*State.Filename, false))
			{
				return EPackageAccessSpecifierOverridesFileResult::Failed;
			}

			if (!bKeepFile)
			{
				if (!PlatformFile.DeleteFile(*State.Filename))
				{
					return EPackageAccessSpecifierOverridesFileResult::Failed;
				}
				Result = EPackageAccessSpecifierOverridesFileResult::Deleted;
			}
			else
			{
				if (!FFileHelper::SaveStringToFile(Text, *State.Filename, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
				{
					return EPackageAccessSpecifierOverridesFileResult::Failed;
				}
				Result = bFileExists ? EPackageAccessSpecifierOverridesFileResult::Modified : EPackageAccessSpecifierOverridesFileResult::Created;
			}
		}

		State.Text = bKeepFile ? MoveTemp(Text) : FString();
		StatPackageAccessSpecifierOverridesFile(State.Filename, State.ModificationTime, State.FileSize);
		return Result;
	}

	/**
	 * Reads the files this process hasn't read yet in parallel, then applies the overrides of every file at once while holding the lock of the file states,
	 * so the overrides in memory always match them. OutErrors receives the errors of each file, and OutPackageAccessSpecifiers (if set) their overrides.
	 */
	static void LoadPackageAccessSpecifierOverridesFiles(TConstArrayView<FPackageAccessSpecifierOverridesFile> Files, TArray<TArray<FString>>& OutErrors,
		TMap<FName, EAssetAccessSpecifier>* OutPackageAccessSpecifiers)
	{
		OutErrors.SetNum(Files.Num());

		FPackageAccessSpecifierOverridesFileStates& FileStates = GetPackageAccessSpecifierOverridesFileStates();
		TArray<int32> FileIndicesToRead;
		{
			UE::TUniqueLock Lock(FileStates.Lock);
			for (int32 FileIndex = 0; FileIndex < Files.Num(); ++FileIndex)
			{
				const FPackageAccessSpecifierOverridesFileState* State = FileStates.StatesByMountPoint.Find(FName(*Files[FileIndex].MountPoint));
				if (!State || State->Filename != Files[FileIndex].Filename)
				{
					FileIndicesToRead.Add(FileIndex);
				}
			}
		}

		TArray<FPackageAccessSpecifierOverridesFileState> ReadStates;
		ReadStates.SetNum(FileIndicesToRead.Num());
		ParallelFor(FileIndicesToRead.Num(), [Files, &FileIndicesToRead, &ReadStates, &OutErrors](int32 ReadIndex)
		{
			const int32 FileIndex = FileIndicesToRead[ReadIndex];
			FPackageAccessSpecifierOverridesFileState& State = ReadStates[ReadIndex];
			State.Filename = Files[FileIndex].Filename;
			ReadPackageAccessSpecifierOverridesFile(State);
			ParsePackageAccessSpecifierOverrides(Files[FileIndex].MountPoint, State.Text, State.PackageAccessSpecifiers, OutErrors[FileIndex]);
		});

		UE::TUniqueLock Lock(FileStates.Lock);
		for (int32 ReadIndex = 0; ReadIndex < FileIndicesToRead.Num(); ++ReadIndex)
		{
			// A file another thread loaded meanwhile keeps the state its overrides were applied from
			const FName MountPoint(*Files[FileIndicesToRead[ReadIndex]].MountPoint);
			const FPackageAccessSpecifierOverridesFileState* State = FileStates.StatesByMountPoint.Find(MountPoint);
			if (!State || State->Filename != ReadStates[ReadIndex].Filename)
			{
				FileStates.StatesByMountPoint.Add(MountPoint, MoveTemp(ReadStates[ReadIndex]));
			}
		}

		TArray<const TMap<FName, EAssetAccessSpecifier>*> PackageAccessSpecifierMaps;
		PackageAccessSpecifierMaps.Reserve(Files.Num());
		for (const FPackageAccessSpecifierOverridesFile& File : Files)
		{
			const TMap<FName, EAssetAccessSpecifier>& PackageAccessSpecifiers = FileStates.StatesByMountPoint.FindChecked(FName(*File.MountPoint)).PackageAccessSpecifiers;
			PackageAccessSpecifierMaps.Add(&PackageAccessSpecifiers);
			if (OutPackageAccessSpecifiers)
			{
				OutPackageAccessSpecifiers->Append(PackageAccessSpecifiers);
			}
		}
		SetPackageAccessSpecifierOverrides(PackageAccessSpecifierMaps);
	}
}

bool UE::AssetAccessRestrictions::LoadPackageAccessSpecifierOverridesFile(FStringView MountPoint, const FString& Filename, TMap<FName, EAssetAccessSpecifier>& OutPackageAccessSpecifiers, TArray<FString>& OutErrors)
{
	TArray<TArray<FString>> Errors;
	Private::LoadPackageAccessSpecifierOverridesFiles({ FPackageAccessSpecifierOverridesFile{ FString(MountPoint), Filename } }, Errors, &OutPackageAccessSpecifiers);
	const bool bParsedAll = Errors[0].IsEmpty();
	OutErrors.Append(MoveTemp(Errors[0]));
	return bParsedAll;
}

void UE::AssetAccessRestrictions::LoadPackageAccessSpecifierOverridesFiles(TConstArrayView<FPackageAccessSpecifierOverridesFile> Files, TArray<FString>& OutErrors)
{
	TArray<TArray<FString>> Errors;
	Private::LoadPackageAccessSpecifierOverridesFiles(Files, Errors, nullptr);
	for (int32 FileIndex = 0; FileIndex < Files.Num(); ++FileIndex)
	{
		for (const FString& Error : Errors[FileIndex])
		{
			OutErrors.Add(FString::Printf(TEXT("%s: %s"), *Files[FileIndex].Filename, *Error));
		}
	}
}

bool UE::AssetAccessRestrictions::IsPackageListedInPackageAccessSpecifierOverridesFile(FName PackageName)
{
	const FNameBuilder PackageNameBuilder(PackageName);
	const FName MountPoint(FPathViews::GetMountPointNameFromPath(PackageNameBuilder.ToView()), FNAME_Find);
	if (MountPoint.IsNone())
	{
		return false;
	}

	Private::FPackageAccessSpecifierOverridesFileStates& FileStates = Private::GetPackageAccessSpecifierOverridesFileStates();
	UE::TUniqueLock Lock(FileStates.Lock);
	const Private::FPackageAccessSpecifierOverridesFileState* State = FileStates.StatesByMountPoint.Find(MountPoint);
	return State && State->PackageAccessSpecifiers.Contains(PackageName);
}

UE::AssetAccessRestrictions::EPackageAccessSpecifierOverridesFileResult UE::AssetAccessRestrictions::UpdatePackageAccessSpecifierOverridesFile(FStringView MountPoint, const FString& Filename,
	const TMap<FName, EAssetAccessSpecifier>& PackageAccessSpecifiers, TArray<FString>& OutErrors)
{
	Private::FPackageAccessSpecifierOverridesFileStates& FileStates = Private::GetPackageAccessSpecifierOverridesFileStates();
	UE::TUniqueLock Lock(FileStates.Lock);
	Private::FPackageAccessSpecifierOverridesFileState& State = FileStates.StatesByMountPoint.FindOrAdd(FName(MountPoint));
	bool bFileRead = State.Filename != Filename;
	if (bFileRead)
	{
		State = Private::FPackageAccessSpecifierOverridesFileState();
		State.Filename = Filename;
		Private::ReadPackageAccessSpecifierOverridesFile(State);
	}
	else
	{
		bFileRead = Private::ReadPackageAccessSpecifierOverridesFileIfChanged(State);
	}

	TMap<FName, EAssetAccessSpecifier> Overrides;
	const bool bParsedAll = ParsePackageAccessSpecifierOverrides(MountPoint, State.Text, Overrides, OutErrors);
	if (bFileRead)
	{
		// As loaded by LoadPackageAccessSpecifierOverridesFile, so the overrides and a later load match the file even if this update fails
		Private::ApplyPackageAccessSpecifierOverridesFileChange(State, Overrides, {});
	}
	if (!bParsedAll)
	{
		return EPackageAccessSpecifierOverridesFileResult::Failed;
	}

	for (const TPair<FName, EAssetAccessSpecifier>& PackageAccessSpecifier : PackageAccessSpecifiers)
	{
		Overrides.Add(PackageAccessSpecifier.Key, PackageAccessSpecifier.Value);
	}
	// Unflagged packages are already Public
	for (TMap<FName, EAssetAccessSpecifier>::TIterator It = Overrides.CreateIterator(); It; ++It)
	{
		if (It.Value() == EAssetAccessSpecifier::Public)
		{
			It.RemoveCurrent();
		}
	}

	EPackageAccessSpecifierOverridesFileResult Result = EPackageAccessSpecifierOverridesFileResult::Unchanged;
	FString NewText = FormatPackageAccessSpecifierOverrides(MountPoint, Overrides);
	if (!NewText.Equals(State.Text, ESearchCase::CaseSensitive))
	{
		const bool bKeepFile = !NewText.IsEmpty();
		Result = Private::WritePackageAccessSpecifierOverridesFile(State, MoveTemp(NewText), bKeepFile);
		if (Result == EPackageAccessSpecifierOverridesFileResult::Failed)
		{
			return Result;
		}
	}

	// The Public values remove the overrides that the file no longer lists
	Private::SetPackageAccessSpecifierOverrides({ &PackageAccessSpecifiers, &Overrides });
	State.PackageAccessSpecifiers = MoveTemp(Overrides);
	return Result;
}

UE::AssetAccessRestrictions::EPackageAccessSpecifierOverridesFileResult UE::AssetAccessRestrictions::RemovePackageAccessSpecifierOverridesFromFile(FStringView MountPoint, const FString& Filename, const TSet<FName>& PackageNames)
{
	Private::FPackageAccessSpecifierOverridesFileStates& FileStates = Private::GetPackageAccessSpecifierOverridesFileStates();
	UE::TUniqueLock Lock(FileStates.Lock);
	Private::FPackageAccessSpecifierOverridesFileState* State = FileStates.StatesByMountPoint.Find(FName(MountPoint, FNAME_Find));
	if (!State || State->Filename != Filename)
	{
		return EPackageAccessSpecifierOverridesFileResult::Unchanged;
	}

	TSet<FName> ListedPackageNames;
	for (const FName PackageName : PackageNames)
	{
		if (State->PackageAccessSpecifiers.Contains(PackageName))
		{
			ListedPackageNames.Add(PackageName);
		}
	}
	if (ListedPackageNames.IsEmpty())
	{
		return EPackageAccessSpecifierOverridesFileResult::Unchanged;
	}

	if (Private::ReadPackageAccessSpecifierOverridesFileIfChanged(*State))
	{
		// The caller handles the overrides of the packages whose lines it removes, eg, a saved package replaced its override with a flag
		TMap<FName, EAssetAccessSpecifier> Overrides;
		TArray<FString> Errors;
		ParsePackageAccessSpecifierOverrides(MountPoint, State->Text, Overrides, Errors);
		Private::ApplyPackageAccessSpecifierOverridesFileChange(*State, Overrides, ListedPackageNames);
	}

	EPackageAccessSpecifierOverridesFileResult Result = EPackageAccessSpecifierOverridesFileResult::Unchanged;
	FString NewText;
	if (RemovePackageAccessSpecifierOverrides(MountPoint, State->Text, ListedPackageNames, NewText) > 0)
	{
		// Lines that can't be parsed are kept for the user to fix, so any line that isn't blank or a comment keeps the file
		bool bHasLines = false;
		UE::String::ParseLines(NewText, [&bHasLines](FStringView Line)
		{
			bHasLines |= !Line.IsEmpty() && !Line.StartsWith(TEXT('#'));
		}, UE::String::EParseLinesOptions::Trim);
		Result = Private::WritePackageAccessSpecifierOverridesFile(*State, MoveTemp(NewText), bHasLines);
		if (Result == EPackageAccessSpecifierOverridesFileResult::Failed)
		{
			// Staying listed lets the next save of these packages try again
			return Result;
		}
	}

	for (const FName PackageName : ListedPackageNames)
	{
		State->PackageAccessSpecifiers.Remove(PackageName);
	}
	return Result;
}
