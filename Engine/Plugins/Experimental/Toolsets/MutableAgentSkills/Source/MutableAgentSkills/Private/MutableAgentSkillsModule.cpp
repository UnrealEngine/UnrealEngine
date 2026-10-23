// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

// The module only holds agent skills (MutableAgentSkills.h), which the toolset registry discovers by class. The tools
// they teach are UCustomizableObjectScriptingSubsystem's, in the CustomizableObjectEditor module.
IMPLEMENT_MODULE(FDefaultModuleImpl, MutableAgentSkills)
