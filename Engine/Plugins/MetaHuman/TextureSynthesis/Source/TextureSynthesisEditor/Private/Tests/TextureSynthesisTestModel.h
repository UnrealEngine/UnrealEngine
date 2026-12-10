// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"

class UTextureSynthesisConfig;

namespace UE::TextureSynthesis
{
class IResourceSource;
}

/** The model data of the texture synthesis automation tests: the default TS config asset, its export, and the plugin's test data. */
namespace UE::TextureSynthesis::Tests
{
	/** The folder of the linear model inside the model files. */
	inline constexpr const TCHAR* BundledLinearModelFolder = TEXT("LinearModel/HT_F_512");

	/** The path of the default TS config asset of the texture synthesis settings, for messages. */
	FString GetDefaultModelAssetPath();

	/** Loads the default TS config asset of the texture synthesis settings. Game thread. Null with a reason when it does not load. */
	const UTextureSynthesisConfig* LoadDefaultModelAsset(FString& OutError);

	/**
	 * The resource source over the files of the default TS config asset, without the settings override, so that a
	 * developer's override folder does not change what the tests read. Game thread. Null with a reason naming the asset.
	 */
	TSharedPtr<const IResourceSource> GetDefaultModelSource(FString& OutError);

	/** GetDefaultModelSource; when it fails, adds an info that names the asset and the reason, and the caller skips. */
	TSharedPtr<const IResourceSource> GetDefaultModelSourceOrSkip(FAutomationTestBase& Test);

	/**
	 * The folder (absolute) that holds an export of every file of the default TS config asset, for the tests that need
	 * loose files: written once per process under the automation transient folder, and again when it no longer holds
	 * every file. Tests read it or copy from it; they never change it. Game thread. Empty with a reason when it fails.
	 */
	FString ExportDefaultModelToTemp(FString& OutError);

	/** ExportDefaultModelToTemp; adds an error with the reason when it fails. */
	FString ExportDefaultModelToTemp(FAutomationTestBase& Test);

	/** Copies every file under SourceDirectory into the new or emptied folder TargetDirectory. */
	bool CopyModelFolder(const FString& SourceDirectory, const FString& TargetDirectory, FString& OutError);

	/** <plugin>/Tests (absolute), which holds the goldens and the reference results, found through the plugin manager; empty without the plugin. */
	FString GetPluginTestsDirectory();

	/**
	 * The plugin's loose Resources folder for the tests that compare the asset with it. Empty, with an info that the
	 * comparison is skipped, when the folder is not in this workspace.
	 */
	FString GetLooseResourcesForParity(FAutomationTestBase& Test);
}

#endif // WITH_DEV_AUTOMATION_TESTS
