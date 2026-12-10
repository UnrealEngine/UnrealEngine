// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"

struct FConfigLayer;
struct FLoreParameters;

// Whether a directory is the root of a Lore instance. Answers from the directory alone, before any
// config or service exists, so the caller can pick a provider while building the config hierarchy.
class FLoreWorkspace
{
public:
	static bool IsLoreWorkspace(const FString& InRootDir);

	// Appends the Lore config layers (public, then NotForLicensees; base, then platform) when the Lore
	// provider is selected (FCmdLineParameters::GetProviderSelection), and nothing otherwise, so the
	// Perforce path loads exactly the layers it loaded before, also on a Perforce workspace synced
	// through Lore. Like SubmitToolBase, the layers come from SubmitTool's own config dir (the pak in a
	// staged build), never from the workspace, so they deploy with the binary. With no layer installed the
	// session errors, since the layer is what disables the Perforce-only validators.
	static void AppendConfigLayers(TArray<FConfigLayer>& InOutHierarchy);

	// The Lore layer file under a SubmitTool config dir. A staged build keeps it in its pak, so InConfigDir
	// stays relative (FPaths::ProjectConfigDir) for the lookup.
	static FString GetConfigDirLayerFile(const FString& InConfigDir);

	// SubmitTool's config dir, then each restricted location, the dirs the {PROJECT} layers expand to.
	static TArray<FString> GetInstallConfigDirs();

	// [SubmitTool.Lore] from the installed Lore layer files and InIniFile only, in that order. The startup
	// print runs before the full hierarchy is loaded, and it must not read the layers the print itself writes.
	static FLoreParameters ReadStartupParameters(const FString& InIniFile);

	// The same read over InConfigDirs: every base layer in order, then every platform layer, then InIniFile.
	static FLoreParameters ReadStartupParameters(TConstArrayView<FString> InConfigDirs, const FString& InIniFile);
};
