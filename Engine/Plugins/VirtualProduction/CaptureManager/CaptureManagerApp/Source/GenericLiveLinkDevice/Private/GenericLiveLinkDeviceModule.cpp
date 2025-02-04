// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

#include "PropertyEditorModule.h"

#include "CPS/GenericLiveLinkCPSDevice.h"
#include "CPS/Customizations/ToggleConnectActionCustomization.h"
#include "CPS/Customizations/DeviceIpAddressCustomization.h"

class FGenericLiveLinkDeviceModule : public IModuleInterface
{
public:

	void StartupModule()
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.RegisterCustomPropertyTypeLayout(FToggleConnectAction::StaticStruct()->GetFName(),
														FOnGetPropertyTypeCustomizationInstance::CreateRaw(this, &FGenericLiveLinkDeviceModule::GetToggleConnectCustomization));
		PropertyModule.RegisterCustomPropertyTypeLayout(FDeviceIpAddress::StaticStruct()->GetFName(),
														FOnGetPropertyTypeCustomizationInstance::CreateRaw(this, &FGenericLiveLinkDeviceModule::GetDeviceIpAddressCustomization));
	}

	void ShutdownModule()
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.UnregisterCustomPropertyTypeLayout(FToggleConnectAction::StaticStruct()->GetFName());
	}

private:

	TSharedRef<IPropertyTypeCustomization> GetToggleConnectCustomization()
	{
		return MakeShared<FToggleConnectActionCustomization>();
	}

	TSharedRef<IPropertyTypeCustomization> GetDeviceIpAddressCustomization()
	{
		return MakeShared<FDeviceIpAddressCustomization>();
	}
};

IMPLEMENT_MODULE(FGenericLiveLinkDeviceModule, GenericLiveLinkDevice);