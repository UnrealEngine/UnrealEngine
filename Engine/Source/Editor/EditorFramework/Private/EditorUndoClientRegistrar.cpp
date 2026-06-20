// Copyright Epic Games, Inc. All Rights Reserved.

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
