// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TattooBuilder/SurfaceData/CharacterTattooBuilderSurfaceDataCommandlet.h"

#include "CoreGlobals.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterTattooBuilderSurfaceDataCommandlet)

DEFINE_LOG_CATEGORY_STATIC(LogCharacterTattooBuilderSurfaceData, Log, All);

UCharacterTattooBuilderSurfaceDataCommandlet::UCharacterTattooBuilderSurfaceDataCommandlet()
{
	IsClient = false;
	IsEditor = true;
	IsServer = false;
	LogToConsole = true;
}

int32 UCharacterTattooBuilderSurfaceDataCommandlet::Main(const FString& Params)
{
	FString ConfigPath;
	if (!FParse::Value(*Params, TEXT("Config="), ConfigPath))
	{
		UE_LOGF(LogCharacterTattooBuilderSurfaceData, Error, "Usage: -run=CharacterTattooBuilderSurfaceData -Config=<tattoo builder config> [-Force]");
		return 1;
	}
	const bool bForce = FParse::Param(*Params, TEXT("Force"));

	UCharacterTattooBuilderConfig* Config = LoadObject<UCharacterTattooBuilderConfig>(nullptr, *ConfigPath);
	if (!Config)
	{
		UE_LOGF(LogCharacterTattooBuilderSurfaceData, Error, "Could not load the tattoo builder config '%ls'", *ConfigPath);
		return 1;
	}

	FText Error;
	if (!Config->UpdateSurfaceData(bForce, Error))
	{
		UE_LOGF(LogCharacterTattooBuilderSurfaceData, Error, "Updating the surface data of '%ls' failed: %ls", *ConfigPath, *Error.ToString());
		return 1;
	}

	UPackage* Package = Config->GetPackage();
	if (!Package->IsDirty())
	{
		UE_LOGF(LogCharacterTattooBuilderSurfaceData, Display, "Surface data of '%ls' is already current; nothing to save", *Package->GetName());
		return 0;
	}
	const FString Filename = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
	SaveArgs.Error = GLog;
	if (!UPackage::SavePackage(Package, Config, *Filename, SaveArgs))
	{
		UE_LOGF(LogCharacterTattooBuilderSurfaceData, Error, "Saving '%ls' to '%ls' failed", *Package->GetName(), *Filename);
		return 1;
	}
	UE_LOGF(LogCharacterTattooBuilderSurfaceData, Display, "Saved '%ls'", *Filename);
	return 0;
}
