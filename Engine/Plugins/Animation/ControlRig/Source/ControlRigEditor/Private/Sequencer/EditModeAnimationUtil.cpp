// Copyright Epic Games, Inc. All Rights Reserved.

#include "Sequencer/EditModeAnimationUtil.h"

#include "ControlRig.h"
#include "ConstraintsManager.h"
#include "Constraints/ControlRigTransformableHandle.h"
#include "Constraints/MovieSceneConstraintChannelHelper.h"
#include "EditMode/ControlRigEditModeUtil.h"
#include "Rigs/RigHierarchyDefines.h"

namespace UE::AnimationEditMode
{

namespace Private
{

void EvaluateRigIfAdditive(UControlRig* InControlRig)
{
	if (InControlRig->IsAdditive())
	{
		TGuardValue<bool> CompensateGuard(FMovieSceneConstraintChannelHelper::bDoNotCompensate, true);
		InControlRig->Evaluate_AnyThread();
	}
}

}

using namespace ControlRigEditMode;
using namespace Private;

void FControlRigKeyframer::Init(const bool InEnabled)
{
	Reset();
	bEnabled = InEnabled;
}
	
void FControlRigKeyframer::Reset()
{
	KeyframeData.Reset();
}

void FControlRigKeyframer::Store(const uint32 InControlHash, FControlKeyframeData&& InData)
{
	if (bEnabled && InControlHash != 0)
	{
		FControlKeyframeData& ControlKeyframeData = KeyframeData.FindOrAdd(InControlHash);
		ControlKeyframeData = MoveTemp(InData);
	}
}
	
void FControlRigKeyframer::Apply(const FControlRigInteractionScope& InInteractionScope, const FTransformContext& InTransformContext)
{
	if (!bEnabled)
	{
		return;
	}
	
	const TArray<FRigElementKey>& InteractingControls = InInteractionScope.GetElementsBeingInteracted();
	UControlRig* InteractingRig = InInteractionScope.GetControlRig();
	if (!InteractingRig || InteractingControls.IsEmpty())
	{
		return;
	}

	static const FRigControlModifiedContext NoKeyContext(EControlRigSetKey::Never);
	static constexpr bool bNotify = false, bSetupUndo = false;
	
	const bool bFixEulerFlips = !InteractingRig->IsAdditive() && InTransformContext.bRotation;
	UControlRig::FControlModifiedEvent& AutoKeyEvent = InteractingRig->ControlModified();

	for (const FRigElementKey& ControlKey: InteractingControls)
	{
		if (FRigControlElement* Control = InteractingRig->FindControl(ControlKey.Name))
		{
			const uint32 ControlHash = UTransformableControlHandle::ComputeHash(InteractingRig, ControlKey.Name);
			if (const FControlKeyframeData* Data = KeyframeData.Find(ControlHash))
			{
				if (Data->bConstraintSpace)
				{
					// set the control's local transform withing its constraint space transform as it's the value that sequencer has to store
					InteractingRig->SetControlLocalTransform(ControlKey.Name, Data->LocalTransform, bNotify, NoKeyContext, bSetupUndo, bFixEulerFlips);
					EvaluateRigIfAdditive(InteractingRig);
				}
				
				AutoKeyEvent.Broadcast(InteractingRig, Control, EControlRigSetKey::DoNotCare);				
			}
		}
	}
}

void FControlRigKeyframer::Finalize(UWorld* InWorld)
{
	auto NeedsConstraintUpdate = [this]()
	{
		if (bEnabled)
		{
			for (const auto& [ControlHash, Data]: KeyframeData)
			{
				if (Data.bConstraintSpace)
				{
					return true;
				}
			}
		}
		
		return false;
	};

	if (InWorld && NeedsConstraintUpdate())
	{
		TGuardValue<bool> CompensateGuard(FMovieSceneConstraintChannelHelper::bDoNotCompensate, true);
		const FConstraintsManagerController& Controller = FConstraintsManagerController::Get(InWorld);
		Controller.EvaluateAllConstraints();
	}
}
	
}