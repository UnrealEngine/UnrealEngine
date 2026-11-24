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

ELoreLayerRoot FLoreWorkspace::SelectLayerRoot(const FString& InRootDir, const FString& InInstallRootDir, FString& OutLayerRoot)
{
	if (!InRootDir.IsEmpty() && IFileManager::Get().FileExists(*GetPublicLayerFile(InRootDir)))
	{
		OutLayerRoot = InRootDir;
		return ELoreLayerRoot::Workspace;
	}
	if (!InInstallRootDir.IsEmpty() && IFileManager::Get().FileExists(*GetPublicLayerFile(InInstallRootDir)))
	{
		OutLayerRoot = InInstallRootDir;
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
	const FString InstallRoot = FPaths::ConvertRelativePathToFull(FPaths::RootDir());
	switch (SelectLayerRoot(InRootDir, InstallRoot, LayerRoot))
	{
	case ELoreLayerRoot::Install:
		UE_LOGF(LogSubmitToolDebug, Warning, "Lore: the workspace has no Lore config layer (%ls); using the one installed with SubmitTool under %ls.", *GetPublicLayerFile(InRootDir), *InstallRoot);
		break;
	case ELoreLayerRoot::Missing:
		UE_LOGF(LogSubmitTool, Error, "Lore mode needs the Lore config layer: neither %ls nor %ls exists.", *GetPublicLayerFile(InRootDir), *GetPublicLayerFile(InstallRoot));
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
	TArray<FString> Files;
	FString LayerRoot;
	if (SelectLayerRoot(InRootDir, FPaths::ConvertRelativePathToFull(FPaths::RootDir()), LayerRoot) != ELoreLayerRoot::Missing)
	{
		const FString Platform = FPlatformProperties::IniPlatformName();
		for (const TCHAR* LayerDir : { TEXT("Engine/Programs/SubmitTool/Config/Lore"), TEXT("Engine/Restricted/NotForLicensees/Programs/SubmitTool/Config/Lore") })
		{
			Files.Add(FPaths::Combine(LayerRoot, LayerDir, TEXT("SubmitTool.ini")));
			Files.Add(FPaths::Combine(LayerRoot, LayerDir, Platform, Platform + TEXT("SubmitTool.ini")));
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
