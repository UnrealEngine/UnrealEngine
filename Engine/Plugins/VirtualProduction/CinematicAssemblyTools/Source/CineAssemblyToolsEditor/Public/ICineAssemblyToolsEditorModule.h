// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

/**
 * Interface for CineAssemblyToolsEditor module
 */
class ICineAssemblyToolsEditorModule : public IModuleInterface
{
public:
	/** Get the implementation instance for the module. */
	static ICineAssemblyToolsEditorModule& Get()
	{
		return FModuleManager::Get().GetModuleChecked<ICineAssemblyToolsEditorModule>("CineAssemblyToolsEditor");
	}

	/** Gets if this module is loaded. */
	static bool IsAvailable()
	{
		return FModuleManager::Get().IsModuleLoaded("CineAssemblyToolsEditor");
	}

	/** Virtual destructor. */
	virtual ~ICineAssemblyToolsEditorModule() = default;

	/** 
	 * Register a new production extension struct type. 
	 * 
	 * An ExtendedData production extension type is a USTRUCT type that is registered as additional data to each Production object.
	 * The struct must be a standard USTRUCT and registered to the productions using:
	 * 
	 * ```
	 * USTRUCT()
	 * struct FMyStruct 
	 * { 
	 *		GENERATED_BODY()
	 * 
	 *		UPROPERTY(EditAnywhere, Category=Default)
	 *		int MyIntMember;
	 * }
	 * 
	 * {
	 *		ICineAssemblyToolsEditorModule& CatEdModule = ICineAssemblyToolsEditorModule::Get();
	 *		CatEdModule.RegisterProductionExtension(*MyStruct::StaticStruct());
	 * }
	 * ```
	 * 
	 * Once registered, each production will have its own instance of the extended data struct type.
	 * See FCinematicProduction for more on how to access and modify the data.
	 */
	virtual void RegisterProductionExtension(const UScriptStruct& DataScriptStruct) = 0;

	/** Unregister a Production extension struct type. */
	virtual void UnregisterProductionExtension(const UScriptStruct& DataScriptStruct) = 0;
};
