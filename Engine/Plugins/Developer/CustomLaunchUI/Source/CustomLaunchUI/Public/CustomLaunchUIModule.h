// Copyright Epic Games, Inc. All Rights Reserved.


#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

namespace CustomLaunchUI
{
	class ILaunchProfileMarshallerFactory;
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
		return FModuleManager::LoadModuleChecked<ICustomLaunchUIModule>("CustomLaunchUIModule");
	}


	/**
	 * Registers a marhaller factory, for defining the layout & fields for editing an ILauncherProfile
	 */
	virtual void RegisterMarshaller( TSharedRef<CustomLaunchUI::ILaunchProfileMarshallerFactory> MarshallerFactory ) = 0;

	/**
	 * Unregisters a previously-registered marshaller factory
	 */
	virtual void UnregisterMarshaller( TSharedRef<CustomLaunchUI::ILaunchProfileMarshallerFactory> MarshallerFactory ) = 0;
};

