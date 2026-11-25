// Copyright Epic Games, Inc. All Rights Reserved.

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

FString FLoreWorkspace::GetPublicLayerFile(const FString& InRootDir)
{
	return FPaths::Combine(InRootDir, TEXT("/Engine/Programs/SubmitTool/Config/Lore/SubmitTool.ini"));
}

FString FLoreWorkspace::GetConfigDirLayerFile(const FString& InConfigDir)
{
	return FPaths::Combine(InConfigDir, TEXT("Lore/SubmitTool.ini"));
}

ELoreLayerRoot FLoreWorkspace::SelectLayerRoot(const FString& InRootDir, const FString& InInstallConfigDir, FString& OutLayerRoot)
{
	if (!InRootDir.IsEmpty() && IFileManager::Get().FileExists(*GetPublicLayerFile(InRootDir)))
	{
		OutLayerRoot = InRootDir;
		return ELoreLayerRoot::Workspace;
	}
	if (!InInstallConfigDir.IsEmpty() && IFileManager::Get().FileExists(*GetConfigDirLayerFile(InInstallConfigDir)))
	{
		OutLayerRoot = InInstallConfigDir;
		return ELoreLayerRoot::Install;
	}
	OutLayerRoot.Reset();
	return ELoreLayerRoot::Missing;
}

void FLoreWorkspace::AppendConfigLayers(const FString& InRootDir, TArray<FConfigLayer>& InOutHierarchy)
{
	if (!FCmdLineParameters::Get().IsLoreMode())
	{
		return;
	}

	FString LayerRoot;
	const FString InstallConfigDir = FPaths::ProjectConfigDir();
	switch (SelectLayerRoot(InRootDir, InstallConfigDir, LayerRoot))
	{
	case ELoreLayerRoot::Install:
		UE_LOGF(LogSubmitToolDebug, Warning, "Lore: the workspace has no Lore config layer (%ls); using the one installed with SubmitTool under %ls.", *GetPublicLayerFile(InRootDir), *FPaths::ConvertRelativePathToFull(InstallConfigDir));
		// Same form as the SubmitToolBase layer: read through the pak in a staged build, expanded to the
		// NotForLicensees layer in a source build.
		InOutHierarchy.Add({ TEXT("LoreBase"), TEXT("{PROJECT}/Config/Lore/{TYPE}.ini") });
		InOutHierarchy.Add({ TEXT("LorePlatform"), TEXT("{PROJECT}/Config/Lore/{PLATFORM}/{PLATFORM}{TYPE}.ini") });
		return;
	case ELoreLayerRoot::Missing:
		UE_LOGF(LogSubmitTool, Error, "Lore mode needs the Lore config layer: neither %ls nor %ls exists.", *GetPublicLayerFile(InRootDir), *FPaths::ConvertRelativePathToFull(GetConfigDirLayerFile(InstallConfigDir)));
		FModelInterface::SetErrorState();
		return;
	default:
		break;
	}

	// Absolute paths are not rewritten by the restricted-location expansion, so the NotForLicensees
	// layers are listed explicitly, the same way the EngineBase/EnginePlatform layers are.
	FString* LoreBase = new FString(FPaths::Combine(LayerRoot, TEXT("/Engine/Programs/SubmitTool/Config/Lore/{TYPE}.ini")));
	InOutHierarchy.Add({ TEXT("LoreBase"), **LoreBase, EConfigLayerFlags::NoExpand });

	FString* LorePlatform = new FString(FPaths::Combine(LayerRoot, TEXT("/Engine/Programs/SubmitTool/Config/Lore/{PLATFORM}/{PLATFORM}{TYPE}.ini")));
	InOutHierarchy.Add({ TEXT("LorePlatform"), **LorePlatform });

	FString* LoreRestrictedBase = new FString(FPaths::Combine(LayerRoot, TEXT("/Engine/Restricted/NotForLicensees/Programs/SubmitTool/Config/Lore/{TYPE}.ini")));
	InOutHierarchy.Add({ TEXT("LoreRestrictedBase"), **LoreRestrictedBase, EConfigLayerFlags::NoExpand });

	FString* LoreRestrictedPlatform = new FString(FPaths::Combine(LayerRoot, TEXT("/Engine/Restricted/NotForLicensees/Programs/SubmitTool/Config/Lore/{PLATFORM}/{PLATFORM}{TYPE}.ini")));
	InOutHierarchy.Add({ TEXT("LoreRestrictedPlatform"), **LoreRestrictedPlatform });
}

FLoreParameters FLoreWorkspace::ReadStartupParameters(const FString& InRootDir, const FString& InIniFile)
{
	// Same files and order as AppendConfigLayers, then -ini-file, which tops the hierarchy there too.
	const TCHAR* RestrictedConfigDir = TEXT("Engine/Restricted/NotForLicensees/Programs/SubmitTool/Config");
	TArray<FString> ConfigDirs;
	bool bBasesFirst = false;
	FString LayerRoot;
	switch (SelectLayerRoot(InRootDir, FPaths::ProjectConfigDir(), LayerRoot))
	{
	case ELoreLayerRoot::Workspace:
		ConfigDirs = { FPaths::Combine(LayerRoot, TEXT("Engine/Programs/SubmitTool/Config")), FPaths::Combine(LayerRoot, RestrictedConfigDir) };
		break;
	case ELoreLayerRoot::Install:
		// The {PROJECT} expansion: every restricted location, and each layer's locations before the next layer.
		// A staged build has none of these dirs; its project dir holds the layer.
		ConfigDirs = { LayerRoot };
		for (const TCHAR* Restricted : { TEXT("NotForLicensees"), TEXT("NoRedist"), TEXT("LimitedAccess") })
		{
			ConfigDirs.Add(FPaths::Combine(FPaths::RootDir(), TEXT("Engine/Restricted"), Restricted, TEXT("Programs/SubmitTool/Config")));
		}
		bBasesFirst = true;
		break;
	default:
		break;
	}

	TArray<FString> Files;
	const FString Platform = FPlatformProperties::IniPlatformName();
	const auto PlatformFile = [&Platform](const FString& InConfigDir) { return FPaths::Combine(InConfigDir, TEXT("Lore"), Platform, Platform + TEXT("SubmitTool.ini")); };
	for (const FString& ConfigDir : ConfigDirs)
	{
		Files.Add(GetConfigDirLayerFile(ConfigDir));
		if (!bBasesFirst)
		{
			Files.Add(PlatformFile(ConfigDir));
		}
	}
	if (bBasesFirst)
	{
		for (const FString& ConfigDir : ConfigDirs)
		{
			Files.Add(PlatformFile(ConfigDir));
		}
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
