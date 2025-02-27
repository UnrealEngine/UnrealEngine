// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/MathFwd.h"
#include "Math/Vector.h"
#include "Math/Rotator.h"
#include "Rigs/RigHierarchy.h"

#include "Rigs/RigHierarchyDefines.h"

#include "UObject/WeakObjectPtr.h"

class UControlRig;
class URigHierarchy;
class UTickableConstraint;

struct FRigControlModifiedContext;
struct FRigControlElement;

namespace UE::ControlRigEditMode
{

enum class ETransformSpace
{
	World,
	Local,
	Parent,
	Explicit
};

/**
 * FTransformContext provides a way of passing the various transform parameters to functions that need to know what the transform context is.
 * Extend it if necessary, particularly to avoid overloading some functions signatures.
 */

struct FTransformContext
{
	bool CanTransform() const
	{
		return bTranslation || bRotation || bScale;
	}

	bool bTranslation = false;
	FVector Drag = FVector::ZeroVector;

	bool bRotation = false;
	FRotator Rot = FRotator::ZeroRotator;

	bool bScale = false;
	FVector Scale = FVector::OneVector;

	ETransformSpace Space = ETransformSpace::World;
};

/**
 * FInteractionDependencyCache provides a minimal "dependency graph" between the selected controls during interaction.
 * it stores information on who is a child and who is a parent in whatever is being manipulated, as well as
 * the parents' pose versions (in the complete hierarchy), to know whether any previous manipulation has modified
 * the parents' transform of an element being manipulated.
 */

struct FInteractionDependencyCache
{
	bool HasDownwardDependencies(const FRigElementKey& InKey) const
	{
		return Parents.Contains(InKey);
	}

	bool HasUpwardDependencies(const FRigElementKey& InKey) const
	{
		return Children.Contains(InKey);
	}

	bool CheckAndUpdateParentsPoseVersion()
	{
		if (ParentsPoseVersion.IsEmpty())
		{
			return false;
		}
		
		if (URigHierarchy* Hierarchy = WeakHierarchy.Get())
		{
			bool bHasChanged = false;
			
			for (auto&[ElementIndex, PoseVersion]: ParentsPoseVersion)
			{
				const int32 NewPoseVersion = Hierarchy->GetPoseVersion(Hierarchy->Get<FRigTransformElement>(ElementIndex));
				if (NewPoseVersion != PoseVersion)
				{
					PoseVersion = NewPoseVersion;
					bHasChanged = true;
				} 
			}

			return bHasChanged;
		}
		return false;
	}

	TSet<FRigElementKey> Parents;
	TSet<FRigElementKey> Children;
	TMap<int32, int32> ParentsPoseVersion;
	TWeakObjectPtr<URigHierarchy> WeakHierarchy;
};

/**
* FExplicitRotationInteraction is a wrapper struct to apply euler angle deltas to controls.
*/
	
struct FExplicitRotationInteraction
{
	FExplicitRotationInteraction(const FTransformContext& InContext,
		UControlRig* InControlRig,
		URigHierarchy* InHierarchy,
		FRigControlElement* InControlElement,
		const FTransform& InComponentWorldTransform);
	
	bool IsValid() const;

	void Apply(const FTransform& InGlobalTransform, const FRigControlModifiedContext& InContext, const bool bPrintPython,
		const TArray< TWeakObjectPtr<UTickableConstraint> >& InConstraints = TArray< TWeakObjectPtr<UTickableConstraint> >()) const;

private:
	const FTransformContext& TransformContext;
	UControlRig* ControlRig = nullptr;
	URigHierarchy* Hierarchy = nullptr;
	FRigControlElement* ControlElement = nullptr;
	const FTransform& ComponentWorldTransform;
};
	
}

