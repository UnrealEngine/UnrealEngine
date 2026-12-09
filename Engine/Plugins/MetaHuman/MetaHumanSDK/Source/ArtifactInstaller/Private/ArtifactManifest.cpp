// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ArtifactManifest.h"
#include "Containers/StringConv.h"
#include "Internationalization/TextChar.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"

FArtifactManifestEntry::FArtifactManifestEntry() = default;
FArtifactManifestEntry::~FArtifactManifestEntry() = default;
FArtifactManifestEntry::FArtifactManifestEntry(const FArtifactManifestEntry&) = default;
FArtifactManifestEntry::FArtifactManifestEntry(FArtifactManifestEntry&&) = default;
FArtifactManifestEntry& FArtifactManifestEntry::operator=(const FArtifactManifestEntry&) = default;
FArtifactManifestEntry& FArtifactManifestEntry::operator=(FArtifactManifestEntry&&) = default;

namespace
{
	bool IsPending(const FString& Text) { return Text == TEXT("<ITEM_ID_PENDING>") || Text == TEXT("<VERSION_PENDING>"); }

	bool HasEmbeddedNull(const FString& Text)
	{
		for (int32 Index = 0; Index < Text.Len(); ++Index)
		{
			if (Text[Index] == 0) { return true; }
		}
		return false;
	}

	bool IsReservedDeviceComponent(const FString& Component)
	{
		int32 DotIndex;
		const FString Stem = Component.FindChar(TEXT('.'), DotIndex) ? Component.Left(DotIndex) : Component;
		if (Stem.Equals(TEXT("CON"), ESearchCase::IgnoreCase) || Stem.Equals(TEXT("PRN"), ESearchCase::IgnoreCase)
			|| Stem.Equals(TEXT("AUX"), ESearchCase::IgnoreCase) || Stem.Equals(TEXT("NUL"), ESearchCase::IgnoreCase)
			|| Stem.Equals(TEXT("CLOCK$"), ESearchCase::IgnoreCase)) { return true; }
		return Stem.Len() == 4 && ((Stem[3] >= TEXT('1') && Stem[3] <= TEXT('9'))
			|| Stem[3] == static_cast<TCHAR>(0x00b9) || Stem[3] == static_cast<TCHAR>(0x00b2) || Stem[3] == static_cast<TCHAR>(0x00b3))
			&& (Stem.StartsWith(TEXT("COM"), ESearchCase::IgnoreCase) || Stem.StartsWith(TEXT("LPT"), ESearchCase::IgnoreCase));
	}

	bool IsValidDestinationPath(const FString& Filename)
	{
		// Check the full stored length before calling null-terminated string helpers.
		for (int32 Index = 0; Index < Filename.Len(); ++Index)
		{
			const uint32 CodeUnit = static_cast<uint32>(Filename[Index]);
			if (CodeUnit < 0x20 || CodeUnit == 0x7f || !StringConv::IsValidCodepoint(CodeUnit)) { return false; }
			if (StringConv::IsHighSurrogate(CodeUnit))
			{
				// UTF-32 conversion treats even paired surrogate units as invalid.
				if (sizeof(TCHAR) != 2 || Index + 1 >= Filename.Len() || !StringConv::IsLowSurrogate(Filename[Index + 1])) { return false; }
				++Index;
			}
			else if (StringConv::IsLowSurrogate(CodeUnit)) { return false; }
		}
		if (!Filename.StartsWith(TEXT("/"))
			|| Filename.EndsWith(TEXT("/")) || Filename.Contains(TEXT("\\")) || Filename.Contains(TEXT(":")))
		{
			return false;
		}
		TArray<FString> Components;
		Filename.Mid(1).ParseIntoArray(Components, TEXT("/"), false);
		if (Components.Num() < 2) { return false; }
		const FString InvalidChars = FPaths::GetInvalidFileSystemChars();
		for (const FString& Component : Components)
		{
			if (Component.IsEmpty() || Component.EndsWith(TEXT(".")) || Component.EndsWith(TEXT(" "))
				|| IsReservedDeviceComponent(Component)) { return false; }
			for (TCHAR Char : Component)
			{
				int32 Index;
				if (InvalidChars.FindChar(Char, Index)) { return false; }
			}
		}
		return true;
	}

	FString PortablePathKey(const FString& Path)
	{
		FString Key;
		Key.Reserve(Path.Len());
		for (int32 Index = 0; Index < Path.Len();)
		{
			int32 Length = 1;
			const UTF32CHAR Codepoint = FTextChar::GetCodepoint(*Path + Index, &Length);
#if !UE_ENABLE_ICU
			// The legacy implementation truncates supplementary codepoints to TCHAR.
			const UTF32CHAR Upper = Codepoint > 0xffff ? Codepoint : FTextChar::ToUpper(Codepoint);
#else
			const UTF32CHAR Upper = FTextChar::ToUpper(Codepoint);
#endif
			if (sizeof(TCHAR) == 4 && Upper > 0xffff && Upper <= 0x10ffff)
			{
				Key.AppendChar(static_cast<TCHAR>(Upper));
			}
			else if (!FTextChar::AppendCodepointToString(Upper, Key))
			{
				// Preserve accepted code units if conversion fails.
				for (int32 Offset = 0; Offset < Length; ++Offset) { Key.AppendChar(Path[Index + Offset]); }
			}
			Index += Length;
		}
		return Key;
	}

	bool HasDownloaderPartSuffix(const FString& Filename)
	{
		constexpr int32 HashLength = 8;
		constexpr int32 SuffixLength = 1 + HashLength + 5; // .<hash>.part
		if (Filename.Len() < SuffixLength || !Filename.EndsWith(TEXT(".part"), ESearchCase::IgnoreCase)
			|| Filename[Filename.Len() - SuffixLength] != TEXT('.'))
		{
			return false;
		}
		for (int32 Index = Filename.Len() - SuffixLength + 1; Index < Filename.Len() - 5; ++Index)
		{
			const TCHAR Char = Filename[Index];
			if (!((Char >= TEXT('0') && Char <= TEXT('9')) || (Char >= TEXT('a') && Char <= TEXT('f'))
				|| (Char >= TEXT('A') && Char <= TEXT('F')))) { return false; }
		}
		return true;
	}

	bool HasDownloaderReservedComponent(const FString& Path, bool bPart)
	{
		TArray<FString> Components;
		Path.ParseIntoArray(Components, TEXT("/"), true);
		for (const FString& Component : Components)
		{
			if (bPart ? HasDownloaderPartSuffix(Component) : Component.EndsWith(TEXT(".artifact"), ESearchCase::IgnoreCase))
			{
				return true;
			}
		}
		return false;
	}
}

bool UArtifactManifest::ValidateFile(const FArtifactManifestEntry& File, FString& OutError, bool bProduction)
{
	OutError.Reset();
	if (HasEmbeddedNull(File.ItemId))
	{
		OutError = TEXT("ItemId cannot contain embedded NUL characters.");
	}
	else if (File.ItemId.IsEmpty() || (bProduction && IsPending(File.ItemId)))
	{
		OutError = TEXT("ItemId must be nonempty (pending identifiers are authoring-only).");
	}
	else if (HasEmbeddedNull(File.Version))
	{
		OutError = TEXT("Version cannot contain embedded NUL characters.");
	}
	else if (File.Version.IsEmpty() || (bProduction && IsPending(File.Version)))
	{
		OutError = TEXT("Version must be nonempty (pending versions are authoring-only).");
	}
	else if (!IsValidDestinationPath(File.DestinationPath))
	{
		OutError = TEXT("DestinationPath must be a normalized mount path with a file, valid Unicode and portable filesystem characters; components cannot be reserved device names or end in a dot or space.");
	}
	else if (HasDownloaderReservedComponent(File.DestinationPath, false))
	{
		OutError = TEXT("DestinationPath components cannot end in .artifact; this suffix is reserved for downloader records.");
	}
	else if (HasDownloaderReservedComponent(File.DestinationPath, true))
	{
		OutError = TEXT("DestinationPath components cannot end in .<8 hex>.part; this suffix is reserved for downloader staging files.");
	}
	else if ((File.DestinationPath.EndsWith(TEXT(".uasset"), ESearchCase::IgnoreCase)
		|| File.DestinationPath.EndsWith(TEXT(".umap"), ESearchCase::IgnoreCase))
		&& !(File.DestinationPath.EndsWith(TEXT(".uasset"), ESearchCase::CaseSensitive)
			|| File.DestinationPath.EndsWith(TEXT(".umap"), ESearchCase::CaseSensitive)))
	{
		OutError = TEXT("DestinationPath package extensions must use lowercase .uasset or .umap.");
	}
	else if ((File.DestinationPath.EndsWith(TEXT(".uasset"), ESearchCase::CaseSensitive)
		|| File.DestinationPath.EndsWith(TEXT(".umap"), ESearchCase::CaseSensitive))
		&& !FPackageName::IsValidTextForLongPackageName(FPaths::GetBaseFilename(File.DestinationPath, false)))
	{
		OutError = TEXT("DestinationPath must have valid package name characters for .uasset and .umap files.");
	}
	return OutError.IsEmpty();
}

bool UArtifactManifest::Validate(TArray<FString>& OutErrors, bool bProduction) const
{
	OutErrors.Reset();
	if (Entries.IsEmpty()) { OutErrors.Add(TEXT("Entries must not be empty.")); }
	TSet<FString> Seen;
	TSet<FString> SeenAssetPackages;
	TSet<FString> SeenMapPackages;
	for (const FArtifactManifestEntry& File : Entries)
	{
		FString Error;
		if (!ValidateFile(File, Error, bProduction)) { OutErrors.Add(File.DestinationPath + TEXT(": ") + Error); }
		// Invalid paths can contain embedded NULs; do not pass them to codepoint helpers.
		if (!IsValidDestinationPath(File.DestinationPath)) { continue; }
		const FString Key = PortablePathKey(File.DestinationPath);
		if (Seen.Contains(Key)) { OutErrors.Add(TEXT("Duplicate destination path: ") + File.DestinationPath); }
		for (const FString& Previous : Seen)
		{
			if (Key.StartsWith(Previous + TEXT("/"), ESearchCase::CaseSensitive)
				|| Previous.StartsWith(Key + TEXT("/"), ESearchCase::CaseSensitive))
			{
				OutErrors.Add(TEXT("File and ancestor destination paths overlap: ") + Previous + TEXT(" and ") + File.DestinationPath);
				break;
			}
		}
		Seen.Add(Key);
		const bool bAsset = File.DestinationPath.EndsWith(TEXT(".uasset"), ESearchCase::IgnoreCase);
		const bool bMap = File.DestinationPath.EndsWith(TEXT(".umap"), ESearchCase::IgnoreCase);
		if (bAsset || bMap)
		{
			const FString PackageKey = PortablePathKey(FPaths::GetBaseFilename(File.DestinationPath, false));
			if ((bAsset ? SeenMapPackages : SeenAssetPackages).Contains(PackageKey))
			{
				OutErrors.Add(TEXT("Duplicate package destination: ") + File.DestinationPath);
			}
			(bAsset ? SeenAssetPackages : SeenMapPackages).Add(PackageKey);
		}
	}
	return OutErrors.IsEmpty();
}
