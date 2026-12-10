// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"

#include "TedsRevisionControlColumns.generated.h"

namespace UE::Editor::RevisionControl
{
	inline static const FName MappingDomain = "SourceControl";
}

UENUM()
enum class ESCCModification
{
	None,
	Conflicted,
	Modified,
	Added,
	Removed,
	NotInDepot
};

/**
 * Aggregated revision control state for a package row.
 * Modification == ESCCModification::None means the file is source-controlled and has no local change.
 *
 */
USTRUCT(meta = (DisplayName = "Revision control state"))
struct FSccStateColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	// modification axis
	//
	ESCCModification Modification = ESCCModification::None;

	// state axis
	// A file can be modified (modification) and bIsLocked and bIsNotCurrent
	// The state is viewed as an additional bit flag on top of the modification
	//
	bool bIsExternallyLocked = false;
	bool bIsLocked = false;
	bool bIsExternallyEdited = false;
	bool bIsNotCurrent = false;
	bool bIsMerged = false;

	FName IconStyleSetName;
	FName IconStyleName;
	FName IconOverlayName;
	FText DisplayTooltip;
};

// tag used to trigger a file monitoring start
USTRUCT(meta = (DisplayName = "SCC status update required"))
struct FSCCStatusUpdateRequiredTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

// tag used to trigger a file monitoring stop
USTRUCT(meta = (DisplayName = "SCC status update ended"))
struct FSCCStatusUpdateEndedTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

// tag to indicate the Scc state has changed.
USTRUCT(meta = (DisplayName = "SCC state dirty"))
struct FSccStateDirtyTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

// Marker placed on an SCC status widget's row while that widget exists (i.e. its outliner row is
// generated / on screen) and removed when the widget is released.
USTRUCT(meta = (DisplayName = "Source control widget"))
struct FSccWidgetTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};
