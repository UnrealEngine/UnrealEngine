// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/TextureSynthesisTestModel.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/NotNull.h"
#include "Misc/Paths.h"
#include "ResourceSource.h"
#include "TextureSynthesisConfig.h"
#include "TextureSynthesisSettings.h"

namespace UE::TextureSynthesis::Tests
{
namespace TestModelPrivate
{
/** True when Root holds every file of Config with its size. */
bool HoldsEveryFile(const FString& Root, TNotNull<const UTextureSynthesisConfig*> Config)
{
	for (const FTextureSynthesisConfigEntry& Entry : Config->GetEntries())
	{
		if (IFileManager::Get().FileSize(*FPaths::Combine(Root, Entry.Path)) != Entry.RawSize)
		{
			return false;
		}
	}
	return !Config->GetEntries().IsEmpty();
}
}

FString GetDefaultModelAssetPath()
{
	return GetDefault<UTextureSynthesisSettings>()->DefaultConfig.ToSoftObjectPath().ToString();
}

const UTextureSynthesisConfig* LoadDefaultModelAsset(FString& OutError)
{
	if (!IsInGameThread())
	{
		OutError = TEXT("The default TS config asset loads on the game thread only.");
		return nullptr;
	}
	const TSoftObjectPtr<UTextureSynthesisConfig>& DefaultConfig = GetDefault<UTextureSynthesisSettings>()->DefaultConfig;
	if (DefaultConfig.IsNull())
	{
		OutError = TEXT("The DefaultConfig setting of [/Script/TextureSynthesis.TextureSynthesisSettings] names no TS config asset.");
		return nullptr;
	}
	const UTextureSynthesisConfig* Config = DefaultConfig.LoadSynchronous();
	if (!Config)
	{
		OutError = FString::Printf(TEXT("The default TS config asset %s does not load."), *GetDefaultModelAssetPath());
	}
	return Config;
}

TSharedPtr<const IResourceSource> GetDefaultModelSource(FString& OutError)
{
	// Not cached: an import or a Clear of the asset makes an earlier source stale, and the asset gives its current source cheaply.
	const UTextureSynthesisConfig* Config = LoadDefaultModelAsset(OutError);
	if (!Config)
	{
		return nullptr;
	}
	FString SourceError;
	TSharedPtr<const IResourceSource> Source = Config->GetResourceSource(SourceError);
	if (!Source.IsValid())
	{
		OutError = FString::Printf(TEXT("The default TS config asset %s gives no model source: %s"), *GetDefaultModelAssetPath(), *SourceError);
	}
	return Source;
}

TSharedPtr<const IResourceSource> GetDefaultModelSourceOrSkip(FAutomationTestBase& Test)
{
	FString Error;
	TSharedPtr<const IResourceSource> Source = GetDefaultModelSource(Error);
	if (!Source.IsValid())
	{
		Test.AddInfo(FString::Printf(TEXT("The model of the default TS config asset %s is not available (%s); skipping."), *GetDefaultModelAssetPath(), *Error));
	}
	return Source;
}

FString ExportDefaultModelToTemp(FString& OutError)
{
	const UTextureSynthesisConfig* Config = LoadDefaultModelAsset(OutError);
	if (!Config)
	{
		return FString();
	}
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("TextureSynthesisDefaultModel"));
	// The folder survives between tests, and the automation transient folder may be emptied, so it is checked, not remembered.
	if (TestModelPrivate::HoldsEveryFile(Root, Config))
	{
		return Root;
	}
	IFileManager::Get().DeleteDirectory(*Root, /*RequireExists*/ false, /*Tree*/ true);
	FString ExportError;
	if (!Config->ExportModel(Root, ExportError))
	{
		OutError = FString::Printf(TEXT("The default TS config asset %s does not export to %s: %s"), *GetDefaultModelAssetPath(), *Root, *ExportError);
		return FString();
	}
	return Root;
}

FString ExportDefaultModelToTemp(FAutomationTestBase& Test)
{
	FString Error;
	FString Root = ExportDefaultModelToTemp(Error);
	if (Root.IsEmpty())
	{
		Test.AddError(Error);
	}
	return Root;
}

bool CopyModelFolder(const FString& SourceDirectory, const FString& TargetDirectory, FString& OutError)
{
	IFileManager::Get().DeleteDirectory(*TargetDirectory, /*RequireExists*/ false, /*Tree*/ true);
	TArray<FString> Files;
	IFileManager::Get().FindFilesRecursive(Files, *SourceDirectory, TEXT("*"), /*Files*/ true, /*Directories*/ false);
	if (Files.IsEmpty())
	{
		OutError = FString::Printf(TEXT("%s holds no files"), *SourceDirectory);
		return false;
	}
	for (const FString& File : Files)
	{
		FString RelativePath = File;
		FPaths::MakePathRelativeTo(RelativePath, *(SourceDirectory / TEXT("")));
		if (IFileManager::Get().Copy(*(TargetDirectory / RelativePath), *File) != COPY_OK)
		{
			OutError = FString::Printf(TEXT("%s does not copy to %s"), *File, *(TargetDirectory / RelativePath));
			return false;
		}
	}
	return true;
}

FString GetPluginTestsDirectory()
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("TextureSynthesis"));
	return Plugin.IsValid() ? FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir() / TEXT("Tests")) : FString();
}

FString GetLooseResourcesForParity(FAutomationTestBase& Test)
{
	const FString Resources = GetPluginResourcesDirectory();
	if (Resources.IsEmpty() || !IFileManager::Get().DirectoryExists(*Resources))
	{
		Test.AddInfo(TEXT("The plugin's loose Resources folder is not in this workspace; the comparison of the default TS config asset with it is skipped."));
		return FString();
	}
	return Resources;
}
}

#endif // WITH_DEV_AUTOMATION_TESTS
