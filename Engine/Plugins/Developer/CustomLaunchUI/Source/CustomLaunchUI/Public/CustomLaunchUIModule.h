// Copyright Epic Games, Inc. All Rights Reserved.


#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

namespace CustomLaunchUI
{
	class ILaunchProfileMarshallerFactory;
	class FLaunchExtension;
};

/*
 * Interface for CustomLaunchUI module
 */
class CUSTOMLAUNCHUI_API ICustomLaunchUIModule : public IModuleInterface
{
public:
	/**
	* Singleton-like access to the Custom Launch UI module instance
	* @return Returns ICustomLaunchUIModule singleton instance, loading the module on demand if needed
	*/
	static inline ICustomLaunchUIModule& Get()
	{
		return FModuleManager::LoadModuleChecked<ICustomLaunchUIModule>("CustomLaunchUI");
	}

	/**
	* Singleton-like access to the Custom Launch UI module instance
	* @return Returns ICustomLaunchUIModule singleton instance if it is loaded
	*/
	static inline ICustomLaunchUIModule* TryGet()
	{
		return FModuleManager::GetModulePtr<ICustomLaunchUIModule>("CustomLaunchUI");
	}



	/**
	 * Registers a marhaller factory, for defining the layout & fields for editing an ILauncherProfile
	 */
	virtual void RegisterMarshaller( TSharedRef<CustomLaunchUI::ILaunchProfileMarshallerFactory> MarshallerFactory ) = 0;

	/**
	 * Unregisters a previously-registered marshaller factory
	 */
	virtual void UnregisterMarshaller( TSharedRef<CustomLaunchUI::ILaunchProfileMarshallerFactory> MarshallerFactory ) = 0;



	/**
	 * Registers an extension
	 */
	virtual void RegisterExtension( TSharedRef<CustomLaunchUI::FLaunchExtension> Extension ) = 0;

	/**
	 * Unregisters a previously-registered extension
	 */
	virtual void UnregisterExtension( TSharedRef<CustomLaunchUI::FLaunchExtension> Extension ) = 0;
};

