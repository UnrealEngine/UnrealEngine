// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Assets/AssetTypes.h"
#include "Logging/LogMacros.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/ToolsetRegistry.h"

#include "VerseAssetReferenceConverter.h"

DEFINE_LOG_CATEGORY_STATIC(LogVerseAssetsToolset, Log, All);

/** Registers the Verse asset reference converter with the toolset registry for the editor's lifetime. */
class FVerseAssetsToolsetModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UE::ToolsetRegistry::FToolsetRegistry* Registry = UE::ToolsetRegistry::FToolsetRegistry::Get();
		UE_LOGF(LogVerseAssetsToolset, Verbose, "StartupModule: toolset registry %ls", Registry ? TEXT("available") : TEXT("unavailable"));
		if (Registry)
		{
			AssetReferenceConverter = MakeShared<FVerseAssetReferenceConverter>();
			Registry->RegisterConverter(AssetReferenceConverter, UVerseAssetPtr::StaticClass());
		}
	}

	virtual void ShutdownModule() override
	{
		if (UE::ToolsetRegistry::FToolsetRegistry* Registry = AssetReferenceConverter ? UE::ToolsetRegistry::FToolsetRegistry::Get() : nullptr)
		{
			Registry->UnregisterConverter(AssetReferenceConverter);
		}
		AssetReferenceConverter.Reset();
	}

private:
	TSharedPtr<FVerseAssetReferenceConverter> AssetReferenceConverter;
};

IMPLEMENT_MODULE(FVerseAssetsToolsetModule, VerseAssetsToolset)
