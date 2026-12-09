// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "Delegates/Delegate.h"
#include "Templates/SharedPointer.h"

#include "PrefabEditorViewportCapabilityColumns.generated.h"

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
