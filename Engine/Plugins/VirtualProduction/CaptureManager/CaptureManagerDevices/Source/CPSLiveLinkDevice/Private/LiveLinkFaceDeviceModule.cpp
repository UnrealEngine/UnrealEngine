// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modules/ModuleManager.h"

#include "PropertyEditorModule.h"

#include "LiveLinkFaceDevice.h"
#include "Customizations/ToggleConnectActionCustomization.h"
#include "Customizations/DeviceIpAddressCustomization.h"
#include "Customizations/DeviceSettingsCustomization.h"

class FCPSLiveLinkDeviceModule : public IModuleInterface
{
public:

	void StartupModule() override
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.RegisterCustomPropertyTypeLayout(FToggleConnectAction::StaticStruct()->GetFName(),
														FOnGetPropertyTypeCustomizationInstance::CreateRaw(this, &FCPSLiveLinkDeviceModule::GetToggleConnectCustomization));
		PropertyModule.RegisterCustomPropertyTypeLayout(FDeviceIpAddress::StaticStruct()->GetFName(),
														FOnGetPropertyTypeCustomizationInstance::CreateRaw(this, &FCPSLiveLinkDeviceModule::GetDeviceIpAddressCustomization));
		PropertyModule.RegisterCustomClassLayout(ULiveLinkFaceDeviceSettings::StaticClass()->GetFName(),
												 FOnGetDetailCustomizationInstance::CreateRaw(this, &FCPSLiveLinkDeviceModule::GetDeviceSettingsCustomization));

		CustomizationsToUnregister.Add({ FToggleConnectAction::StaticStruct()->GetFName(), false });
		CustomizationsToUnregister.Add({ FDeviceIpAddress::StaticStruct()->GetFName(), false });
		CustomizationsToUnregister.Add({ ULiveLinkFaceDeviceSettings::StaticClass()->GetFName(), true });
	}

	void ShutdownModule() override
	{
		if (UObjectInitialized())
		{
			FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

			for (const FCustomizations& Customization : CustomizationsToUnregister)
			{
				if (Customization.bIsClassLayout)
				{
					PropertyModule.UnregisterCustomClassLayout(Customization.Name);
				}
				else
				{
					PropertyModule.UnregisterCustomPropertyTypeLayout(Customization.Name);
				}
			}
		}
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

	TSharedRef<IDetailCustomization> GetDeviceSettingsCustomization()
	{
		return MakeShared<UE::CaptureManager::FDeviceSettingsCustomization>();
	}

	struct FCustomizations
	{
		FName Name;
		bool bIsClassLayout = false;
	};
	TArray<FCustomizations> CustomizationsToUnregister;
};

IMPLEMENT_MODULE(FCPSLiveLinkDeviceModule, CPSLiveLinkDevice);