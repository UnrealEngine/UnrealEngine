// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

#include "PropertyEditorModule.h"
#include "Customizations/TakeDiscoveryExpressionCustomization.h"
#include "Templates/SharedPointer.h"

class FMonoVideoLiveLinkDeviceModule : public IModuleInterface
{
public:

	void StartupModule()
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.RegisterCustomPropertyTypeLayout(FTakeDiscoveryExpression::StaticStruct()->GetFName(),
			FOnGetPropertyTypeCustomizationInstance::CreateRaw(this, &FMonoVideoLiveLinkDeviceModule::GetTakeDiscoveryExpressionCustomization));
	}

	void ShutdownModule()
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.UnregisterCustomPropertyTypeLayout(FTakeDiscoveryExpression::StaticStruct()->GetFName());
	}

private:

	TSharedRef<IPropertyTypeCustomization> GetTakeDiscoveryExpressionCustomization()
	{
		return MakeShared<FTakeDiscoveryExpressionCustomization>();
	}
};

IMPLEMENT_MODULE(FMonoVideoLiveLinkDeviceModule, MonoVideoLiveLinkDevice)