// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/Change.h"
#include "Templates/SharedPointerFwd.h"

#define UE_API CURVEEDITOR_API

class FCurveEditor;

namespace UE::CurveEditor
{
/** Base class for actions that support undo / redo in the curve editor. */
class FCurveEditorCommandChange : public FCommandChange
{
public:

	//~ Begin FChange Interface
	UE_API virtual bool HasExpired(UObject* InObject) const override;
	UE_API virtual FString ToString() const override;
	//~ End FChange Interface

protected:

	/** @return The curve editor associated with Object. */
	static UE_API TSharedPtr<FCurveEditor> GetCurveEditor(UObject* InObject);
};
}

#undef UE_API
