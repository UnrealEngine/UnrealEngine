// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubmitToolCoreUtils.h"

#include "Containers/StringConv.h"
#include "Internationalization/Regex.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Logging/SubmitToolLog.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManagerGeneric.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <ShlObj.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

#define LOCTEXT_NAMESPACE "FSubmitToolCoreUtils"

TMap<FString, TMap<bool, TSet<FString>>> FSubmitToolCoreUtils::HierarchyWildcardsCache;

FString FSubmitToolCoreUtils::GetLocalAppDataPath()
{
#if PLATFORM_WINDOWS
	FString LocalAppData = FPlatformMisc::GetEnvironmentVariable(TEXT("LOCALAPPDATA"));
	FPaths::NormalizeDirectoryName(LocalAppData);
#elif PLATFORM_MAC
	const FString LocalAppData = FPaths::Combine(FPlatformMisc::GetEnvironmentVariable(TEXT("HOME")), TEXT("Library"), TEXT("Application Support"));
#elif PLATFORM_LINUX
	const FString LocalAppData = FPaths::Combine(FPlatformMisc::GetEnvironmentVariable(TEXT("HOME")), TEXT(".local"), TEXT("share"));
#else
	static_assert(false);
#endif

	return LocalAppData;
}

void FSubmitToolCoreUtils::CopyDiagnosticFilesToClipboard(TConstArrayView<FString> Files)
{
#if PLATFORM_WINDOWS
	if (OpenClipboard(GetActiveWindow()))
	{
		verify(EmptyClipboard());
		HGLOBAL GlobalMem;
		SIZE_T RequiredSize = sizeof(DROPFILES) + sizeof(TCHAR);
		for (const FString& File : Files)
		{
			RequiredSize += (File.Len() * sizeof(TCHAR)) + sizeof(TCHAR);
		}
		GlobalMem = GlobalAlloc(GMEM_MOVEABLE, RequiredSize);
		check(GlobalMem);

		uint8* Data = (uint8*)GlobalLock(GlobalMem);
		DROPFILES* Drop = (DROPFILES*)Data;
		if (Drop == NULL)
		{
			UE_LOGF(LogSubmitTool, Error, "GlobalLock Failed with error code: %i", (uint32)GetLastError());
			GlobalFree(GlobalMem);
			return;
		}

		Drop->pFiles = sizeof(DROPFILES);
		Drop->fWide = 1;

		TCHAR* Dest = (TCHAR*)(Data + sizeof(DROPFILES));
		TCHAR* End = (TCHAR*)(Data + RequiredSize);
		for (const FString& File : Files)
		{
			FCString::Strncpy(Dest, *File, End - Dest);
			Dest += (File.Len() + 1);
		}

		if (SetClipboardData(CF_HDROP, GlobalMem) == NULL)
		{
			UE_LOGF(LogSubmitTool, Warning, "SetClipboardData failed with error code %i", (uint32)GetLastError());
			GlobalFree(GlobalMem);
			return;
		}

		GlobalUnlock(GlobalMem);

		verify(CloseClipboard());
	}
	else
	{
		UE_LOGF(LogSubmitTool, Warning, "OpenClipboard failed with error code %i", (uint32)GetLastError());
	}
#endif
}

bool FSubmitToolCoreUtils::AnyFileMatchesRegexPath(const FString& InRegexPath, const FString& InStreamRoot, const TArray<FSCFileRef>& InFiles)
{
	const FString RegexPat = InRegexPath.Replace(TEXT("$(StreamRoot)"), *InStreamRoot, ESearchCase::IgnoreCase);
	const FRegexPattern Pattern = FRegexPattern(RegexPat, ERegexPatternFlags::CaseInsensitive);

	for (const FSCFileRef& File : InFiles)
	{
		FRegexMatcher regex = FRegexMatcher(Pattern, File->GetDepotPath());
		if (regex.FindNext())
		{
			return true;
		}
	}

	return false;
}

const FString FSubmitToolCoreUtils::ShelfFingerprintVersion = TEXT("v1");

FString FSubmitToolCoreUtils::FormatShelfFingerprint(uint64 InFingerprint, int32 InFileCount)
{
	return FString::Printf(TEXT("%s:%016llX:%d"), *ShelfFingerprintVersion, InFingerprint, InFileCount);
}

bool FSubmitToolCoreUtils::TryParseShelfFingerprint(const FString& InPayload, uint64& OutFingerprint, int32& OutFileCount)
{
	// Anything FormatShelfFingerprint would not have written reads as unverifiable rather than as a
	// mismatch, so the whole shape is matched instead of each field being checked on its own. Strtoui64
	// and Atoi both stop at the first character they cannot read without reporting that they did.
	static const FRegexPattern Pattern(ShelfFingerprintVersion + TEXT(":([0-9a-f]{16}):([0-9]{1,9})"), ERegexPatternFlags::CaseInsensitive);

	FRegexMatcher Matcher(Pattern, InPayload);
	if (!Matcher.FindNext() || Matcher.GetMatchBeginning() != 0 || Matcher.GetMatchEnding() != InPayload.Len())
	{
		return false;
	}

	OutFingerprint = FCString::Strtoui64(*Matcher.GetCaptureGroup(1), nullptr, 16);
	OutFileCount = FCString::Atoi(*Matcher.GetCaptureGroup(2));
	return true;
}

bool FSubmitToolCoreUtils::TryHashShelfDigests(TConstArrayView<FSCFileRef> InShelvedFiles, uint64& OutFingerprint, int32& OutFileCount)
{
	uint64 Fingerprint = 0;
	int32 FileCount = 0;

	for (const FSCFileRef& File : InShelvedFiles)
	{
		// p4 reports no digest for a delete, so its path alone carries the change.
		const FString& ShelvedDigest = File->GetShelvedDigest();

		// Hashing a subset would come back as a mismatch for the wrong reason.
		if (!File->IsDeleted() && ShelvedDigest.IsEmpty())
		{
			return false;
		}

		// Depot path and digest case both vary between p4 commands, so fold the whole element.
		// Folded by hand because FString::ToLower and C# ToLowerInvariant disagree outside ASCII.
		FString Element = File->GetDepotPath() + ShelvedDigest;
		for (TCHAR& Char : Element)
		{
			if (Char >= TEXT('A') && Char <= TEXT('Z'))
			{
				Char = static_cast<TCHAR>(Char + (TEXT('a') - TEXT('A')));
			}
		}

		// UTF-8 rather than the native TCHAR bytes, to match what the C# side hashes.
		const auto ElementUtf8 = StringCast<UTF8CHAR>(*Element);

		FMD5 Md5;
		Md5.Update(reinterpret_cast<const uint8*>(ElementUtf8.Get()), ElementUtf8.Length());

		uint8 Hash[16];
		Md5.Final(Hash);

		uint64 Contribution;
		FMemory::Memcpy(&Contribution, Hash, sizeof(Contribution));

		// Wrapping uint64 addition commutes, which is what makes the order irrelevant.
		Fingerprint += Contribution;
		++FileCount;
	}

	OutFingerprint = Fingerprint;
	OutFileCount = FileCount;
	return true;
}

bool FSubmitToolCoreUtils::IsLoreWorkspace(const FString& InRootDir)
{
	if (InRootDir.IsEmpty())
	{
		return false;
	}

	// Same marker the editor's Lore source control provider reads (LoreSourceControlAPI.cpp): .lore is
	// the current directory, .urc the one older instances were created with.
	return FPaths::FileExists(FPaths::Combine(InRootDir, TEXT(".lore"), TEXT("config.toml")))
		|| FPaths::FileExists(FPaths::Combine(InRootDir, TEXT(".urc"), TEXT("config.toml")));
}

bool FSubmitToolCoreUtils::IsFileInHierarchy(const FString& InWildcard, const FString& InPath)
{
	HierarchyWildcardsCache.FindOrAdd(InWildcard);	
	for (const FString& PathWithFile : HierarchyWildcardsCache[InWildcard].FindOrAdd(true))
	{			
		if (FPaths::IsUnderDirectory(InPath, PathWithFile))
		{
			return true;
		}
	}
	
	FString CurrentDirectory = InPath;
	if (!FPaths::GetExtension(InPath).IsEmpty())
	{
		CurrentDirectory = FPaths::GetPath(InPath);
	}

	const TSet<FString>& NegativeDirectories = HierarchyWildcardsCache[InWildcard].FindOrAdd(false);
	TSet<FString> WalkedDirs;
	bool bFound = false;

	while (!CurrentDirectory.IsEmpty())
	{
		// If we have walked this part of the hierarchy before, we can stop going up since we've already done it from here
		if (NegativeDirectories.Contains(CurrentDirectory))
		{
			break;
		}

		WalkedDirs.Add(CurrentDirectory);

		if (IFileManager::Get().DirectoryExists(*CurrentDirectory))
		{
			TArray<FString> FilesInFolder;
			IFileManager::Get().FindFiles(FilesInFolder, *(CurrentDirectory / InWildcard), true, false);

			bFound = FilesInFolder.Num() != 0;
			if (bFound)
			{
				// Add only the directory with the file to the found cache since we will test the whole tree with IsUnderDirectory
				HierarchyWildcardsCache[InWildcard].FindOrAdd(true).Add(CurrentDirectory);
				UE_LOGF(LogSubmitToolDebug, Log, "File '%ls' found in directory '%ls' for wildcard '%ls'. Tested path: '%ls'", *FilesInFolder[0], *CurrentDirectory, *InWildcard, *InPath);
				break;
			}
		}

		CurrentDirectory = FPaths::GetPath(CurrentDirectory);
	}

	// If we didn't find matches, add the whole walked hierarchy to the not found cache since negative tests are done against the individual leafs
	if (!bFound)
	{
		HierarchyWildcardsCache[InWildcard].FindOrAdd(false).Append(WalkedDirs);
	}

	return bFound;
}

FString FSubmitToolCoreUtils::SectionToText(const FConfigSection& InSection)
{
	TArray<FString> Lines;
	for (const TPair<FName, FConfigValue>& Item : InSection.Array())
	{
		FString Value = Item.Value.GetValue();

		// If it's an array/map/struct, only quote the key; otherwise quote both key and value.
		if ((Value.IsNumeric() && !Value.Equals(TEXT("-"))) ||
			(Value.StartsWith(TEXT("(")) && Value.EndsWith(TEXT(")")) &&
			 !Item.Key.ToString().Contains(TEXT("Regex"), ESearchCase::IgnoreCase)))
		{
			Lines.Add(FString::Printf(TEXT("\"%s\"=%s"), *Item.Key.ToString(), *Item.Value.GetValue()));
		}
		else
		{
			Lines.Add(FString::Printf(TEXT("\"%s\"=\"%s\""), *Item.Key.ToString(), *Item.Value.GetValue()));
		}
	}

	return TEXT("(") + FString::Join(Lines, TEXT(",")) + TEXT(")");
}

#undef LOCTEXT_NAMESPACE
