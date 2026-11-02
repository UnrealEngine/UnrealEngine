// Copyright Epic Games, Inc. All Rights Reserved.

// UE 5.9 compat (MCP-29): the EditorViewport shim module has no code of its own (see EditorViewport.Build.cs).

#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, EditorViewport);
