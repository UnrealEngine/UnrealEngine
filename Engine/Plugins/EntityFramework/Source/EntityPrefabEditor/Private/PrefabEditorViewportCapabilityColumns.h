// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "Delegates/Delegate.h"
#include "Templates/SharedPointer.h"

#include "PrefabEditorViewportCapabilityColumns.generated.h"

class FUICommandList;
class SEditorViewport;
class SWidget;

/**
 * Adds an overlay widget on top of the viewport at the given ZOrder. INDEX_NONE means "on top".
 */
DECLARE_DELEGATE_TwoParams(FViewportAddOverlay, TSharedRef<SWidget> /*OverlayWidget*/, int32 /*ZOrder*/);

/**
 * Removes an overlay widget previously added through FViewportAddOverlay.
 */
DECLARE_DELEGATE_OneParam(FViewportRemoveOverlay, TSharedRef<SWidget> /*OverlayWidget*/);

/*
 * Capability columns for viewport widgets created through a TEDS UI widget purpose.
 *
 * A widget adds one of these for each thing it can do, so the *presence* of the column is the interface check: if
 * GetColumn<FViewportInvalidationColumn>(WidgetRow) returns non-null then this viewport supports invalidation, and if
 * it does not, the host simply skips that call. A viewport supplied by another plugin can therefore opt into as little
 * as it likes without the host having to know which widget it got.
 */

/**
 * The viewport can be told that what it displays is out of date and needs to be redrawn. Required by any editor that
 * does not run its viewports in realtime.
 */
USTRUCT(meta = (DisplayName = "Viewport invalidation"))
struct FViewportInvalidationColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TSharedPtr<FSimpleMulticastDelegate> OnInvalidate;
};

/**
 * The viewport has interaction behaviours (gizmos, click/drag handling) that need to be set up once the editor has
 * finished initializing.
 */
USTRUCT(meta = (DisplayName = "Viewport interaction setup"))
struct FViewportInteractionSetupColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TSharedPtr<FSimpleDelegate> OnInitializeInteraction;
};

/**
 * The viewport has its own command bindings that the host should merge into the toolkit's command list, so that the
 * viewport's shortcuts work while any part of the editor has focus.
 */
USTRUCT(meta = (DisplayName = "Viewport command list"))
struct FViewportCommandListColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TSharedPtr<FUICommandList> CommandList;
};

/**
 * The viewport can take keyboard focus, which the layout does when a pane becomes active.
 */
USTRUCT(meta = (DisplayName = "Viewport keyboard focus"))
struct FViewportKeyboardFocusColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TSharedPtr<FSimpleDelegate> OnSetKeyboardFocus;
};

/**
 * The viewport can produce a high resolution screenshot of itself.
 */
USTRUCT(meta = (DisplayName = "Viewport screenshot"))
struct FViewportScreenshotColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TSharedPtr<FSimpleDelegate> OnTakeHighResScreenshot;
};

/**
 * The viewport accepts overlay widgets drawn on top of it, which is how modal tools put their accept/cancel UI in the
 * viewport. The pair is one capability with a symmetric contract, so both delegates live in the same column.
 */
USTRUCT(meta = (DisplayName = "Viewport overlay"))
struct FViewportOverlayColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TSharedPtr<FViewportAddOverlay> AddOverlay;
	TSharedPtr<FViewportRemoveOverlay> RemoveOverlay;
};

/**
 * The widget on this row genuinely derives from SEditorViewport.
 */
USTRUCT(meta = (DisplayName = "Viewport is an SEditorViewport"))
struct FViewportEditorViewportColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TWeakPtr<SEditorViewport> EditorViewport;
};
