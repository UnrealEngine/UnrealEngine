// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modification/CurveEditorCommandChange.h"
#include "Modification/Keys/Data/GenericCurveChangeData.h"

namespace UE::CurveEditor
{
/**
 * Captures any changes to keys including and limited to:
 * - Move keys,
 * - Add new keys,
 * - Remove keys,
 * - Change key attributes,
 * - Change curve attributes
 */
class FGenericCurveChangeCommand : public FCurveEditorCommandChange
{
public:

	explicit FGenericCurveChangeCommand(TSharedPtr<FCurveEditor> InCurveEditor, FGenericCurveChangeData InDeltaChange)
		: FCurveEditorCommandChange(MoveTemp(InCurveEditor))
		, DeltaChange(MoveTemp(InDeltaChange))
	{}

	//~ Begin FChange Interface
	virtual void Apply(UObject* Object) override;
	virtual void Revert(UObject* Object) override;
	virtual SIZE_T GetSize() const override;
	//~ End FChange Interface

private:

	/** The change made to the selection. */
	const FGenericCurveChangeData DeltaChange;
};
}
