// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Lore/LoreWorkspace.h"

#include "CommandLine/CmdLineParameters.h"
#include "HAL/FileManager.h"
#include "Logging/SubmitToolLog.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ConfigTypes.h"
#include "Misc/Paths.h"
#include "Misc/StringOutputDevice.h"
#include "Models/ModelInterface.h"
#include "Parameters/SubmitToolParameters.h"
#include "SubmitToolCoreUtils.h"

bool FLoreWorkspace::IsLoreWorkspace(const FString& InRootDir)
{
	return FSubmitToolCoreUtils::IsLoreWorkspace(InRootDir);
}

FString FLoreWorkspace::GetConfigDirLayerFile(const FString& InConfigDir)
{
	return FPaths::Combine(InConfigDir, TEXT("Lore/SubmitTool.ini"));
}

TArray<FString> FLoreWorkspace::GetInstallConfigDirs()
{
	// A staged build has none of the restricted dirs; its project dir holds the layer.
	TArray<FString> ConfigDirs = { FPaths::ProjectConfigDir() };
	for (const TCHAR* Restricted : { TEXT("NotForLicensees"), TEXT("NoRedist"), TEXT("LimitedAccess") })
	{
		ConfigDirs.Add(FPaths::Combine(FPaths::RootDir(), TEXT("Engine/Restricted"), Restricted, TEXT("Programs/SubmitTool/Config")));
	}
	return ConfigDirs;
}

void FLoreWorkspace::AppendConfigLayers(TArray<FConfigLayer>& InOutHierarchy)
{
	if (!FCmdLineParameters::Get().IsLoreMode())
	{
		return;
	}

	const FString InstallLayerFile = GetConfigDirLayerFile(FPaths::ProjectConfigDir());
	if (!IFileManager::Get().FileExists(*InstallLayerFile))
	{
		UE_LOGF(LogSubmitTool, Error, "Lore mode needs the Lore config layer, and %ls does not exist.", *FPaths::ConvertRelativePathToFull(InstallLayerFile));
		FModelInterface::SetErrorState();
		return;
	}

	// Same form as the SubmitToolBase layer: read through the pak in a staged build, expanded to the
	// restricted layers in a source build.
	InOutHierarchy.Add({ TEXT("LoreBase"), TEXT("{PROJECT}/Config/Lore/{TYPE}.ini") });
	InOutHierarchy.Add({ TEXT("LorePlatform"), TEXT("{PROJECT}/Config/Lore/{PLATFORM}/{PLATFORM}{TYPE}.ini") });
}

FLoreParameters FLoreWorkspace::ReadStartupParameters(const FString& InIniFile)
{
	return ReadStartupParameters(GetInstallConfigDirs(), InIniFile);
}

FLoreParameters FLoreWorkspace::ReadStartupParameters(TConstArrayView<FString> InConfigDirs, const FString& InIniFile)
{
	// The {PROJECT} expansion order of AppendConfigLayers, then -ini-file, which tops the hierarchy there too.
	TArray<FString> Files;
	const FString Platform = FPlatformProperties::IniPlatformName();
	for (const FString& ConfigDir : InConfigDirs)
	{
		Files.Add(GetConfigDirLayerFile(ConfigDir));
	}
	for (const FString& ConfigDir : InConfigDirs)
	{
		Files.Add(FPaths::Combine(ConfigDir, TEXT("Lore"), Platform, Platform + TEXT("SubmitTool.ini")));
	}
	if (!InIniFile.IsEmpty())
	{
		Files.Add(InIniFile);
	}

	FConfigFile Merged;
	for (const FString& File : Files)
	{
		if (IFileManager::Get().FileExists(*File))
		{
			Merged.Combine(File);
		}
	}

	FLoreParameters Output;
	if (const FConfigSection* Section = Merged.FindSection(TEXT("SubmitTool.Lore")))
	{
		FStringOutputDevice Errors;
		FLoreParameters::StaticStruct()->ImportText(*FSubmitToolCoreUtils::SectionToText(*Section), &Output, nullptr, 0, &Errors, FLoreParameters::StaticStruct()->GetName());
		if (!Errors.IsEmpty())
		{
			// The full load reports the same section as a session error later; here it only costs the print.
			UE_LOGF(LogSubmitToolDebug, Warning, "Lore: could not read [SubmitTool.Lore] for the startup print: %ls", *Errors);
		}
	}
	return Output;
}
