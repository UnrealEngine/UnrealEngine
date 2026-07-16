// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ConstraintsManager.h"
#include "Templates/SharedPointer.h"
#include "Transform/TransformConstraint.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace UE::ControlRigEditor
{
/**
 * Item displayed by the constraints list view. Wraps a single active constraint along with its
 * transform type so rows can be generated without touching the constraints manager directly.
 */
class FConstraintListItem
{
public:
	static TSharedRef<FConstraintListItem> Make(
		UTickableConstraint* InConstraint,
		ETransformConstraintType InType)
	{
		return MakeShareable(new FConstraintListItem(InConstraint, InType));
	}

	/** Creates a brand-new item that mirrors InItem, sharing no instance with it (e.g. to hand a list to another view model). */
	static TSharedRef<FConstraintListItem> Copy(const TSharedPtr<FConstraintListItem>& InItem)
	{
		return MakeShared<FConstraintListItem>(FConstraintListItem(InItem->Constraint.Get(), InItem->Type));
	}

	TWeakObjectPtr<UTickableConstraint> Constraint = nullptr;
	ETransformConstraintType Type = ETransformConstraintType::Parent;
	
	bool IsActive() const
	{
		UTickableConstraint* ConstraintPin = Constraint.Get();
		return ConstraintPin && ConstraintPin->Active;
	}

	/** Whether this constraint is a static (non-animated) constraint owned by the level's constraints manager. */
	bool IsStaticConstraint() const;

	FName GetName() const
	{
		if (Constraint.IsValid())
		{
			return Constraint->GetFName();
		}
		return NAME_None;
	}

	FString GetLabel() const
	{
		if (Constraint.IsValid())
		{
			return Constraint->GetLabel();
		}
		return FString();
	}

	/** The parent (constraining) side of the label. */
	FString GetParentLabel() const
	{
		FString ParentLabel, ChildLabel;
		SplitLabel(ParentLabel, ChildLabel);
		return ParentLabel;
	}

	/** The child (constrained) side of the label. */
	FString GetChildLabel() const
	{
		FString ParentLabel, ChildLabel;
		SplitLabel(ParentLabel, ChildLabel);
		return ChildLabel;
	}

private:
	FConstraintListItem(UTickableConstraint* InConstraint, ETransformConstraintType InType)
		: Constraint(InConstraint)
		, Type(InType)
	{}
	FConstraintListItem() = default;

	/** Splits GetLabel() ("Parent|Child") into its two sides; the whole label becomes the parent if there is no delimiter. */
	void SplitLabel(FString& OutParentLabel, FString& OutChildLabel) const
	{
		static const TCHAR* LabelDelimiter = TEXT("|");
		const FString Label = GetLabel();
		if (!Label.Split(LabelDelimiter, &OutParentLabel, &OutChildLabel))
		{
			OutParentLabel = Label;
			OutChildLabel.Reset();
		}
	}
};
}