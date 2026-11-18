// Copyright Epic Games, Inc. All Rights Reserved.

#include "Editor.h"
#include "EntityWorldMetaData.h"
#include "Modules/ModuleManager.h"

class FEntityMetaDataModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		PreLoadWorldPackageHandle = FEditorDelegates::OnPreLoadWorldPackage.AddStatic(&UEntityWorldMetaData::OnPreLoadWorldPackage);
	}

	virtual void ShutdownModule() override
	{
		FEditorDelegates::OnPreLoadWorldPackage.Remove(PreLoadWorldPackageHandle);
		PreLoadWorldPackageHandle.Reset();
	}

private:
	FDelegateHandle PreLoadWorldPackageHandle;
};

IMPLEMENT_MODULE(FEntityMetaDataModule, EntityMetaData);
