// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditMode/ControlRigEditModeUtil.h"

#include "ControlRig.h"
#include "Rigs/RigHierarchy.h"
#include "Transform/TransformConstraint.h"
#include "Transform/TransformConstraintUtil.h"

namespace UE::ControlRigEditMode
{

FExplicitRotationInteraction::FExplicitRotationInteraction(const FTransformContext& InContext,
	UControlRig* InControlRig,
	URigHierarchy* InHierarchy,
	FRigControlElement* InControlElement,
	const FTransform& InComponentWorldTransform)
		: TransformContext(InContext)
		, ControlRig(InControlRig)
		, Hierarchy(InHierarchy)
		, ControlElement(InControlElement)
		, ComponentWorldTransform(InComponentWorldTransform)
{}
	
bool FExplicitRotationInteraction::IsValid() const
{
	const bool bIsExplicitRotation = TransformContext.bRotation && TransformContext.Space == ETransformSpace::Explicit && !TransformContext.Rot.IsZero();
	if (!bIsExplicitRotation)
	{
		return false;
	}

	if (!ControlRig || !Hierarchy)
	{
		return false;
	}

	if (ControlRig->IsAdditive() || !Hierarchy->UsesPreferredEulerAngles())	
	{
		return false;
	}

	if (!ControlElement)
	{
		return false;
	}
	
	const ERigControlType ControlType = ControlElement->Settings.ControlType;
	return ControlType == ERigControlType::Rotator || ControlType == ERigControlType::EulerTransform;
}

void FExplicitRotationInteraction::Apply(
	const FTransform& InGlobalTransform,
	const FRigControlModifiedContext& InContext,
	const bool bPrintPython,
	const TArray< TWeakObjectPtr<UTickableConstraint> >& InConstraints) const
{
	static constexpr bool bNotify = true, bUndo = true;

	const FName ControlName = ControlElement->GetKey().Name;
	const ERigControlType ControlType = ControlElement->Settings.ControlType;
	
	const FVector DeltaEulerAngle(TransformContext.Rot.Roll, TransformContext.Rot.Pitch, TransformContext.Rot.Yaw);
	FVector NewEulerAngle = Hierarchy->GetControlSpecifiedEulerAngle(ControlElement);
	NewEulerAngle += DeltaEulerAngle;
	
	if (ControlType == ERigControlType::Rotator)
	{
		const FQuat Quat = Hierarchy->GetControlQuaternion(ControlElement, NewEulerAngle);
		const FRotator Rotator(Quat);
			
		Hierarchy->SetControlSpecifiedEulerAngle(ControlElement, NewEulerAngle);
		ControlRig->SetControlValue<FRotator>(ControlName, Rotator, bNotify, InContext, bUndo, bPrintPython);
	}
	else if (ControlType == ERigControlType::EulerTransform)
	{
		FRigControlModifiedContext Context = InContext;
		
		const FQuat Quat = Hierarchy->GetControlQuaternion(ControlElement, NewEulerAngle);

		FEulerTransform EulerTransform;
		if (InConstraints.IsEmpty())
		{
			FRigControlValue NewValue = ControlRig->GetControlValueFromGlobalTransform(ControlName, InGlobalTransform, ERigTransformType::CurrentGlobal);
			EulerTransform = NewValue.Get<FRigControlValue::FEulerTransform_Float>().ToTransform();
			EulerTransform.Rotation = FRotator(Quat);
		}
		else
		{
			Context.bConstraintUpdate = false;
			
			const FTransform WorldTransform = InGlobalTransform * ComponentWorldTransform;
			FTransform LocalTransform = ControlRig->GetControlLocalTransform(ControlName);

			const TOptional<FTransform> RelativeTransform =
				UE::TransformConstraintUtil::GetConstraintsRelativeTransform(InConstraints, LocalTransform, WorldTransform);
			if (ensure(RelativeTransform))
			{
				LocalTransform = *RelativeTransform; 
			}

			EulerTransform = FEulerTransform(LocalTransform);
			EulerTransform.Rotation = FRotator(Quat);
		}
		
		Hierarchy->SetControlSpecifiedEulerAngle(ControlElement, NewEulerAngle);
		ControlRig->SetControlValue<FRigControlValue::FEulerTransform_Float>(ControlName, EulerTransform, bNotify, Context, bUndo, bPrintPython);
		Hierarchy->SetControlSpecifiedEulerAngle(ControlElement, NewEulerAngle);
	}
}

	
}