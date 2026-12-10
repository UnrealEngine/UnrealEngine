// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationConfigReader.h"

#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"

namespace UE::Localization::Pipeline
{

namespace Private
{
	static const TCHAR* CommonSettingsSection = TEXT("CommonSettings");
}

FConfigReader::FConfigReader(FString InConfigFilePath, FString InSectionName)
	: ConfigFilePath(MoveTemp(InConfigFilePath))
	, SectionName(MoveTemp(InSectionName))
{
}

bool FConfigReader::GetBool(const TCHAR* Key, bool& OutValue) const
{
	bool bSuccess = GConfig->GetBool(*SectionName, Key, OutValue, ConfigFilePath);
	if (!bSuccess)
	{
		bSuccess = GConfig->GetBool(Private::CommonSettingsSection, Key, OutValue, ConfigFilePath);
	}
	return bSuccess;
}

bool FConfigReader::GetString(const TCHAR* Key, FString& OutValue) const
{
	bool bSuccess = GConfig->GetString(*SectionName, Key, OutValue, ConfigFilePath);
	if (!bSuccess)
	{
		bSuccess = GConfig->GetString(Private::CommonSettingsSection, Key, OutValue, ConfigFilePath);
	}
	return bSuccess;
}

int32 FConfigReader::GetStringArray(const TCHAR* Key, TArray<FString>& OutValues) const
{
	int32 Count = GConfig->GetArray(*SectionName, Key, OutValues, ConfigFilePath);
	if (Count == 0)
	{
		Count = GConfig->GetArray(Private::CommonSettingsSection, Key, OutValues, ConfigFilePath);
	}
	return Count;
}

bool FConfigReader::GetPath(const TCHAR* Key, FString& OutValue) const
{
	const bool bSuccess = GetString(Key, OutValue);
	if (bSuccess)
	{
		ResolveLocalizationPath(OutValue);
	}
	return bSuccess;
}

int32 FConfigReader::GetPathArray(const TCHAR* Key, TArray<FString>& OutValues) const
{
	const int32 Count = GetStringArray(Key, OutValues);
	for (FString& Path : OutValues)
	{
		ResolveLocalizationPath(Path);
	}
	return Count;
}

namespace Private
{
	/** The project a run is localizing, when that is not this process's own. Set once before a run and read by
	 * every step, including in parallel; unguarded because writes only happen while nothing runs. */
	static FString ProjectBasePathOverride;
}

void FConfigReader::ResolveLocalizationPath(FString& InOutPath)
{
	static const FString AbsoluteEnginePath = FPaths::ConvertRelativePathToFull(FPaths::EngineDir()) / FString();

	// Neither of the two below may be cached across calls: both follow the project being localized,
	// which differs between runs in a process that localizes a project other than its own.
	const FString AbsoluteProjectPath = FPaths::ConvertRelativePathToFull(GetProjectBasePath()) / FString();

	// The project directory itself, as the commandlets have always resolved it: unlike the base path above, it does not
	// fall back to the engine directory when there is no project
	const FString AbsoluteProjectRootPath = Private::ProjectBasePathOverride.IsEmpty()
		? FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()) / FString()
		: AbsoluteProjectPath;

	InOutPath.ReplaceInline(TEXT("%LOCENGINEROOT%"), *AbsoluteEnginePath, ESearchCase::CaseSensitive);
	InOutPath.ReplaceInline(TEXT("%LOCPROJECTROOT%"), *AbsoluteProjectRootPath, ESearchCase::CaseSensitive);

	if (FPaths::IsRelative(InOutPath))
	{
		InOutPath.InsertAt(0, AbsoluteProjectPath);
	}

	FPaths::CollapseRelativeDirectories(InOutPath);
}

const FString& FConfigReader::GetProjectBasePath()
{
	// Without an override, every relative path in a config resolves against the host's own project directory - for
	// a Program that is Engine/Programs/<Name>/, where each step finds no manifest and still reports success.
	if (!Private::ProjectBasePathOverride.IsEmpty())
	{
		return Private::ProjectBasePathOverride;
	}

	static const FString ProjectBasePath = FApp::HasProjectName() ? FPaths::ProjectDir() : FPaths::EngineDir();
	return ProjectBasePath;
}

FScopedProjectBasePath::FScopedProjectBasePath(const FString& InProjectBasePath)
	: PreviousProjectBasePath(Private::ProjectBasePathOverride)
{
	Private::ProjectBasePathOverride = InProjectBasePath;
}

FScopedProjectBasePath::~FScopedProjectBasePath()
{
	Private::ProjectBasePathOverride = PreviousProjectBasePath;
}

}
