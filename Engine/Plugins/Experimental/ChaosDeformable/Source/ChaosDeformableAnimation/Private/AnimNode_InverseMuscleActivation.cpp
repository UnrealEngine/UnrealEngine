// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimNode_InverseMuscleActivation.h"

#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimTypes.h"
#include "BonePose.h"
#include "ChaosDeformable/DeformableAsset.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimNode_InverseMuscleActivation)

void FAnimNode_InverseMuscleActivation::Initialize_AnyThread(const FAnimationInitializeContext& Context)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(Initialize_AnyThread)
	FAnimNode_Base::Initialize_AnyThread(Context);
	Source.Initialize(Context);

	Evaluator.RefreshRig(DeformableAsset.Get(), ModelIndex, CollectionLODIndex, bClampActivationToOne, bBakeIfMissing, CurveNamePrefix, CurveNameOverrides);
}

void FAnimNode_InverseMuscleActivation::CacheBones_AnyThread(const FAnimationCacheBonesContext& Context)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(CacheBones_AnyThread)
	FAnimNode_Base::CacheBones_AnyThread(Context);
	Source.CacheBones(Context);

	Evaluator.CacheBoneMapping(Context.AnimInstanceProxy->GetRequiredBones());
	Evaluator.SetHingeJoints(HingeJoints);
}

void FAnimNode_InverseMuscleActivation::Update_AnyThread(const FAnimationUpdateContext& Context)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(Update_AnyThread)
	Source.Update(Context);
	GetEvaluateGraphExposedInputs().Execute(Context);
}

void FAnimNode_InverseMuscleActivation::Evaluate_AnyThread(FPoseContext& Output)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(Evaluate_AnyThread)
	Source.Evaluate(Output);

	const float ClampedAlpha = FMath::Clamp(Alpha, 0.f, 1.f);
	if (!Evaluator.IsReady() || !FAnimWeight::IsRelevant(ClampedAlpha))
	{
		return;
	}
	// Covers only this node's own work, not the source pose evaluated above.
	TRACE_CPUPROFILER_EVENT_SCOPE(InverseMuscleActivation_AnimNode);

	::Chaos::FInverseMuscleActivationSolveOptions SolveOptions;
	SolveOptions.PassiveScale = PassiveScale;
	if (!Evaluator.Evaluate(Output.Pose, Output.AnimInstanceProxy->GetComponentTransform(), Gravity, ExternalForces, /*BoneMassScale = */ 1.f, SolveOptions))
	{
		return;
	}

	const TConstArrayView<FName> MuscleOutputCurveNames = Evaluator.GetMuscleOutputCurveNames();
	const int32 NumMuscles = FMath::Min(Evaluator.GetMuscleActivations().Num(), MuscleOutputCurveNames.Num());
	for (int32 MuscleIdx = 0; MuscleIdx < NumMuscles; ++MuscleIdx)
	{
		const FName CurveName = MuscleOutputCurveNames[MuscleIdx];
		if (CurveName.IsNone())
		{
			continue;
		}
		const float Activation = Evaluator.GetCurveValue(MuscleIdx);
		const float Value = (ClampedAlpha >= 1.f) ? Activation : FMath::Lerp(Output.Curve.Get(CurveName), Activation, ClampedAlpha);
		Output.Curve.Set(CurveName, Value);
	}
}

void FAnimNode_InverseMuscleActivation::GatherDebugData(FNodeDebugData& DebugData)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(GatherDebugData)
	const TConstArrayView<FName> MuscleOutputCurveNames = Evaluator.GetMuscleOutputCurveNames();
	FString DebugLine = DebugData.GetNodeName(this);
	DebugLine += FString::Printf(TEXT("(Alpha: %.2f, Muscles: %d, Valid: %d)"), Alpha, MuscleOutputCurveNames.Num(), Evaluator.IsReady() ? 1 : 0);
	DebugData.AddDebugItem(DebugLine);

	const TConstArrayView<float> Activations = Evaluator.GetMuscleActivations();
	for (int32 MuscleIdx = 0; MuscleIdx < FMath::Min(Activations.Num(), MuscleOutputCurveNames.Num()); ++MuscleIdx)
	{
		if (!MuscleOutputCurveNames[MuscleIdx].IsNone())
		{
			DebugData.AddDebugItem(FString::Printf(TEXT("  %s: %.3f"), *MuscleOutputCurveNames[MuscleIdx].ToString(), Activations[MuscleIdx]));
		}
	}

	Source.GatherDebugData(DebugData);
}
