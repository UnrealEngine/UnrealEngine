// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BlendToSourceBodyOp.h"

#include "IKRigLogger.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/ShapeElem.h"
#include "RelativeBodyPhysicsHelpers.h"
#include "Retargeter/IKRetargetChainMapping.h"
#include "Retargeter/IKRetargetOpUtils.h"
#include "Retargeter/IKRetargetProcessor.h"
#include "Retargeter/RetargetOps/RunIKRigOp.h"
#include "Rig/IKRigDataTypes.h"
#include "Rig/IKRigDefinition.h"

#if WITH_EDITOR
#include "PrimitiveDrawInterface.h"
#include "PrimitiveDrawingUtils.h"
#include "Engine/EngineTypes.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(BlendToSourceBodyOp)

#define LOCTEXT_NAMESPACE "BlendToSourceBodyOp"

const UClass* FIKRetargetBlendToSourceBodyOpSettings::GetControllerType() const
{
	return UIKRetargetBlendToSourceBodyController::StaticClass();
}

void FIKRetargetBlendToSourceBodyOpSettings::CopySettingsAtRuntime(const FIKRetargetOpSettingsBase* InSettingsToCopyFrom)
{
	// copy everything except the chains, then the chains by name
	const TArray<FName> PropertiesToIgnore = {GET_MEMBER_NAME_CHECKED(FIKRetargetBlendToSourceBodyOpSettings, Chains)};
	FIKRetargetOpBase::CopyStructProperties(
		FIKRetargetBlendToSourceBodyOpSettings::StaticStruct(),
		InSettingsToCopyFrom,
		this,
		PropertiesToIgnore);

	const FIKRetargetBlendToSourceBodyOpSettings* NewSettings = reinterpret_cast<const FIKRetargetBlendToSourceBodyOpSettings*>(InSettingsToCopyFrom);
	IKRetargetOpUtils::CopyChainSettingsAtRuntime(NewSettings->Chains, Chains);
}

bool FIKRetargetBlendToSourceBodyOp::Initialize(
	const FIKRetargetProcessor& InProcessor,
	const FRetargetSkeleton& InSourceSkeleton,
	const FTargetSkeleton& InTargetSkeleton,
	const FIKRetargetOpBase* InParentOp,
	FIKRigLogger& InLog)
{
	bIsInitialized = false;
	ChainsToBlend.Reset();

	if (!Settings.SourcePhysicsAsset || !Settings.TargetPhysicsAsset)
	{
		InLog.LogWarning(FText::Format(
			LOCTEXT("MissingPhysicsAssets", "{0}: needs both a Source and a Target Physics Asset. Op will not run."),
			FText::FromName(GetName())));
		return false;
	}

	const UIKRigDefinition* TargetIKRig = InParentOp ? InParentOp->GetCustomTargetIKRig() : nullptr;
	const FRetargetChainMapping* ChainMapping = InParentOp ? InParentOp->GetChainMapping() : nullptr;
	if (!TargetIKRig || !ChainMapping)
	{
		InLog.LogWarning(FText::Format(
			LOCTEXT("MissingParentRig", "{0}: parent Run IK Rig op has no IK rig. Op will not run."),
			FText::FromName(GetName())));
		return false;
	}

	const FRetargeterBoneChains& BoneChains = InProcessor.GetBoneChains();
	const FIKRigGoalContainer& GoalContainer = InProcessor.GetIKRigGoalContainer();
	for (const FIKRetargetBlendToSourceBodyChainSettings& ChainSettings : Settings.Chains)
	{
		const FName TargetChainName = ChainSettings.TargetChainName;
		const FResolvedBoneChain* TargetChain = BoneChains.GetResolvedBoneChainByName(TargetChainName, ERetargetSourceOrTarget::Target, TargetIKRig);
		if (!TargetChain || TargetChain->IKGoalName == NAME_None || TargetChain->BoneIndices.IsEmpty())
		{
			InLog.LogWarning(FText::Format(
				LOCTEXT("MissingTargetChain", "{0}: target chain '{1}' not found or has no IK goal. Chain skipped."),
				FText::FromName(GetName()), FText::FromName(TargetChainName)));
			continue;
		}

		const FName SourceChainName = ChainMapping->GetChainMappedTo(TargetChainName, ERetargetSourceOrTarget::Target);
		const FResolvedBoneChain* SourceChain = BoneChains.GetResolvedBoneChainByName(SourceChainName, ERetargetSourceOrTarget::Source);
		if (!SourceChain || SourceChain->BoneIndices.IsEmpty())
		{
			InLog.LogWarning(FText::Format(
				LOCTEXT("MissingSourceChain", "{0}: target chain '{1}' is not mapped to a source chain. Chain skipped."),
				FText::FromName(GetName()), FText::FromName(TargetChainName)));
			continue;
		}

		const FIKRigGoal* Goal = GoalContainer.FindGoalByName(TargetChain->IKGoalName);
		if (!Goal)
		{
			InLog.LogWarning(FText::Format(
				LOCTEXT("MissingGoal", "{0}: chain '{1}' refers to missing goal '{2}'. Chain skipped."),
				FText::FromName(GetName()), FText::FromName(TargetChainName), FText::FromName(TargetChain->IKGoalName)));
			continue;
		}

		// the body we move is the one on the goal bone; the one we match is on the source chain end bone
		const FName SourceBoneName = SourceChain->EndBone;
		const FName TargetBoneName = Goal->BoneName;
		if (TargetBoneName != TargetChain->EndBone)
		{
			InLog.LogWarning(FText::Format(
				LOCTEXT("GoalNotOnEndBone", "{0}: goal '{1}' is on bone '{2}', not the chain end bone '{3}'. Using the goal bone's body."),
				FText::FromName(GetName()), FText::FromName(Goal->Name), FText::FromName(TargetBoneName), FText::FromName(TargetChain->EndBone)));
		}

		const FKShapeElem* SourceShape = FRelativeBodyPhysHelpers::FindBodyShape(Settings.SourcePhysicsAsset, SourceBoneName, 0);
		const FKShapeElem* TargetShape = FRelativeBodyPhysHelpers::FindBodyShape(Settings.TargetPhysicsAsset, TargetBoneName, 0);
		if (!SourceShape || !TargetShape)
		{
			InLog.LogWarning(FText::Format(
				LOCTEXT("MissingBody", "{0}: chain '{1}' has no body on source bone '{2}' or target bone '{3}'. Chain skipped."),
				FText::FromName(GetName()), FText::FromName(TargetChainName), FText::FromName(SourceBoneName), FText::FromName(TargetBoneName)));
			continue;
		}

		FIKBlendToSourceBodyChain& Chain = ChainsToBlend.AddDefaulted_GetRef();
		Chain.Settings = &ChainSettings;
		Chain.GoalName = Goal->Name;
		Chain.SourceBoneName = SourceBoneName;
		Chain.TargetBoneName = TargetBoneName;
		Chain.SourceBoneIndex = SourceChain->BoneIndices.Last();
		Chain.InitialSourceEndGlobal = SourceChain->RefPoseGlobalTransforms.Last();
		Chain.InitialTargetEndGlobal = TargetChain->RefPoseGlobalTransforms.Last();
		Chain.SourceBodyCentre = SourceShape->GetTransform().GetTranslation();
		Chain.TargetBodyCentre = TargetShape->GetTransform().GetTranslation();
	}

	bIsInitialized = true;
	return true;
}

void FIKRetargetBlendToSourceBodyOp::Run(
	FIKRetargetProcessor& InProcessor,
	const double InDeltaTime,
	const TArray<FTransform>& InSourceGlobalPose,
	TArray<FTransform>& OutTargetGlobalPose)
{
	FIKRigGoalContainer& GoalContainer = InProcessor.GetIKRigGoalContainer();
	for (const FIKBlendToSourceBodyChain& Chain : ChainsToBlend)
	{
#if WITH_EDITOR
		Chain.bDebugValid = false;
#endif
		const double BlendAlpha = Settings.Alpha * Chain.Settings->BlendToSource;
		if (BlendAlpha <= UE_KINDA_SMALL_NUMBER)
		{
			continue;
		}

		FIKRigGoal* Goal = GoalContainer.FindGoalByName(Chain.GoalName);
		if (!Goal || !InSourceGlobalPose.IsValidIndex(Chain.SourceBoneIndex))
		{
			continue;
		}

		const FTransform& SourceBoneGlobal = InSourceGlobalPose[Chain.SourceBoneIndex];

		// rotation: source end bone delta from ref applied to the target ref (same as the stock Blend to Source op)
		FQuat GoalRotation = Goal->Rotation.Quaternion();
		const double RotationAlpha = BlendAlpha * Chain.Settings->RotationAlpha;
		if (RotationAlpha > UE_KINDA_SMALL_NUMBER)
		{
			const FQuat SourceDeltaRotation = (SourceBoneGlobal.GetRotation() * Chain.InitialSourceEndGlobal.GetRotation().Inverse()).GetNormalized();
			const FQuat SourceGoalRotation = SourceDeltaRotation * Chain.InitialTargetEndGlobal.GetRotation();
			GoalRotation = FQuat::FastLerp(GoalRotation, SourceGoalRotation, RotationAlpha).GetNormalized();
			Goal->Rotation = GoalRotation.Rotator();
		}

		// position: put the target body centre (fixed in goal bone space) on the source body centre, using the output goal rotation
		const FVector SourceBodyPoint = SourceBoneGlobal.TransformPosition(Chain.SourceBodyCentre);
		const FVector DesiredGoalPosition = SourceBodyPoint - GoalRotation.RotateVector(Chain.TargetBodyCentre);
		Goal->Position = FMath::Lerp(Goal->Position, DesiredGoalPosition, BlendAlpha);

#if WITH_EDITOR
		Chain.DebugSourceBone = SourceBoneGlobal;
		Chain.DebugOutputGoal = FTransform(GoalRotation, Goal->Position);
		Chain.bDebugValid = true;
#endif
	}
}

void FIKRetargetBlendToSourceBodyOp::OnAddedToStack(const UIKRetargeter* InRetargetAsset, const FIKRetargetOpBase* InParentOp)
{
	RegenerateChainSettings(InParentOp);
}

void FIKRetargetBlendToSourceBodyOp::OnAssignIKRig(
	const ERetargetSourceOrTarget SourceOrTarget,
	const UIKRigDefinition* InIKRig,
	const FIKRetargetOpBase* InParentOp)
{
	RegenerateChainSettings(InParentOp);
}

void FIKRetargetBlendToSourceBodyOp::OnParentReinitPropertyEdited(
	const FIKRetargetOpBase& InParentOp,
	const FPropertyChangedEvent* InPropertyChangedEvent)
{
	RegenerateChainSettings(&InParentOp);
}

void FIKRetargetBlendToSourceBodyOp::OnTargetChainRenamed(const FName InOldChainName, const FName InNewChainName)
{
	IKRetargetOpUtils::OnRetargetChainRenamed(Settings.Chains, InOldChainName, InNewChainName);
}

void FIKRetargetBlendToSourceBodyOp::RegenerateChainSettings(const FIKRetargetOpBase* InParentOp)
{
	constexpr bool bSkipUnmappedChains = false;
	constexpr bool bSkipNonIKChains = true;
	IKRetargetOpUtils::SynchronizeChainSettingsWithIKRig(Settings.Chains, InParentOp, bSkipUnmappedChains, bSkipNonIKChains);
}

FIKRetargetOpSettingsBase* FIKRetargetBlendToSourceBodyOp::GetSettings()
{
	return &Settings;
}

const UScriptStruct* FIKRetargetBlendToSourceBodyOp::GetSettingsType() const
{
	return FIKRetargetBlendToSourceBodyOpSettings::StaticStruct();
}

const UScriptStruct* FIKRetargetBlendToSourceBodyOp::GetType() const
{
	return FIKRetargetBlendToSourceBodyOp::StaticStruct();
}

const UScriptStruct* FIKRetargetBlendToSourceBodyOp::GetParentOpType() const
{
	return FIKRetargetRunIKRigOp::StaticStruct();
}

FIKRetargetBlendToSourceBodyOpSettings UIKRetargetBlendToSourceBodyController::GetSettings()
{
	if (!HasOpSettings(TEXT("GetSettings")))
	{
		return {};
	}
	return *reinterpret_cast<FIKRetargetBlendToSourceBodyOpSettings*>(OpSettingsToControl);
}

void UIKRetargetBlendToSourceBodyController::SetSettings(FIKRetargetBlendToSourceBodyOpSettings InSettings)
{
	if (!HasOpSettings(TEXT("SetSettings")))
	{
		return;
	}
	ApplySettings(TEXT("SetSettings"), FIKRetargetBlendToSourceBodyOpSettings::StaticStruct(), InSettings);
}

#if WITH_EDITOR
void FIKRetargetBlendToSourceBodyOp::DebugDraw(
	FPrimitiveDrawInterface* InPDI,
	const FTransform& InSourceTransform,
	const FTransform& InComponentTransform,
	const double InComponentScale,
	const FIKRetargetDebugDrawState& InEditorState) const
{
	if (!Settings.bDrawDebug)
	{
		return;
	}

	const float MarkerSize = static_cast<float>(Settings.DebugDrawSize * InComponentScale);
	for (const FIKBlendToSourceBodyChain& Chain : ChainsToBlend)
	{
		if (!Chain.bDebugValid)
		{
			continue;
		}

		// both drawn in the target component frame, like the stock op: source body = where the target body should end up
		const FTransform SourceBone = Chain.DebugSourceBone * InComponentTransform;
		const FTransform OutputGoal = Chain.DebugOutputGoal * InComponentTransform;
		const FVector SourcePoint = SourceBone.TransformPosition(Chain.SourceBodyCentre);
		const FVector TargetPoint = OutputGoal.TransformPosition(Chain.TargetBodyCentre);

		// look the shapes up again each draw so an edited physics asset can't leave a dangling pointer
		if (const FKShapeElem* SourceShape = FRelativeBodyPhysHelpers::FindBodyShape(Settings.SourcePhysicsAsset, Chain.SourceBoneName, 0))
		{
			SourceShape->DrawElemWire(InPDI, SourceShape->GetTransform() * SourceBone, 1.0f, FColor::Cyan);
		}
		if (const FKShapeElem* TargetShape = FRelativeBodyPhysHelpers::FindBodyShape(Settings.TargetPhysicsAsset, Chain.TargetBoneName, 0))
		{
			TargetShape->DrawElemWire(InPDI, TargetShape->GetTransform() * OutputGoal, 1.0f, FColor::Yellow);
		}

		DrawWireSphere(InPDI, OutputGoal, FLinearColor::Yellow, MarkerSize, 12, SDPG_Foreground, 0.0f, 0.001f, false);
		InPDI->DrawPoint(SourcePoint, FLinearColor::Blue, MarkerSize * 4.0f, SDPG_Foreground);
		InPDI->DrawPoint(TargetPoint, FLinearColor::Yellow, MarkerSize * 4.0f, SDPG_Foreground);
		DrawDashedLine(InPDI, SourcePoint, TargetPoint, FLinearColor::Black, 1.0f, SDPG_Foreground);
	}
}
#endif

#undef LOCTEXT_NAMESPACE
