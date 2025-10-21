// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Modules/ModuleManager.h"
#include "Widgets/Docking/SDockTab.h"

#define UE_API INSTANCEDATAOBJECTFIXUPTOOL_API

class FInstanceDataObjectFixupToolModule : public FDefaultModuleImpl
{
public:
	UE_API virtual void StartupModule() override;
	UE_API virtual void ShutdownModule() override;

	static FInstanceDataObjectFixupToolModule& Get()
	{
		return FModuleManager::LoadModuleChecked<FInstanceDataObjectFixupToolModule>("InstanceDataObjectFixupTool");
	}
	
	UE_API TSharedRef<SDockTab> CreateDataRecoveryToolTab(TOptional<FTopLevelAssetPath> ClassPath = {}) const;

	UE_API void CreateDataRecoveryToolDialog(const UObject* Instance, const UObject* Owner = nullptr) const;
};

#undef UE_API
