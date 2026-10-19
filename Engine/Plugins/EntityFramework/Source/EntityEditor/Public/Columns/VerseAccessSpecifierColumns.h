// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/CommonTypes.h"

#include "VerseAccessSpecifierColumns.generated.h"

/**
 * Whether Verse access specifiers are enforced in editor workflows, derived from the Verse.EnforceAccessSpecifierVisibility CVar
 * and the open Verse project's language version. The entity editor publishes it as scope data on the TEDS root scope, and it applies
 * editor-wide: no other scope should set it, since callers check it against different scopes and would disagree. Readers that cache
 * access results watch its GetScopeDataVersion to know when to refresh.
 */
USTRUCT(meta = (DisplayName = "Verse access specifier enforcement", Hidden))
struct FVerseAccessSpecifierEnforcementColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY()
	bool bEnforced = false;
};
