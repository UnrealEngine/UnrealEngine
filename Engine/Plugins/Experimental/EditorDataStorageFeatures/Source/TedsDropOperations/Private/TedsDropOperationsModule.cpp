// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsDropOperationsModule.h"

#include "Modules/ModuleManager.h"

namespace UE::Editor::DragAndDrop
{

void FTedsDropOperationsModule::StartupModule()
{
	IModuleInterface::StartupModule();
}

void FTedsDropOperationsModule::ShutdownModule()
{
	IModuleInterface::ShutdownModule();
}

}

IMPLEMENT_MODULE(UE::Editor::DragAndDrop::FTedsDropOperationsModule, TedsDropOperations);
