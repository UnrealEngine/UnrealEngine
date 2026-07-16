// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Constraint.h"
#include "Internationalization/Text.h"
#include "UObject/WeakObjectPtr.h"

class UTickableConstraint;

namespace UE::ControlRigEditor
{
/** Payload describing a rejected attempt to create a constraint that would duplicate an existing one on the child. */
struct FDuplicateConstraintWarning
{
	/** Display label of the child that already has a constraint of this type (e.g. actor name). */
	FText ChildLabel;

	/** The constraint type that was rejected. */
	ETransformConstraintType ConstraintType = ETransformConstraintType::Parent;

	/** The existing constraint that the rejected one would have duplicated. Used to select it in the list. */
	TWeakObjectPtr<UTickableConstraint> ConflictingConstraint;
};
}
