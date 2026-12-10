// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#if WITH_EDITOR

class UCurveTable;

// Editor-side curve-table-editor-utils operations callable from the runtime Engine module.
// ChangeInfo is FCurveTableEditorUtils::ECurveTableChangeInfo erased to int32 (RowData=0, RowList=1).
class IEditorCurveTableEditorUtilsProvider
{
public:
	virtual ~IEditorCurveTableEditorUtilsProvider() = default;

	virtual void BroadcastPostChange(UCurveTable* DataTable, int32 ChangeInfo) = 0;
	virtual void BroadcastPreChange(UCurveTable* DataTable, int32 ChangeInfo) = 0;
};

extern ENGINE_API IEditorCurveTableEditorUtilsProvider* GEditorCurveTableEditorUtilsProvider;

#endif // WITH_EDITOR
