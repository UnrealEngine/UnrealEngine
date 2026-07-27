// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "DataStorage/CommonTypes.h"

#include "EditorDataScopeColumns.generated.h"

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
 * The VersePath of the asset/scope currently being edited by a tool.
 * Published on scope rows by editors (Level Editor, Prefab Editor, etc.)
 * so that downstream consumers can determine access-specifier visibility
 * via FVersePathRegistry::CanAccess(ContextPath, TargetPath).
 */
USTRUCT(meta = (DisplayName = "Editing Verse Scope"))
struct FEditingVerseScope : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY()
	FString EditingScopeVersePath;

	/** The root entity row whose editor-object hierarchy scopes this context (e.g. the level's level_entity). */
	UPROPERTY()
	FTedsRowHandle EditingScopeRootRow;
};

/**
 * A specific Verse scope published by tools with an escalated scope (e.g. prefab edit-in-place). It lives in a separate channel from
 * FEditingVerseScope so it can propagate down the scope hierarchy without shadowing it: only consumers that opt in read it, while everything
 * reading FEditingVerseScope still sees the surrounding default scope.
 */
USTRUCT(meta = (DisplayName = "Escalated Editing Verse Scope"))
struct FEscalatedEditingVerseScope : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY()
	FString EditingScopeVersePath;

	/** The root entity row of the prefab currently being edited in place. */
	UPROPERTY()
	FTedsRowHandle EditingScopeRootRow;
};

/**
 * Marks a row whose content is currently being utilized by Edit In Place mode (e.g. a prefab stepped into in the level). Scope consumers resolve
 * the escalated editing scope (FEscalatedEditingVerseScope) for tagged rows and the surrounding scope (FEditingVerseScope) for the rest.
 */
USTRUCT(meta = (DisplayName = "Edit In Place"))
struct FEditInPlaceTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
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

namespace UE::Editor::DataStorage
{
	using FScopeDataTag = FDataStorageScopeDataTag;
	using FEditingScopeColumn = FEditingVerseScope;
	using FScopeSourceInfoColumn = FScopeRowSourceInfo;
}
