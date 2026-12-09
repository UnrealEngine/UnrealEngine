// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsAssetDataModule.h"

#include "CB/TagsMetadataCache.h"
#include "CB/TedsAssetDataCBDataSource.h"
#include "CoreGlobals.h"
#include "DataStorage/Features.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"
#include "TedsAssetData.h"
#include "TedsAssetDataStyle.h"
#include "Widgets/Pickers/TedsPickerConfig.h"

IMPLEMENT_MODULE(UE::Editor::AssetData::FTedsAssetDataModule, TedsAssetData);

namespace UE::Editor::AssetData
{

namespace Private
{
TAutoConsoleVariable<bool> CVarTEDSAssetDataStorage(TEXT("TEDS.AssetDataStorage"), true, TEXT("When true we will activate a wrapper that store the a copy of the asset data including the in memory change from the asset registry into TEDS.")
	, FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
	{
		const bool bIsEnabled = Variable->GetBool();
		FTedsAssetDataModule& Module = FTedsAssetDataModule::GetChecked();

		if (bIsEnabled)
		{
			Module.EnableTedsAssetRegistryStorage();
		}
		else
		{
			Module.DisableTedsAssetRegistryStorage();
		}
	}));
} // namespace Private

void FTedsAssetDataModule::StartupModule()
{
	UE::TedsAssetData::FTedsAssetDataStyle::Register();

	if (Private::CVarTEDSAssetDataStorage.GetValueOnGameThread())
	{
		EnableTedsAssetRegistryStorage();
	}
}

void FTedsAssetDataModule::ShutdownModule()
{
	UTedsPickerConfig::Shutdown();

	UE::Editor::DataStorage::OnEditorDataStorageFeaturesEnabled().RemoveAll(this);

	UE::TedsAssetData::FTedsAssetDataStyle::Unregister();
}

FTedsAssetDataModule* FTedsAssetDataModule::Get()
{
	return FModuleManager::Get().LoadModulePtr<FTedsAssetDataModule>(TEXT("TedsAssetData"));
}

FTedsAssetDataModule& FTedsAssetDataModule::GetChecked()
{
	return FModuleManager::Get().LoadModuleChecked<FTedsAssetDataModule>(TEXT("TedsAssetData"));
}

void FTedsAssetDataModule::EnableTedsAssetRegistryStorage()
{
	using namespace UE::Editor::DataStorage;
	if (!AssetRegistryStorage)
	{
		FModuleManager::Get().LoadModuleChecked(TEXT("TypedElementFramework"));
		if (AreEditorDataStorageFeaturesEnabled())
		{
			InitAssetRegistryStorage();
		}
		else
		{
			OnEditorDataStorageFeaturesEnabled().AddRaw(this, &FTedsAssetDataModule::InitAssetRegistryStorage);
		}

		if (!Private::CVarTEDSAssetDataStorage.GetValueOnGameThread())
		{
			Private::CVarTEDSAssetDataStorage.AsVariable()->Set(true);
		}
	}
}

void FTedsAssetDataModule::DisableTedsAssetRegistryStorage()
{
	if (AssetRegistryStorage)
	{
		AssetRegistryStorage.Reset();

		if (Private::CVarTEDSAssetDataStorage.GetValueOnGameThread())
		{
			Private::CVarTEDSAssetDataStorage.AsVariable()->Set(false);
		}
	}
}

bool FTedsAssetDataModule::IsTedsAssetRegistryStorageEnabled() const
{
	return AssetRegistryStorage.IsValid();
}

bool FTedsAssetDataModule::IsAssetDataMetadataStorageEnabled() const
{
	return AssetDataCBDataSource && AssetDataCBDataSource->IsMetadataStorageEnabled();
}

void FTedsAssetDataModule::ProcessDependentEvents()
{
	if (Private::FTedsAssetData* Storage = AssetRegistryStorage.Get())
	{
		Storage->ProcessAllEvents();
	}
}

void FTedsAssetDataModule::InitAssetRegistryStorage()
{
	using namespace UE::Editor::DataStorage;
	ICoreProvider& MutableDataStorage = *GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);

	AssetDataCBDataSource = MakeUnique<Private::FTedsAssetDataCBDataSource>(MutableDataStorage);
	AssetRegistryStorage = MakeUnique<Private::FTedsAssetData>(MutableDataStorage);
	AssetRegistryStorage->SetColumnPopulator(AssetDataCBDataSource.Get());

	OnAssetRegistryStorageInitDelegate.Broadcast();
}

void FTedsAssetDataModule::EnableAssetDataMetadataStorage()
{
	if (AssetDataCBDataSource)
	{
		AssetDataCBDataSource->EnableMetadataStorage(true);
	}
}

void FTedsAssetDataModule::DisableAssetDataMetadataStorage()
{
	if (AssetDataCBDataSource)
	{
		AssetDataCBDataSource->EnableMetadataStorage(false);
	}
}

FSimpleMulticastDelegate& FTedsAssetDataModule::OnAssetRegistryStorageInit()
{
	return OnAssetRegistryStorageInitDelegate;
}

Private::FTagsMetadataCache& FTedsAssetDataModule::GetTagsMetadataCache()
{
	check(IsInGameThread());

	if (!TagsMetadataCache)
	{
		TagsMetadataCache = MakeUnique<Private::FTagsMetadataCache>();
	}
	return *TagsMetadataCache;
}
}// namespace UE::Editor::AssetData
