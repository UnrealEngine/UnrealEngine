// Copyright Epic Games, Inc. All Rights Reserved.

#include "GatherTextManifestMerge.h"

#include "Algo/AllOf.h"
#include "Internationalization/InternationalizationManifest.h"
#include "LocTextHelper.h"
#include "Logging/StructuredLog.h"
#include "Misc/Char.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogGatherTextManifestMerge, Log, All);

namespace GatherTextManifestMerge
{
	static constexpr int32 LocalizationLogIdentifier = 304;
}

namespace UE::GatherText
{
	FContextOwner GetContextOwner(const FString& InSourceLocation, const FString& InSourceBasePath)
	{
		// An asset: an object path, which starts with the long package name (eg, /Mount/Path/Package.Object:SubObject.Property)
		auto GetAssetOwner = [](FStringView InObjectPath)
		{
			FContextOwner Owner;

			// The package name ends at the first '.', so this also ignores what follows the object path (eg, " [Script Bytecode]")
			const FStringView PackageName = FPackageName::ObjectPathToPackageName(InObjectPath);
			if (!FPackageName::IsValidLongPackageName(PackageName, /*bIncludeReadOnlyRoots*/true))
			{
				return Owner;
			}
			Owner.Type = FContextOwner::EType::Package;
			Owner.Name = FString(PackageName);
			return Owner;
		};

		// A source, ini or Verse file: a file path relative to the base path of the step that wrote it (eg, Source/Module/Private/File.cpp)
		auto GetFileOwner = [&InSourceBasePath](FStringView InFilePath)
		{
			FString Filename(InFilePath);
			if (FPaths::IsRelative(Filename))
			{
				Filename = InSourceBasePath / Filename;
			}

			FContextOwner Owner;
			Owner.Type = FContextOwner::EType::File;
			Owner.Name = FPaths::ConvertRelativePathToFull(MoveTemp(Filename));
			FPaths::NormalizeFilename(Owner.Name);
			return Owner;
		};

		// A file path that can't be resolved, as it isn't known what it's relative to (eg, a string table imported from a file)
		auto GetUnresolvedFileOwner = [](FStringView InFilePath)
		{
			FContextOwner Owner;
			Owner.Type = FContextOwner::EType::UnresolvedFile;
			Owner.Name = FString(InFilePath);
			return Owner;
		};

		// Where the location that follows a file path starts, or INDEX_NONE if there's none (a path that ends with other text in parentheses has no
		// location): a line number (eg, File.cpp(42)), or a range of numbers separated by commas (eg, File.verse(12,5,12,30), as Verse writes them)
		auto FindLocationStart = [](FStringView InFilePath) -> int32
		{
			if (InFilePath.EndsWith(TEXT(')')))
			{
				int32 LocationStart = INDEX_NONE;
				if (InFilePath.FindLastChar(TEXT('('), LocationStart))
				{
					const FStringView Location = InFilePath.Mid(LocationStart + 1, InFilePath.Len() - LocationStart - 2);
					if (!Location.IsEmpty() && FChar::IsDigit(Location[0]) && Algo::AllOf(Location, [](const TCHAR InChar) { return FChar::IsDigit(InChar) || InChar == TEXT(','); }))
					{
						return LocationStart;
					}
				}
			}
			return INDEX_NONE;
		};

		if (InSourceLocation.IsEmpty())
		{
			return FContextOwner();
		}

		// The asset step writes object paths, which start with a '/'
		if (InSourceLocation[0] == TEXT('/'))
		{
			return GetAssetOwner(InSourceLocation);
		}

		// The source and Verse steps write file paths relative to their base path, followed by the location of the text
		if (const int32 LocationStart = FindLocationStart(InSourceLocation); LocationStart != INDEX_NONE)
		{
			return GetFileOwner(FStringView(InSourceLocation).Left(LocationStart));
		}

		// A file path without a location may not be relative to the base path (eg, the source step writes the file of a string table imported
		// from a file relative to a content directory, which one isn't recorded)
		return GetUnresolvedFileOwner(InSourceLocation);
	}

	void MergePreviousManifest(const FLocTextHelper& InPreviousManifestHelper, const FString& InSourceBasePath, const FPreviousManifestOwners& InOwners, FLocTextHelper& InOutManifestHelper, FMergePreviousManifestStats& OutStats)
	{
		OutStats = FMergePreviousManifestStats();

		// The files that can't be resolved, but were gathered again: what writes them gathers them in full (eg, a string table imported again
		// has all its rows), so their previous text is replaced. They're found in the new manifest, as the gather steps can't tell them.
		TSet<FString> GatheredUnresolvedFiles;
		InOutManifestHelper.EnumerateSourceTexts([&InSourceBasePath, &GatheredUnresolvedFiles](TSharedRef<FManifestEntry> InEntry)
		{
			for (const FManifestContext& Context : InEntry->Contexts)
			{
				if (FContextOwner Owner = GetContextOwner(Context.SourceLocation, InSourceBasePath); Owner.Type == FContextOwner::EType::UnresolvedFile)
				{
					GatheredUnresolvedFiles.Add(MoveTemp(Owner.Name));
				}
			}
			return true;
		}, /*InCheckDependencies*/false);

		// The source locations that are logged as unknown, so that each is only logged once
		TSet<FString> UnknownSourceLocations;

		auto ShouldKeepContext = [&InSourceBasePath, &InOwners, &GatheredUnresolvedFiles, &UnknownSourceLocations](const FManifestContext& InContext)
		{
			const FContextOwner Owner = GetContextOwner(InContext.SourceLocation, InSourceBasePath);
			switch (Owner.Type)
			{
			case FContextOwner::EType::Package:
				return InOwners.FilteredPackages.Contains(Owner.Name) && !InOwners.GatheredPackages.Contains(Owner.Name);

			case FContextOwner::EType::File:
				return InOwners.FilteredFiles.Contains(Owner.Name) && !InOwners.GatheredFiles.Contains(Owner.Name);

			case FContextOwner::EType::UnresolvedFile:
				// Kept unless gathered again, as its file can't be checked (its text may be stale until then, or the next full gather)
				return !GatheredUnresolvedFiles.Contains(Owner.Name);

			default:
				bool bIsAlreadyLogged = false;
				UnknownSourceLocations.Add(InContext.SourceLocation, &bIsAlreadyLogged);
				if (!bIsAlreadyLogged)
				{
					UE_LOGFMT(LogGatherTextManifestMerge, Warning, "The source location '{location}' isn't one that a gather step writes, so the file it comes from is unknown and its text is kept.",
						("location", *InContext.SourceLocation),
						("id", GatherTextManifestMerge::LocalizationLogIdentifier)
					);
				}
				return true;
			}
		};

		// Dependencies don't need checking here: the previous manifest was trimmed of their entries when it was saved, and the merged manifest is
		// trimmed again when it's saved (see FLocTextHelper::TrimManifest)
		InPreviousManifestHelper.EnumerateSourceTexts([&InOutManifestHelper, &ShouldKeepContext, &OutStats](TSharedRef<FManifestEntry> InEntry)
		{
			for (const FManifestContext& Context : InEntry->Contexts)
			{
				if (!ShouldKeepContext(Context))
				{
					++OutStats.NumDroppedContexts;
					continue;
				}

				++OutStats.NumKeptContexts;
				InOutManifestHelper.AddSourceText(InEntry->Namespace, InEntry->Source, Context, &Context.SourceLocation);
			}
			return true;
		}, /*InCheckDependencies*/false);
	}
}
