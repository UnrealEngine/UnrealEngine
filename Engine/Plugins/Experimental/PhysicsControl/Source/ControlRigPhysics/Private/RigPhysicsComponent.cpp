// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigPhysicsComponent.h"
#include "PhysicsControlObjectVersion.h"
#include "RigPhysicsSolverComponent.h"
#include "Rigs/RigHierarchy.h"
#include "Rigs/RigHierarchyController.h"
#include "ControlRigPhysicsModule.h"
#if WITH_EDITOR
#include "ControlRigPhysicsEditorStyle.h"
#endif

//======================================================================================================================
void FRigPhysicsComponent::Save(FArchive& Ar)
{
	Ar.UsingCustomVersion(FPhysicsControlObjectVersion::GUID);

	FRigBaseComponent::Save(Ar);
	Ar << BodySolverSettings;
	Ar << Dynamics;
	Ar << Collision;
	Ar << Joint;
	Ar << BodyData;
	Ar << KinematicTarget;
	Ar << KinematicTargetSpace;
}

//======================================================================================================================
void FRigPhysicsComponent::Load(FArchive& Ar)
{
	FRigBaseComponent::Load(Ar);
	Ar << BodySolverSettings;
	Ar << Dynamics;
	Ar << Collision;
	Ar << Joint;
	Ar << BodyData;
	Ar << KinematicTarget;
	Ar << KinematicTargetSpace;

	if (Ar.CustomVer(FPhysicsControlObjectVersion::GUID) <
		FPhysicsControlObjectVersion::ControlRigRemoveCurrentDataFromPhysicsComponent)
	{
		FPhysicsControlModifierData CurrentBodyData;
		Ar << CurrentBodyData;
		// Previously people needed to set things in the current data for initial properties, as
		// this would override. So do the override here.
		BodyData = CurrentBodyData;
	}
}

//======================================================================================================================
#if WITH_EDITOR
const FSlateIcon& FRigPhysicsComponent::GetIconForUI() const
{
	static const FSlateIcon BodyMultipleDefaultIcon = FSlateIcon(
		FControlRigPhysicsEditorStyle::Get().GetStyleSetName(), "ControlRigPhysics.Component.BodyMultipleDefault");
	static const FSlateIcon BodyMultipleKinematicIcon = FSlateIcon(
FControlRigPhysicsEditorStyle::Get().GetStyleSetName(), "ControlRigPhysics.Component.BodyMultipleKinematic");
	static const FSlateIcon BodyMultipleSimulatedIcon = FSlateIcon(
		FControlRigPhysicsEditorStyle::Get().GetStyleSetName(), "ControlRigPhysics.Component.BodyMultipleSimulated");
	static const FSlateIcon BodySingleDefaultIcon = FSlateIcon(
		FControlRigPhysicsEditorStyle::Get().GetStyleSetName(), "ControlRigPhysics.Component.BodySingleDefault");
	static const FSlateIcon BodySingleKinematicIcon = FSlateIcon(
FControlRigPhysicsEditorStyle::Get().GetStyleSetName(), "ControlRigPhysics.Component.BodySingleKinematic");
	static const FSlateIcon BodySingleSimulatedIcon = FSlateIcon(
		FControlRigPhysicsEditorStyle::Get().GetStyleSetName(), "ControlRigPhysics.Component.BodySingleSimulated");

	const int32 NumShapes = Collision.NumShapes();;
	if(NumShapes == 0)
	{
		return BodySingleDefaultIcon;
	}
	
	if(BodyData.MovementType == EPhysicsMovementType::Simulated)
	{
		return NumShapes <= 1 ? BodySingleSimulatedIcon : BodyMultipleSimulatedIcon;
	}

	// todo: do we want another set of icons for the static movement type?
	return NumShapes <= 1 ? BodySingleKinematicIcon : BodyMultipleKinematicIcon;
}
#endif

//======================================================================================================================
bool FRigPhysicsComponent::CanBeAddedTo(
	const FRigElementKey& InElementKey, const URigHierarchy* InHierarchy, FString* OutFailureReason) const
{
	if(InElementKey.Type != ERigElementType::Bone)
	{
		if(OutFailureReason)
		{
			*OutFailureReason = TEXT("Physics components can only be added to bones.");
		}
		return false;
	}
	return true;
}

//======================================================================================================================
void FRigPhysicsComponent::OnAddedToHierarchy(URigHierarchy* InHierarchy, URigHierarchyController* InController)
{
	if(!CVarControlRigPhysicsAutomaticallySetSolver.GetValueOnAnyThread())
	{
		return;
	}
	
	// add a solver if there isn't any
	TArray<const FRigPhysicsSolverComponent*> SolverComponents = InHierarchy->GetComponents<FRigPhysicsSolverComponent>();
	if(SolverComponents.IsEmpty())
	{
		BodySolverSettings.PhysicsSolverComponentKey = InController->AddTopLevelComponent(
			FRigPhysicsSolverComponent::StaticStruct(), NAME_None);
	}
	else
	{
		BodySolverSettings.PhysicsSolverComponentKey = SolverComponents[0]->GetKey();
	}
	// let the system know we changed something
	InHierarchy->Notify(ERigHierarchyNotification::ComponentContentChanged, this);
}

//======================================================================================================================
void FRigPhysicsComponent::OnRigHierarchyKeyChanged(const FRigHierarchyKey& InOldKey, const FRigHierarchyKey& InNewKey)
{
	FRigBaseComponent::OnRigHierarchyKeyChanged(InOldKey, InNewKey);

	BodySolverSettings.OnRigHierarchyKeyChanged(InOldKey, InNewKey);
}
