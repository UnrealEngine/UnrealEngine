// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetEditorViewportLayout.h" // FAssetEditorViewportConstructionArgs
#include "DataStorage/CommonTypes.h"
#include "Delegates/Delegate.h"
#include "Math/Vector.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

#include "PrefabEditorViewportContextColumns.generated.h"

class FAdvancedPreviewScene;
class FEditorModeTools;
class FEditorViewportClient;

namespace verse
{
	class entity;
}

/**
 * Asks the editor hosting the viewport to frame the current selection in the given viewport client.
 * @see FEntityPrefabToolkit::FocusOnSelection
 */
DECLARE_DELEGATE_OneParam(FPrefabFocusOnSelection, FEditorViewportClient* /*TargetedClient*/);

/**
 * Asks the editor hosting the viewport to frame a world space point in the given viewport client.
 * @see FEntityPrefabToolkit::FocusOnClickedPoint
 */
DECLARE_DELEGATE_TwoParams(FPrefabFocusOnPoint, FEditorViewportClient* /*TargetedClient*/, const FVector3d& /*Location*/);

/*
 * Context columns for the "PrefabEditor.Viewport" widget purpose.
 *
 * These are written on the widget row by the prefab editor before/around widget construction and read by whichever
 * widget the purpose resolved to. They only use engine types, so that a viewport supplied by another plugin could be
 * written against them without seeing FEntityPrefabToolkit.
 */

/**
 * The root entity of the prefab being edited.
 */
USTRUCT(meta = (DisplayName = "Prefab editor root entity"))
struct FPrefabEditorRootEntityColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TWeakObjectPtr<verse::entity> RootEntity;
};

/**
 * The mode manager of the editor hosting the viewport. This is the handle for selection (GetEditorSelectionSet, and
 * through it the TEDS selection set name), for mode and gizmo state, and for FEditorViewportClient::SetModeTools.
 *
 *	TODO: This should be replaced with a column on the scope row instead so it can be shared between all widgets
 */
USTRUCT(meta = (DisplayName = "Prefab editor mode manager"))
struct FPrefabEditorModeManagerColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	FEditorModeTools* ModeManager = nullptr;
};

/**
 * The preview scene the viewport is expected to render, and the source of the show-flags command list the standard
 * viewport toolbar uses.
 */
USTRUCT(meta = (DisplayName = "Prefab editor preview scene"))
struct FPrefabEditorPreviewSceneColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	FAdvancedPreviewScene* PreviewScene = nullptr;
};

/**
 * Lets the viewport ask the editor to frame something. This is the reverse direction from the capability columns: the
 * editor provides these, the viewport calls them.
 */
USTRUCT(meta = (DisplayName = "Prefab editor focus request"))
struct FPrefabEditorFocusRequestColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TSharedPtr<FPrefabFocusOnSelection> OnRequestFocusOnSelection;
	TSharedPtr<FPrefabFocusOnPoint> OnRequestFocusOnPoint;
};

/**
 * Per pane construction input from the viewport layout: config key, parent layout, viewport type, realtime default and
 * the enabled attribute.
 *
 * This column is only valid during widget construction. The layout removes it as soon as ConstructWidget returns,
 * because ConstructionArgs::ParentLayout is a strong pointer to the layout that (transitively) owns the widget that
 * owns this row - keeping it would be a reference cycle that never frees.
 */
USTRUCT(meta = (DisplayName = "Prefab editor viewport construction args"))
struct FPrefabEditorViewportConstructionColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	FAssetEditorViewportConstructionArgs Args;
};
