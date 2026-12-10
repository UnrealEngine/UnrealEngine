// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "DataStorage/CommonTypes.h"

#include "EditorDataScopeColumns.generated.h"

class FEditorModeTools;
class UWorld;

/**
 * Tag applied to all scope rows created via AddScopeRow.
 * Used to identify Editor Scope Tree rows in the TEDS debugger.
 */
USTRUCT(meta = (DisplayName = "Data Storage Scope Data"))
struct FDataStorageScopeDataTag : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/**
 * One scope an editing session has open: something opened for editing, plus the editor-object subtree its content lives in.
 */
USTRUCT(meta = (DisplayName = "Editing Verse Scope Entry"))
struct FEditingVerseScopeEntry
{
	GENERATED_BODY()

	/** VersePath of what is being edited at this scope. Access-specifier visibility resolves against it via FVersePathRegistry::CanAccess(ContextPath, TargetPath). */
	UPROPERTY()
	FString VersePath;

	/** Root of this scope's editor-object subtree. A row belongs to this entry when it sits at or under this row. */
	UPROPERTY()
	FTedsRowHandle RootRow;
};

/**
 * The stack of scopes an editing session currently has open, published by whatever owns the session onto its root scope row. Stepping
 * into something nested pushes an entry; stepping back out pops it.
 *
 * The bottom entry belongs to whoever opened the session and is theirs to maintain; everything above it belongs to whatever pushed it.
 */
USTRUCT(meta = (DisplayName = "Editing Verse Scope Stack"))
struct FEditingVerseScopeStack : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	/** Outermost first, so the last entry is the innermost open scope. Each entry's RootRow sits under the previous entry's */
	UPROPERTY()
	TArray<FEditingVerseScopeEntry> Stack;
};

/**
 * Captures the callstack at the point where a scope row was created via AddScopeRow.
 * Used by the Scope Hierarchy debugger tab to show where each scope row originated.
 */
USTRUCT(meta = (DisplayName = "Scope Row Source Info"))
struct FScopeRowSourceInfo : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	static constexpr int32 MaxCallstackDepth = 64;

	uint64 Callstack[MaxCallstackDepth] = {};
	int32 CallstackDepth = 0;
};

/**
 * The mode manager for the editor that created this scope row. Read by descendant widgets that need to drive a
 * viewport interaction (e.g. the TEDS viewport picker eyedropper).
 */
USTRUCT(meta = (DisplayName = "Editor Mode Tools Scope"))
struct FEditorModeToolsScope : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TWeakPtr<FEditorModeTools> ModeTools;
};

/**
 * The world shown by the surface that owns this scope row, e.g. the world a Scene Outliner represents. Read by descendants that create
 * content for that surface, since it can differ from the world the editing session was opened on (e.g. an Outliner showing a PIE world).
 */
USTRUCT(meta = (DisplayName = "Editor World Scope"))
struct FEditorWorldScope : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TWeakObjectPtr<UWorld> World;
};

namespace UE::Editor::DataStorage
{
	using FScopeDataTag = FDataStorageScopeDataTag;
	using FEditingScopeColumn = FEditingVerseScopeStack;
	using FScopeSourceInfoColumn = FScopeRowSourceInfo;
}
