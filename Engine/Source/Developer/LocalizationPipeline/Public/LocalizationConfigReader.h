// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"

#define UE_API LOCALIZATIONPIPELINE_API

namespace UE::Localization::Pipeline
{

/** Reads one step's settings out of a localization config file, falling back to [CommonSettings] for any key the
 * step's own section does not carry - the way localization configs have always been authored. */
class FConfigReader
{
public:
	UE_API FConfigReader(FString InConfigFilePath, FString InSectionName);

	const FString& GetConfigFilePath() const
	{
		return ConfigFilePath;
	}

	const FString& GetSectionName() const
	{
		return SectionName;
	}

	UE_API bool GetBool(const TCHAR* Key, bool& OutValue) const;
	UE_API bool GetString(const TCHAR* Key, FString& OutValue) const;
	UE_API int32 GetStringArray(const TCHAR* Key, TArray<FString>& OutValues) const;

	/** As GetString, with localization path tokens resolved and the result made absolute. */
	UE_API bool GetPath(const TCHAR* Key, FString& OutValue) const;

	/** As GetStringArray, with each entry resolved the way GetPath resolves one. */
	UE_API int32 GetPathArray(const TCHAR* Key, TArray<FString>& OutValues) const;

	/** Expands %LOCENGINEROOT% and %LOCPROJECTROOT%, then makes a still-relative path absolute against the project base path. */
	static UE_API void ResolveLocalizationPath(FString& InOutPath);

	/** The directory a config file's relative paths resolve against. Defaults to this process's own project; a host
	 * localizing some other project must override it - see FScopedProjectBasePath. */
	static UE_API const FString& GetProjectBasePath();

private:
	FString ConfigFilePath;
	FString SectionName;
};

/** Points config path resolution at the project being localized. Without it, a standalone tool resolves every
 * relative path against Engine/Programs/<Name>/, so each step finds no manifest, writes nothing and still
 * reports success. Set around a whole run, since steps run in parallel and this is only safe to change while none are. */
class FScopedProjectBasePath
{
public:
	UE_API explicit FScopedProjectBasePath(const FString& InProjectBasePath);
	UE_API ~FScopedProjectBasePath();

	FScopedProjectBasePath(const FScopedProjectBasePath&) = delete;
	FScopedProjectBasePath& operator=(const FScopedProjectBasePath&) = delete;

private:
	FString PreviousProjectBasePath;
};

}

#undef UE_API
