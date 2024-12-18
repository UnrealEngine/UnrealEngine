// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logging/LogMacros.h"
#include "Modules/ModuleManager.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"


class FLiveLinkHubDeviceComponent;
class FSpawnTabArgs;
class IDetailsView;
class SDockTab;
class SWidget;
class ULiveLinkDevice;


DECLARE_LOG_CATEGORY_EXTERN(LogLiveLinkDevice, Log, All);


class FLiveLinkDeviceModule : public IModuleInterface
{
public:
	static const FName DevicesTabName;
	static const FName DeviceDetailsTabName;

	/**
	 * Singleton-like access to this module's interface.  This is just for convenience!
	 * Beware of calling this during the shutdown phase, though.  Your module might have been unloaded already.
	 *
	 * @return Returns singleton instance, loading the module on demand if needed
	 */
	static FLiveLinkDeviceModule& Get()
	{
		static const FName ModuleName = "LiveLinkDevice";
		return FModuleManager::LoadModuleChecked<FLiveLinkDeviceModule>(ModuleName);
	}

	//~ Begin IModuleInterface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	//~ End IModuleInterface

	void DeviceSelectionChanged(ULiveLinkDevice* InSelectedDevice);

private:
	TSharedRef<SWidget> OnGenerateAddDeviceMenu();
	TSharedRef<SDockTab> OnSpawnDevicesTab(const FSpawnTabArgs& InSpawnTabArgs);
	TSharedRef<SDockTab> OnSpawnDeviceDetailsTab(const FSpawnTabArgs& InSpawnTabArgs);

private:
	TSharedPtr<FLiveLinkHubDeviceComponent> LLHComponent;
	TSharedPtr<IDetailsView> DetailsView;
	TWeakObjectPtr<ULiveLinkDevice> WeakSelectedDevice;
};
