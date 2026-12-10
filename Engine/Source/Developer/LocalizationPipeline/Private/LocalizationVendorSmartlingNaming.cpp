// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationVendorSmartlingNaming.h"

#include "Containers/Map.h"
#include "Misc/Paths.h"

namespace UE::Localization::Pipeline
{

FString MakeSmartlingFilename(const FString& BaseFilename, const FString& Platform, const FString& RemoteFilenamePrefix)
{
	FString SmartlingFilename = BaseFilename;

	if (!Platform.IsEmpty())
	{
		SmartlingFilename = FPaths::GetBaseFilename(SmartlingFilename) + TEXT("_") + Platform + FPaths::GetExtension(SmartlingFilename, /*bIncludeDot*/true);
	}

	if (!RemoteFilenamePrefix.IsEmpty())
	{
		// Not escaped, on purpose: these are the names of the files already at Smartling, which UAT made this way
		SmartlingFilename = RemoteFilenamePrefix + TEXT("_") + SmartlingFilename;
	}

	return SmartlingFilename;
}

FString MakeSmartlingFileUri(const FString& SmartlingFilename, const FString& LocalizationBranchName)
{
	if (LocalizationBranchName.IsEmpty())
	{
		return SmartlingFilename;
	}

	// Not escaped either, for the same reason: escaping would rename every file already at Smartling
	return FPaths::GetBaseFilename(SmartlingFilename) + TEXT("_") + LocalizationBranchName + FPaths::GetExtension(SmartlingFilename, /*bIncludeDot*/true);
}

FString ConvertCultureToSmartlingLocale(const FString& Culture)
{
	// Smartling mostly uses the same codes as Unreal; these are the ones that differ.
	static const TMap<FString, FString> CultureMappings = {
		{ TEXT("es"), TEXT("es-ES") },			// Spain Spanish
		{ TEXT("es-419"), TEXT("es-MX") },		// Mexico Spanish
		{ TEXT("zh-Hans"), TEXT("zh-CN") },		// Simplified Chinese
		{ TEXT("zh-Hant"), TEXT("zh-TW") },		// Traditional Chinese
	};

	const FString* Mapped = CultureMappings.Find(Culture);
	return Mapped ? *Mapped : Culture;
}

}
