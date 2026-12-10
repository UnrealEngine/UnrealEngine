// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Logging/LogCategory.h"

namespace TraceServices
{

class FSymbolHelper
{
public:
#if NO_LOGGING
	typedef FNoLoggingCategory FLogCategoryAlias;
#else
	typedef FLogCategoryBase FLogCategoryAlias;
#endif

	/**
	* Gets the list of symbol search paths declared by environment variables and
	* the symbol search paths declared in the UnrealInsightsSettings.ini configuration file.
	* @param LogCategory The log category the messages should be emitted to.
	* @param OutSearchPaths An array where the found paths area added.
	*/
	static void GetSymbolSearchPaths(const FLogCategoryAlias& LogCategory, TArray<FString>& OutSearchPaths);

	/**
	* Checks whether the build id found in an ELF symbol file matches the image id recorded in the trace.
	* @param ImageId The image id recorded in the trace for the module.
	* @param BuildId The build id read from the symbol file, or empty if it has none.
	* @return False only when both ids are known and differ.
	*/
	static bool MatchBuildId(TConstArrayView<uint8> ImageId, TConstArrayView<uint8> BuildId);

private:
	/**
	* Gets the list of symbol search paths declared by environment variables.
	* @param LogCategory The log category the messages should be emitted to.
	* @param OutSearchPaths An array where the found paths area added.
	*/
	static void GetPathsFromEnvVars(const FLogCategoryAlias& LogCategory, TArray<FString>& OutSearchPaths);

	/**
	* Gets the list of symbol search paths declared in the UnrealInsightsSettings.ini configuration file.
	* @param LogCategory The log category the messages should be emitted to.
	* @param OutSearchPaths An array where the found paths area added.
	*/
	static void GetPathsFromSettings(const FLogCategoryAlias& LogCategory, TArray<FString>& OutSearchPaths);
};

} // namespace TraceServices
