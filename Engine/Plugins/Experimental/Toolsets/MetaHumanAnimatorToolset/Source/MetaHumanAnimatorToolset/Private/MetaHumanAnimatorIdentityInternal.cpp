// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanAnimatorIdentityInternal.h"

#include "MetaHumanIdentity.h"
#include "MetaHumanIdentityParts.h"
#include "MetaHumanIdentityPose.h"

namespace MetaHumanAnimatorToolsetPrivate
{

FString MakeIdentityError(const TCHAR* InLabel, const FString& InCondition, const FString& InRecovery)
{
	return FString::Printf(TEXT("[%s] %s %s"), InLabel, *InCondition, *InRecovery);
}

/** Adds a gate row describing a satisfied stage. */
static void AddSatisfiedGate(TArray<FIdentityGate>& OutLedger, EIdentityGateStage InStage)
{
	FIdentityGate& Gate = OutLedger.AddDefaulted_GetRef();
	Gate.Stage = InStage;
	Gate.bSatisfied = true;
}

/** Adds a gate row describing a stage that is not yet satisfied. */
static void AddBlockedGate(TArray<FIdentityGate>& OutLedger, EIdentityGateStage InStage, bool bInCallerFixable, const FString& InBlockingReason, bool bInExternallyCosted = false)
{
	FIdentityGate& Gate = OutLedger.AddDefaulted_GetRef();
	Gate.Stage = InStage;
	Gate.bSatisfied = false;
	Gate.bCallerFixable = bInCallerFixable;
	Gate.BlockingReason = InBlockingReason;
	Gate.bExternallyCosted = bInExternallyCosted;
}

TArray<FIdentityGate> BuildGateLedger(UMetaHumanIdentity* InIdentity)
{
	TArray<FIdentityGate> Ledger;

	UMetaHumanIdentityFace* FacePart = IsValid(InIdentity) ? InIdentity->FindPartOfClass<UMetaHumanIdentityFace>() : nullptr;
	UMetaHumanIdentityPose* NeutralPose = FacePart != nullptr ? FacePart->FindPoseByType(EIdentityPoseType::Neutral) : nullptr;

	const bool bHasComponents = FacePart != nullptr && NeutralPose != nullptr && NeutralPose->IsCaptureDataValid();
	if (bHasComponents)
	{
		AddSatisfiedGate(Ledger, EIdentityGateStage::Components);
	}
	else
	{
		AddBlockedGate(Ledger, EIdentityGateStage::Components, true,
			TEXT("The identity has no Face component with a neutral pose holding valid source data. Call CreateIdentityFromFootage."));
	}

	const bool bHasTrackedNeutral = FacePart != nullptr && FacePart->HasValidPromotedFramesForPose(EIdentityPoseType::Neutral);
	if (bHasTrackedNeutral)
	{
		AddSatisfiedGate(Ledger, EIdentityGateStage::TrackedNeutral);
	}
	else if (!bHasComponents)
	{
		AddBlockedGate(Ledger, EIdentityGateStage::TrackedNeutral, true,
			TEXT("Blocked by Components. Call CreateIdentityFromFootage first, then PromoteAndTrackFrame."));
	}
	else
	{
		AddBlockedGate(Ledger, EIdentityGateStage::TrackedNeutral, true,
			TEXT("The neutral pose has no promoted frame with valid tracked contour data. Call PromoteAndTrackFrame with a frame number supplied by the user."));
	}

	const bool bIsConformed = FacePart != nullptr && FacePart->bIsConformed;
	if (bIsConformed)
	{
		AddSatisfiedGate(Ledger, EIdentityGateStage::ConformedFace);
	}
	else if (FacePart != nullptr && FacePart->CanConform())
	{
		AddBlockedGate(Ledger, EIdentityGateStage::ConformedFace, true,
			TEXT("The face is ready to be solved but has not been conformed yet. Call ConformIdentityFace."));
	}
	else if (!bHasTrackedNeutral)
	{
		AddBlockedGate(Ledger, EIdentityGateStage::ConformedFace, true,
			TEXT("Blocked by TrackedNeutral. The face cannot be solved until the neutral pose has tracked contour data. Call PromoteAndTrackFrame with a frame number supplied by the user."));
	}
	else
	{
		// CanConform also requires the template mesh to hold a neutral head, so tracked frames alone do not imply it.
		// Blaming TrackedNeutral here would contradict the satisfied TrackedNeutral row directly above it.
		AddBlockedGate(Ledger, EIdentityGateStage::ConformedFace, true,
			TEXT("The neutral pose has tracked contour data but the face still reports that it cannot be solved, which usually means the identity's template mesh has no neutral head. Re-create the identity, or inspect it in the MetaHuman Identity asset editor."));
	}

	const bool bIsAutoRigged = FacePart != nullptr && FacePart->bIsAutoRigged;
	if (bIsAutoRigged)
	{
		AddSatisfiedGate(Ledger, EIdentityGateStage::AutoRigged);
	}
	else if (FacePart != nullptr && FacePart->CanSubmitToAutorigging())
	{
		AddBlockedGate(Ledger, EIdentityGateStage::AutoRigged, true,
			TEXT("The conformed face is ready for rig generation. Call GenerateIdentityRig."), true);
	}
	else if (!bIsConformed)
	{
		AddBlockedGate(Ledger, EIdentityGateStage::AutoRigged, true,
			TEXT("Blocked by ConformedFace. The face must be conformed before a rig can be generated. Call ConformIdentityFace."), true);
	}
	else
	{
		// CanSubmitToAutorigging is bIsConformed AND the neutral pose's capture data still being valid, so a conformed face
		// can remain unsubmittable. Naming ConformedFace would contradict the satisfied ConformedFace row above.
		AddBlockedGate(Ledger, EIdentityGateStage::AutoRigged, true,
			TEXT("The face is conformed but the neutral pose's source data is no longer valid, so the rig cannot be submitted. See the Components gate, then re-create the identity with valid source data."), true);
	}

	if (FacePart != nullptr && FacePart->HasPredictiveSolvers())
	{
		AddSatisfiedGate(Ledger, EIdentityGateStage::PerformanceReady);
	}
	else if (bIsAutoRigged)
	{
		AddBlockedGate(Ledger, EIdentityGateStage::PerformanceReady, true,
			TEXT("The rig exists but predictive solver data has not been generated. Call PrepareIdentityForPerformance."));
	}
	else
	{
		AddBlockedGate(Ledger, EIdentityGateStage::PerformanceReady, true,
			TEXT("Blocked by AutoRigged. Predictive solver data requires a generated rig. Call GenerateIdentityRig."));
	}

	// What this gate actually proves is uncertain, and saying so is deliberate rather than an oversight. The DNA buffer is
	// written by autorigging as well as by FitTeeth, and FitTeeth copies the un-fitted combined DNA into it when it cannot
	// fit, so HasDNABuffer cannot tell a teeth-fitted rig from an unfitted one. The engine exposes no completion flag.
	// The gate therefore also requires the teeth pose to hold a frame that FitTeeth would actually use (the same
	// GetValidContourDataFramesFrontFirst set CanFitTeeth checks), and should be read as "teeth were plausibly fitted",
	// never as proof. Known residual: whenever teeth frames are tracked after the rig was generated (whether the teeth pose
	// was created upfront or added later), this reads as satisfied before FitIdentityTeeth has run.
	UMetaHumanIdentityPose* TeethPose = FacePart != nullptr ? FacePart->FindPoseByType(EIdentityPoseType::Teeth) : nullptr;
	const bool bHasTrackedTeeth = FacePart != nullptr && FacePart->HasValidPromotedFramesForPose(EIdentityPoseType::Teeth);

	if (FacePart != nullptr && FacePart->HasDNABuffer() && TeethPose != nullptr && bHasTrackedTeeth)
	{
		AddSatisfiedGate(Ledger, EIdentityGateStage::TeethReady);
	}
	else if (FacePart != nullptr && FacePart->CanFitTeeth())
	{
		AddBlockedGate(Ledger, EIdentityGateStage::TeethReady, true,
			TEXT("Teeth can be fitted but final DNA including teeth does not exist yet. Call FitIdentityTeeth."));
	}
	else if (!bIsAutoRigged)
	{
		AddBlockedGate(Ledger, EIdentityGateStage::TeethReady, true,
			TEXT("Blocked by AutoRigged. Teeth fitting requires a generated rig. Call GenerateIdentityRig."));
	}
	else if (TeethPose == nullptr)
	{
		AddBlockedGate(Ledger, EIdentityGateStage::TeethReady, true,
			TEXT("The rig exists but this identity has no teeth pose, and teeth are optional. Call AddIdentityTeethPose to add one, then call PromoteAndTrackFrame with PoseType Teeth."));
	}
	else
	{
		AddBlockedGate(Ledger, EIdentityGateStage::TeethReady, true,
			TEXT("The rig and a teeth pose both exist, but the teeth pose has no promoted frame with valid tracked contour data. Call PromoteAndTrackFrame with PoseType Teeth."));
	}

	return Ledger;
}

FIdentityMutationResult MakeMutationResult(UMetaHumanIdentity* InIdentity, const FString& InAssetPath)
{
	FIdentityMutationResult Result;
	Result.Identity = InIdentity;
	Result.IdentityAssetPath = InAssetPath;
	Result.GateLedger = BuildGateLedger(InIdentity);
	return Result;
}

}
