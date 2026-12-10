// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Cooker/ICookSandbox.h"
#include "IPlatformFileSandboxWrapper.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

class IPlugin;

#define UE_API COOKER_API

namespace UE::Cook
{

/**
 * A wrapper around FSandboxPlatformFile that provides a similar interface but also handles cook-specific
 * functionality like REMAPPED_PLUGINS
 */
class FCookSandbox final : public ICookSandbox
{
public:
	UE_API FCookSandbox(FStringView OutputDirectory, TArray<TSharedRef<IPlugin>>& InPluginsToRemap);

	// ISandboxPlatformFile
	UE_API virtual const FString& GetSandboxDirectory() const override;
	UE_API virtual const FString& GetGameSandboxDirectoryName() const override;
	UE_API virtual FString ConvertToAbsolutePathForExternalAppForWrite(const TCHAR* Filename) const override;
	UE_API virtual FString ConvertFromSandboxPath(const TCHAR* Filename) const override;

	// Cooker API functions that handle the Platform mapping on top of ISandboxPlatformFile
	UE_API virtual FString GetSandboxDirectory(const FString& PlatformName) const override;
	UE_API virtual FString ConvertToAbsolutePathForExternalAppForWrite(const TCHAR* Filename, const FString& PlatformName) const override;
	UE_API virtual FString ConvertFromSandboxPathInPlatformRoot(const TCHAR* Filename, FStringView PlatformSandboxRootDir) const override;

	// Cooker API functions on top of ISandboxPlatformFile
	UE_API FSandboxPlatformFile& GetSandboxPlatformFile(); // Not in ICookSandbox to avoid pulling in FSandboxPlatformFile
	UE_API virtual FString ConvertToFullSandboxPath(const FString& FileName, bool bForWrite) const override;
	UE_API virtual FString ConvertToFullPlatformSandboxPath(const FString& FileName, bool bForWrite,
		const FString& PlatformName) const override;
	UE_API virtual FString ConvertToFullSandboxPathInPlatformRoot(const FString& FileName, bool bForWrite,
		FStringView PlatformSandboxRootdir) const override;

	UE_API virtual bool TryConvertUncookedFilenameToCookedRemappedPluginFilename(FStringView FileName, FString& OutCookedFileName,
		FStringView PlatformSandboxRootdir = FStringView()) const override;

	UE_API virtual void FillContext(FCookSandboxConvertCookedPathToPackageNameContext& Context) const override;
	UE_API virtual FString& ConvertCookedPathToUncookedPath(FStringView CookedPath,
		FCookSandboxConvertCookedPathToPackageNameContext& Context) const override;
	UE_API virtual FName ConvertCookedPathToPackageName(FStringView CookedPath,
		FCookSandboxConvertCookedPathToPackageNameContext& Context) const override;
	UE_API virtual FString ConvertPackageNameToCookedPath(FStringView PackageName,
		FCookSandboxConvertCookedPathToPackageNameContext& Context) const override;

private:
	struct FPluginData
	{
		TSharedPtr<IPlugin> Plugin;
		FString NormalizedRootDir;
	};

	TUniquePtr<FSandboxPlatformFile> SandboxFile;
	TArray<FPluginData> PluginsToRemap;
};

} // namespace UE::Cook

#undef UE_API
