// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditorUndoClientRegistrar.h"

namespace
{
	IEditorUndoClientRegistrar* GEditorUndoClientRegistrar = nullptr;
}

void SetEditorUndoClientRegistrar(IEditorUndoClientRegistrar* InRegistrar)
{
	GEditorUndoClientRegistrar = InRegistrar;
}

IEditorUndoClientRegistrar* GetEditorUndoClientRegistrar()
{
	return GEditorUndoClientRegistrar;
}

void RegisterEditorUndoClient(FEditorUndoClient* Client)
{
	if (GEditorUndoClientRegistrar)
	{
		GEditorUndoClientRegistrar->RegisterClient(Client);
	}
}

void UnregisterEditorUndoClient(FEditorUndoClient* Client)
{
	if (GEditorUndoClientRegistrar)
	{
		GEditorUndoClientRegistrar->UnregisterClient(Client);
	}
}
