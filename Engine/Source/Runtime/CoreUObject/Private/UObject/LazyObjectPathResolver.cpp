// Copyright Epic Games, Inc. All Rights Reserved.

#include "UObject/LazyObjectPathResolver.h"

#include "Containers/Map.h"
#include "Logging/StructuredLog.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

#include <atomic>

DEFINE_LOG_CATEGORY(LogLazyObjectPath);

namespace UE::LazyObjectPathResolver::Private
{
	static TMap<FGuid, FSoftObjectPath> GGuidToPath;
	static std::atomic<bool> GInitialized{ false };

	static const TCHAR* const SectionName = TEXT("LazyObjectGuidMap");
	static const TCHAR* const DefaultIniFilename = TEXT("LazyObjectGuidMap.ini");
	static const TCHAR* const CommandLineSwitch = TEXT("LazyObjectGuidMap=");

	static void LoadFromIni(const FString& IniFilename)
	{
		FConfigFile ConfigFile;
		ConfigFile.Read(IniFilename);

		const FConfigSection* Section = ConfigFile.FindSection(SectionName);
		if (!Section || Section->Num() == 0)
		{
			UE_LOGFMT(LogLazyObjectPath, Display,
				"No [{Section}] section found in {File}; resolver will be empty.",
				SectionName, IniFilename);
			return;
		}

		GGuidToPath.Reserve(GGuidToPath.Num() + Section->Num());

		int32 ParseFailures = 0;
		int32 Duplicates = 0;

		for (FConfigSection::TConstIterator It(*Section); It; ++It)
		{
			const FString GuidString = It.Key().ToString();

			FGuid Guid;
			if (!FGuid::Parse(GuidString, Guid))
			{
				UE_LOGFMT(LogLazyObjectPath, Warning,
					"Skipping malformed GUID key '{GuidKey}' in {File}",
					GuidString, IniFilename);
				++ParseFailures;
				continue;
			}

			const FString& PathString = It.Value().GetValue();
			if (PathString.IsEmpty())
			{
				UE_LOGFMT(LogLazyObjectPath, Warning,
					"Skipping empty path for GUID {Guid} in {File}",
					GuidString, IniFilename);
				++ParseFailures;
				continue;
			}

			FSoftObjectPath SoftPath(PathString);
			if (!SoftPath.IsValid())
			{
				UE_LOGFMT(LogLazyObjectPath, Warning,
					"Skipping malformed path '{Path}' for GUID {Guid} in {File}",
					PathString, GuidString, IniFilename);
				++ParseFailures;
				continue;
			}

			if (FSoftObjectPath* Existing = GGuidToPath.Find(Guid))
			{
				UE_LOGFMT(LogLazyObjectPath, Warning,
					"Duplicate GUID {Guid} in {File}; keeping first-seen path '{ExistingPath}' (ignoring '{IgnoredPath}').",
					GuidString, IniFilename, Existing->ToString(), PathString);
				++Duplicates;
				continue;
			}

			GGuidToPath.Add(Guid, MoveTemp(SoftPath));
		}

		UE_LOGFMT(LogLazyObjectPath, Display,
			"Loaded {Count} mappings from {File} (parse failures: {ParseFailures}, duplicates skipped: {Duplicates})",
			GGuidToPath.Num(), IniFilename, ParseFailures, Duplicates);
	}
}

void FLazyObjectPathResolver::Initialize()
{
	using namespace UE::LazyObjectPathResolver::Private;

	if (GInitialized.load(std::memory_order_acquire))
	{
		return;
	}

	FString IniPath;
	if (!FParse::Value(FCommandLine::Get(), CommandLineSwitch, IniPath) || IniPath.IsEmpty())
	{
		IniPath = FPaths::ProjectConfigDir() / DefaultIniFilename;
	}

	if (FPaths::FileExists(IniPath))
	{
		LoadFromIni(IniPath);
	}
	else
	{
		UE_LOGFMT(LogLazyObjectPath, Display,
			"LazyObjectGuidMap ini not found at {File}; resolver will be empty.",
			IniPath);
	}

	GInitialized.store(true, std::memory_order_release);
}

bool FLazyObjectPathResolver::TryResolve(const FGuid& InGuid, FSoftObjectPath& OutPath)
{
	using namespace UE::LazyObjectPathResolver::Private;

	if (!GInitialized.load(std::memory_order_acquire))
	{
		UE_LOGFMT(LogLazyObjectPath, Warning, "FLazyObjectPathResolver has not been initialized.");
		return false;
	}

	if (const FSoftObjectPath* Found = GGuidToPath.Find(InGuid))
	{
		OutPath = *Found;
		return true;
	}

	// Couldn't resolve. Surface incomplete/missing mappings while migrating persistent data.
	// A null/zero GUID is a genuinely empty reference, not a missing mapping, so don't warn for it.
	if (InGuid.IsValid())
	{
		if (GGuidToPath.IsEmpty())
		{
			UE_LOGFMT(LogLazyObjectPath, Warning,
				"No LazyObjectGuidMap is installed; cannot resolve lazy GUID {Guid} to a soft object path.",
				InGuid.ToString(EGuidFormats::DigitsWithHyphens));
		}
		else
		{
			UE_LOGFMT(LogLazyObjectPath, Warning,
				"Lazy GUID {Guid} is not present in the installed LazyObjectGuidMap; cannot resolve it to a soft object path.",
				InGuid.ToString(EGuidFormats::DigitsWithHyphens));
		}
	}
	return false;
}
