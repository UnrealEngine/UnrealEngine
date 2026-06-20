// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorUndoClient.h"
#include "EditorUndoClientRegistrar.h"

FEditorUndoClient::~FEditorUndoClient()
{
	UnregisterEditorUndoClient(this);
}

FSelfRegisteringEditorUndoClient::FSelfRegisteringEditorUndoClient()
{
	RegisterEditorUndoClient(this);
}
