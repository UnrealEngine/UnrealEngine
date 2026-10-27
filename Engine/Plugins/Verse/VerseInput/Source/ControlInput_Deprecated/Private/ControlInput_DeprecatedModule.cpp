// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

/**
 * This is the soon to be deprecated "ControlInput" module, which contains the verse 
 * definitions for the old 'UnrealEngine.com/ControlInput'.
 * 
 * This is being deprecated in favor of a verse module called just 'Verse.org/Input'
 */
class FControlInput_DeprecatedModule final : public IModuleInterface
{
};

IMPLEMENT_MODULE(FControlInput_DeprecatedModule, ControlInput_Deprecated)
