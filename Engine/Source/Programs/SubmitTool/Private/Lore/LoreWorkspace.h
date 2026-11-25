// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

struct FConfigLayer;
struct FLoreParameters;

// Where the Lore config layers are read from.
enum class ELoreLayerRoot : uint8
{
	// The workspace given with -root-dir holds the public Lore layer.
	Workspace,
	// The workspace has none (it predates the layer); the one in SubmitTool's own config dir is used.
	Install,
	// Neither has it.
	Missing,
};

// Whether a directory is the root of a Lore instance. Answers from the directory alone, before any
// config or service exists, so the caller can pick a provider while building the config hierarchy.
class FLoreWorkspace
{
public:
	static bool IsLoreWorkspace(const FString& InRootDir);

	// Appends the Lore config layers (public, then NotForLicensees; base, then platform) when the Lore
	// provider is selected (FCmdLineParameters::GetProviderSelection), and nothing otherwise, so the
	// Perforce path loads exactly the layers it loaded before, also on a Perforce workspace synced
	// through Lore. The layers come from SelectLayerRoot; with none found the session errors, since the
	// layer is what disables the Perforce-only validators. FConfigLayer holds raw TCHAR pointers, so the
	// strings are allocated here and never freed: the hierarchy is read for the lifetime of the process config.
	static void AppendConfigLayers(const FString& InRootDir, TArray<FConfigLayer>& InOutHierarchy);

	// Where the Lore layers are read from: InRootDir when it holds the public Lore layer file, else
	// InInstallConfigDir (SubmitTool's own config dir) when it holds the Lore layer, else Missing (OutLayerRoot empty).
	static ELoreLayerRoot SelectLayerRoot(const FString& InRootDir, const FString& InInstallConfigDir, FString& OutLayerRoot);

	// The public Lore layer file under InRootDir, the one SelectLayerRoot looks for.
	static FString GetPublicLayerFile(const FString& InRootDir);

	// The Lore layer file under a SubmitTool config dir. A staged build keeps it in its pak, so InConfigDir
	// stays relative (FPaths::ProjectConfigDir) for the lookup.
	static FString GetConfigDirLayerFile(const FString& InConfigDir);

	// [SubmitTool.Lore] from the Lore layer files (the root SelectLayerRoot picks) and InIniFile only, in
	// that order. The startup print runs before the full hierarchy is loaded, and it must not read the
	// layers the print itself writes.
	static FLoreParameters ReadStartupParameters(const FString& InRootDir, const FString& InIniFile);
};
