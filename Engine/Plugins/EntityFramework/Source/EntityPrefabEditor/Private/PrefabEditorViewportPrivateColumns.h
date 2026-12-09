// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "Templates/SharedPointer.h"

#include "PrefabEditorViewportPrivateColumns.generated.h"

class FEntityPrefabToolkit;

/**
 * The prefab editor toolkit that owns this viewport widget row.
 *
 * Permanently private, contract for viewport widgets in the prefab editor are the context columns in PrefabEditorViewportContextColumns.h.
 * This column exists only because the built-in SEntityPrefabViewport's client, FEntityPrefabEditorViewportClient, requires a 
 * TSharedRef<FEntityPrefabToolkit> to construct. A viewport supplied by another plugin should not see this type.
 */
USTRUCT(meta = (DisplayName = "Prefab editor toolkit"))
struct FPrefabEditorToolkitColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TWeakPtr<FEntityPrefabToolkit> Toolkit;
};

/**
* The purpose namespace used when looking up editor's widgets with TEDS UI.
* 
* Stored during toolkit creation, it allows purpose ID variants for external tools.
*/
USTRUCT(meta = (DisplayName = "Widgets Purpose Namespace"))
struct FPrefabEditorWidgetsPurposeScopeInfo : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	FName PurposeNamespace;
};
