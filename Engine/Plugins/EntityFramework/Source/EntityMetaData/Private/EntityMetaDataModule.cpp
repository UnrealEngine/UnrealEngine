// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Editor.h"
#include "EntityWorldMetaData.h"
#include "EntityWorldMetaDataProvider.h"
#include "Features/IModularFeatures.h"
#include "Modules/ModuleManager.h"

class FEntityMetaDataModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		PreLoadWorldPackageHandle = FEditorDelegates::OnPreLoadWorldPackage.AddStatic(&UEntityWorldMetaData::OnPreLoadWorldPackage);
		IModularFeatures::Get().RegisterModularFeature(UE::SceneGraphAPI::IEntityMetaDataProvider::GetModularFeatureName(), &MetaDataProvider);
	}

	virtual void ShutdownModule() override
	{
		FEditorDelegates::OnPreLoadWorldPackage.Remove(PreLoadWorldPackageHandle);
		PreLoadWorldPackageHandle.Reset();
		IModularFeatures::Get().UnregisterModularFeature(UE::SceneGraphAPI::IEntityMetaDataProvider::GetModularFeatureName(), &MetaDataProvider);
	}

private:
	FDelegateHandle PreLoadWorldPackageHandle;
	UE::EntityMetaData::FEntityWorldMetaDataProvider MetaDataProvider;
};

IMPLEMENT_MODULE(FEntityMetaDataModule, EntityMetaData);
