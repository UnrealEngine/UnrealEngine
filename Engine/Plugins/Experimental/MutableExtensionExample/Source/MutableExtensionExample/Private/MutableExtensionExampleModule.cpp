// Copyright Epic Games, Inc. All Rights Reserved.

#include "MutableExtensionExampleModule.h"

#include "MeshIdentity.h"
#include "MeshNoise.h"
#include "MuCO/ICustomizableObjectModule.h"


IMPLEMENT_MODULE(FMutableExtensionExampleModule, MutableExtensionExample);


void FMutableExtensionExampleModule::StartupModule()
{
	// TODO: Disable extension registration as a workaround to unblock Localization build crashes. 
	// This should only make the operations unavailable.

	//ICustomizableObjectModule& Module = ICustomizableObjectModule::Get();

	//Module.RegisterExternalOperation(FMeshIdentity::StaticStruct());
	//Module.RegisterExternalOperation(FMeshNoise::StaticStruct());
}


void FMutableExtensionExampleModule::ShutdownModule()
{
	// TODO: Disable extension registration as a workaround to unblock Localization build crashes. 
	// StaticStruct() result seems to be GC'd at this point, more investigation is needed.
	
	//ICustomizableObjectModule& Module = ICustomizableObjectModule::Get();

	//Module.UnregisterExternalOperation(FMeshIdentity::StaticStruct());
	//Module.UnregisterExternalOperation(FMeshNoise::StaticStruct());
}
