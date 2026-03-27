// Copyright Epic Games, Inc. All Rights Reserved.

#include "ComputeFramework/EditableComputeGraph.h"
#include "ComputeFramework/KernelPinCustomization.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"

class FEditableComputeGraphEditorModule : public IModuleInterface
{
public:
	void StartupModule() override
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.RegisterCustomPropertyTypeLayout(FKernelPin::StaticStruct()->GetFName(),	FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FKernelPinCustomization::MakeInstance));
	}

	void ShutdownModule() override
	{
		if (FModuleManager::Get().IsModuleLoaded("PropertyEditor"))
		{
			FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
			PropertyModule.UnregisterCustomPropertyTypeLayout(FKernelPin::StaticStruct()->GetFName());
		}
	}
};

IMPLEMENT_MODULE(FEditableComputeGraphEditorModule, EditableComputeGraphEditor)
