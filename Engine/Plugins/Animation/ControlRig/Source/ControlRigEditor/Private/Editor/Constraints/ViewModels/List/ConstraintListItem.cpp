// Copyright Epic Games, Inc. All Rights Reserved.

#include "ConstraintListItem.h"

#include "ConstraintsManager.h"
#include "LevelEditorViewport.h"

namespace UE::ControlRigEditor
{
bool FConstraintListItem::IsStaticConstraint() const
{
	UTickableConstraint* ConstraintPin = Constraint.Get();
	if (!ConstraintPin)
	{
		return false;
	}

	const UWorld* World = GCurrentLevelEditingViewportClient ? GCurrentLevelEditingViewportClient->GetWorld() : nullptr;
	const UConstraintsManager* Manager = UConstraintsManager::Find(World);
	return Manager && Manager->IsStaticConstraint(ConstraintPin);
}
}