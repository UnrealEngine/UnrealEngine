// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Operations/DragAndDrop/CVars.h"

namespace UE::Editor::DataStorage::Operations
{

bool bUseDropOperations = true;
static FAutoConsoleVariableRef CVarUseDropOperations(
	TEXT("DragAndDrop.UseOperations"),
	bUseDropOperations,
	TEXT("Enable the new Operations workflow for the level editor drag and drop."),
	ECVF_Default);
	
bool UseDropOperations()
{
	return bUseDropOperations;
}

IConsoleVariable& GetUseDropOperationsCVar()
{
	return *CVarUseDropOperations;
}
	
static int32 PlacementSubsystemPriority = 1;
static FAutoConsoleVariableRef CVarPlacementSubsystemPriority(
	TEXT("DragAndDrop.PlacementSubsystemPriority"),
	PlacementSubsystemPriority,
	TEXT("Priority of the legacy placement subsystem as a teds drag&drop operation."),
	ECVF_Default);

int32 GetPlacementSubsystemPriority()
{
	return PlacementSubsystemPriority;
}

IConsoleVariable& GetPlacementSubsystemPriorityCVar()
{
	return *CVarPlacementSubsystemPriority;
}
	
}
