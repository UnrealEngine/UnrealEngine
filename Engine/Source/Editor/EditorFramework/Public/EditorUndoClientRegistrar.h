// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class FEditorUndoClient;

/**
 * Backend for FEditorUndoClient registration. The editor (UnrealEd, over GEditor) registers an
 * implementation at startup, so FEditorUndoClient can live in EditorFramework (below UnrealEd) and
 * editor modules can implement it without depending on UnrealEd. Unbound (e.g. no editor engine) =>
 * registration is a no-op.
 */
class IEditorUndoClientRegistrar
{
public:
	virtual ~IEditorUndoClientRegistrar() = default;

	virtual void RegisterClient(FEditorUndoClient* Client) = 0;
	virtual void UnregisterClient(FEditorUndoClient* Client) = 0;
};

/** Registers (or clears, with nullptr) the active undo-client registrar. Called by UnrealEd at startup. */
EDITORFRAMEWORK_API void SetEditorUndoClientRegistrar(IEditorUndoClientRegistrar* InRegistrar);
EDITORFRAMEWORK_API IEditorUndoClientRegistrar* GetEditorUndoClientRegistrar();

/** Registers an undo client with the active editor transactor (no-op if no registrar is set). */
EDITORFRAMEWORK_API void RegisterEditorUndoClient(FEditorUndoClient* Client);

/** Unregisters an undo client (no-op if no registrar is set). */
EDITORFRAMEWORK_API void UnregisterEditorUndoClient(FEditorUndoClient* Client);
