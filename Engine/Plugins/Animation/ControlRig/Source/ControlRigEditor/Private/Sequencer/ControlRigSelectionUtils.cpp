// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigSelectionUtils.h"

#include "AnimDetails/AnimDetailsProxyManager.h"
#include "AnimDetails/AnimDetailsSelection.h"
#include "EditMode/ControlRigEditMode.h"

namespace UE::ControlRig
{
bool IsAnimDetailsChangingSelection(FControlRigEditMode& InControlMode)
{
	UAnimDetailsProxyManager* DetailsProxyManager = InControlMode.GetAnimDetailsProxyManager();
	
	UAnimDetailsSelection* DetailsSelection = DetailsProxyManager ? DetailsProxyManager->GetAnimDetailsSelection() : nullptr;
	const bool bIsDetailsChangingSelection = DetailsSelection && DetailsSelection->IsAnimLayersChangingSelection();
	
	return bIsDetailsChangingSelection;
}
}
