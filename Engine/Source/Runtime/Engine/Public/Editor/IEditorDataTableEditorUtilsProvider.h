// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#if WITH_EDITOR

class UDataTable;

// Editor-side data-table-editor-utils operations callable from the runtime Engine module.
// ChangeInfo is FDataTableEditorUtils::EDataTableChangeInfo erased to int32 (RowData=0, RowList=1).
class IEditorDataTableEditorUtilsProvider
{
public:
	virtual ~IEditorDataTableEditorUtilsProvider() = default;

	virtual void BroadcastPostChange(UDataTable* DataTable, int32 ChangeInfo) = 0;
	virtual void BroadcastPreChange(UDataTable* DataTable, int32 ChangeInfo) = 0;
};

extern ENGINE_API IEditorDataTableEditorUtilsProvider* GEditorDataTableEditorUtilsProvider;

#endif // WITH_EDITOR
