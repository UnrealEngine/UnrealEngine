// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DMXPIEManager.h"

#include "DMXSubsystem.h"
#include "Editor.h"
#include "Editor/EditorEngineDelegates.h"


FDMXPIEManager::FDMXPIEManager()
{
	UE::Editor::PIE::OnBegin.AddRaw(this, &FDMXPIEManager::OnBeginPIE);
	UE::Editor::PIE::OnEnd.AddRaw(this, &FDMXPIEManager::OnEndPIE);
}

FDMXPIEManager::~FDMXPIEManager()
{
	UE::Editor::PIE::OnBegin.RemoveAll(this);
	UE::Editor::PIE::OnEnd.RemoveAll(this);
}

void FDMXPIEManager::OnBeginPIE(const bool bIsSimulating)
{
	UDMXSubsystem::ClearDMXBuffers();
}

void FDMXPIEManager::OnEndPIE(const bool bIsSimulating)
{
	UDMXSubsystem::ClearDMXBuffers();
}
