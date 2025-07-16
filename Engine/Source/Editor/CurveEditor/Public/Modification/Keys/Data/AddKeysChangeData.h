// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CurveKeyDataMap.h"

namespace UE::CurveEditor
{
struct FAddKeysChangeData
{
	/**
	 * On undo, remove the FKeyDataSnapshot::Keys.
	 * On redo, add back FKeyDataSnapshot::Keys together with the saved positions and attributes.
	 */
	TMap<FCurveModelID, FCurveKeyData> SavedCurveState;
	
	bool HasChanges() const { return !SavedCurveState.IsEmpty(); }
	operator bool() const { return HasChanges(); }
	SIZE_T GetAllocatedSize() const { return FCurveKeyData::GetAllocatedSize(SavedCurveState); }
};
}
