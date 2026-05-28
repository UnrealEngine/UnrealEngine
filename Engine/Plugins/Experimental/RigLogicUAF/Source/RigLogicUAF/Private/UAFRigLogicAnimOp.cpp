// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFRigLogicAnimOp.h"

#include "RigLogicInstanceDataPool.h"
#include "RigLogicUAF.h"

#include "DNAIndexMapping.h"
#include "RigLogic.h"
#include "RigInstance.h"
#include "SharedRigRuntimeContext.h"

#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"
#include "UAF/Attributes/EngineAttributes.h"
#include "UAF/ValueRuntime/PoseValueBundle.h"

#include <tdm/TDM.h>

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFRigLogicAnimOp)

namespace UE::UAF
{
	using FCachedIndexedCurve = TBaseBlendedCurve<FDefaultAllocator, UE::Anim::FCurveElementIndexed>;
		
	// ---------------------------------------------------------------------------
	// Helper functions for the RigLogic evaluation steps.
	// ---------------------------------------------------------------------------

	/** Compute the delta rotation between the neutral pose and the current bone rotation for a driver joint. */
	static FORCEINLINE tdm::fquat ComputeDriverJointDelta(
		const TBoundValueMap<FBoneTransformAnimationAttribute>& BoneTransforms,
		const FDriverJointMapping& Mapping,
		const float* NeutralJointValues,
		uint16 AttrCountPerJoint)
	{
		const FQuat Rotation = BoneTransforms[FAttributeSetIndex(Mapping.BoneIndex)].Value.GetRotation();
		const int32 AttrIndex = Mapping.DNAJointIndex * AttrCountPerJoint;

		const tdm::fquat NeutralRotation{
			NeutralJointValues[AttrIndex + 3], NeutralJointValues[AttrIndex + 4],
			NeutralJointValues[AttrIndex + 5], NeutralJointValues[AttrIndex + 6] };
		const tdm::fquat AbsPoseRotation{
			static_cast<float>(Rotation.X), static_cast<float>(Rotation.Y),
			static_cast<float>(Rotation.Z), static_cast<float>(Rotation.W) };
		return tdm::inverse(NeutralRotation) * AbsPoseRotation;
	}

	static void RunUpdateControlCurves(
		FRigInstance* InRigInstance,
		const TBoundValueMap<FFloatAnimationAttribute>* FloatMap,
		const FCachedIndexedCurve& ControlAttributeCurves,
		const FCachedCurveIndexMap& ControlCurveIndexMap,
		const FCachedIndexedCurve& MLMaskCurves,
		const FCachedCurveIndexMap& MLMaskCurveIndexMap,
		const TArrayView<const float> NeutralJointValues,
		const TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransforms,
		const TArray<FDriverJointMapping>& SparseDriverMappings,
		const TArray<FDriverJointMapping>& DenseDriverMappings)
	{
		constexpr uint16 ATTR_COUNT_PER_JOINT = FUAFRigLogicAnimOp::ATTR_COUNT_PER_JOINT;

		// Feed facial expression control curves from the value bundle's float attributes.
		if (FloatMap)
		{
			int32 CurveIdx = 0;
			ControlAttributeCurves.ForEachElement([&](const UE::Anim::FCurveElementIndexed& ControlCurve)
			{
				if (ControlCurve.Index != INDEX_NONE)
				{
					const FAttributeSetIndex FloatIndex = ControlCurveIndexMap[CurveIdx];
					if (FloatIndex.IsValid())
					{
						InRigInstance->SetRawControl(ControlCurve.Index, (*FloatMap)[FloatIndex].Value);
					}
				}
				CurveIdx++;
			});
		}

		// Sparse driver joints are not guaranteed to supply all quaternion attributes.
		for (const FDriverJointMapping& Mapping : SparseDriverMappings)
		{
			const tdm::fquat Delta = ComputeDriverJointDelta(*BoneTransforms, Mapping, NeutralJointValues.GetData(), ATTR_COUNT_PER_JOINT);

			if (Mapping.RotationX != INDEX_NONE) { InRigInstance->SetRawControl(Mapping.RotationX, Delta.x); }
			if (Mapping.RotationY != INDEX_NONE) { InRigInstance->SetRawControl(Mapping.RotationY, Delta.y); }
			if (Mapping.RotationZ != INDEX_NONE) { InRigInstance->SetRawControl(Mapping.RotationZ, Delta.z); }
			if (Mapping.RotationW != INDEX_NONE) { InRigInstance->SetRawControl(Mapping.RotationW, Delta.w); }
		}

		// Dense driver joints are guaranteed to supply all quaternion attributes.
		for (const FDriverJointMapping& Mapping : DenseDriverMappings)
		{
			const tdm::fquat Delta = ComputeDriverJointDelta(*BoneTransforms, Mapping, NeutralJointValues.GetData(), ATTR_COUNT_PER_JOINT);

			InRigInstance->SetRawControl(Mapping.RotationX, Delta.x);
			InRigInstance->SetRawControl(Mapping.RotationY, Delta.y);
			InRigInstance->SetRawControl(Mapping.RotationZ, Delta.z);
			InRigInstance->SetRawControl(Mapping.RotationW, Delta.w);
		}

		// ML mask buffer
		if (MLMaskCurves.Num() != 0 && FloatMap)
		{
			TArrayView<float> MaskBuffer = InRigInstance->GetMLMaskValues();

			int32 MaskIdx = 0;
			MLMaskCurves.ForEachElement([&](const UE::Anim::FCurveElementIndexed& MaskCurve)
			{
				if (MaskCurve.Index != INDEX_NONE)
				{
					const FAttributeSetIndex FloatIndex = MLMaskCurveIndexMap[MaskIdx];
					if (FloatIndex.IsValid())
					{
						MaskBuffer[MaskCurve.Index] = (*FloatMap)[FloatIndex].Value;
					}
				}
				MaskIdx++;
			});
		}
	}

	static void RunUpdateJoints(
		const TArray<FRigLogicBoneMapping>& BoneMappings,
		const TArrayView<const float> NeutralJointValues,
		const TArrayView<const float> DeltaJointValues,
		TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransforms)
	{
		constexpr uint16 ATTR_COUNT_PER_JOINT = FUAFRigLogicAnimOp::ATTR_COUNT_PER_JOINT;
		const float* N = NeutralJointValues.GetData();
		const float* D = DeltaJointValues.GetData();

		for (const FRigLogicBoneMapping& Mapping : BoneMappings)
		{
			const uint16 AttrIndex = Mapping.RigLogicJointIndex * ATTR_COUNT_PER_JOINT;

			FTransform NewTransform;
			NewTransform.SetTranslation(FVector(
				N[AttrIndex + 0] + D[AttrIndex + 0],
				N[AttrIndex + 1] + D[AttrIndex + 1],
				N[AttrIndex + 2] + D[AttrIndex + 2]));
			NewTransform.SetRotation(
				FQuat(N[AttrIndex + 3], N[AttrIndex + 4], N[AttrIndex + 5], N[AttrIndex + 6]) *
				FQuat(D[AttrIndex + 3], D[AttrIndex + 4], D[AttrIndex + 5], D[AttrIndex + 6]));
			NewTransform.SetScale3D(FVector(
				N[AttrIndex + 7] + D[AttrIndex + 7],
				N[AttrIndex + 8] + D[AttrIndex + 8],
				N[AttrIndex + 9] + D[AttrIndex + 9]));

			(*BoneTransforms)[FAttributeSetIndex(Mapping.BoneIndex)].Value = NewTransform;
		}
	}

	static void RunUpdateBlendShapeCurves(
		const FCachedIndexedCurve& MorphTargetCurves,
		const TArrayView<const float> BlendShapeValues,
		TBoundValueMap<FFloatAnimationAttribute>* FloatMap,
		const FCachedCurveIndexMap& MorphCurveIndexMap)
	{
		int32 CurveIdx = 0;
		MorphTargetCurves.ForEachElement([&](const UE::Anim::FCurveElementIndexed& MorphCurve)
		{
			if (BlendShapeValues.IsValidIndex(MorphCurve.Index))
			{
				const FAttributeSetIndex FloatIndex = MorphCurveIndexMap[CurveIdx];
				if (FloatIndex.IsValid())
				{
					(*FloatMap)[FloatIndex].Value = BlendShapeValues[MorphCurve.Index];
				}
			}
			CurveIdx++;
		});
	}

	static void RunUpdateAnimMapCurves(
		const FCachedIndexedCurve& MaskMultiplierCurves,
		const TArrayView<const float> AnimMapOutputs,
		TBoundValueMap<FFloatAnimationAttribute>* FloatMap,
		const FCachedCurveIndexMap& MaskCurveIndexMap)
	{
		int32 CurveIdx = 0;
		MaskMultiplierCurves.ForEachElement([&](const UE::Anim::FCurveElementIndexed& MaskCurve)
		{
			if (AnimMapOutputs.IsValidIndex(MaskCurve.Index))
			{
				const FAttributeSetIndex FloatIndex = MaskCurveIndexMap[CurveIdx];
				if (FloatIndex.IsValid())
				{
					(*FloatMap)[FloatIndex].Value = AnimMapOutputs[MaskCurve.Index];
				}
			}
			CurveIdx++;
		});
	}

} // namespace UE::UAF

// ---------------------------------------------------------------------------
// FUAFRigLogicAnimOp implementation
// ---------------------------------------------------------------------------

FUAFRigLogicAnimOp::FUAFRigLogicAnimOp()
	: UE::UAF::FUAFAnimOp(1, 1)
{
	InitializeAs<FUAFRigLogicAnimOp>();
}

bool FUAFRigLogicAnimOp::InitFromPool(const UE::UAF::FUAFAnimOpValueEvaluator& Evaluator)
{
	using namespace UE::UAF;

	const FUAFAnimOpValueEvaluationContext& EvalContext = Evaluator.GetActiveEvaluationContext();
	const USkeletalMesh* SkeletalMesh = EvalContext.GetSkeletalMesh();
	if (!SkeletalMesh)
	{
		return false;
	}

	const FAttributeNamedSetPtr& NamedSet = Evaluator.GetActiveNamedSet();
	if (!NamedSet)
	{
		return false;
	}

	// Request pooled instance data (contains DNA context and per-LOD bone/driver mappings).
	FRigLogicModule& Module = FModuleManager::GetModuleChecked<FRigLogicModule>("RigLogicUAF");
	InstanceData = Module.DataPool.RequestData(SkeletalMesh, NamedSet);
	if (!InstanceData || !InstanceData->DNAContext.RigRuntimeContext.IsValid())
	{
		return false;
	}

	// Create the RigInstance (one per AnimOp, not pooled).
	RigInstance = MakeShareable(new FRigInstance(InstanceData->DNAContext.RigRuntimeContext->RigLogic.Get()));

	bInitialized = true;
	return true;
}

void FUAFRigLogicAnimOp::EvaluateValues(UE::UAF::FUAFAnimOpValueEvaluator& Evaluator)
{
	using namespace UE::UAF;

	// Skip evaluation if we're beyond the LOD threshold.
	if (LODThreshold != INDEX_NONE && Evaluator.GetCurrentLOD() > LODThreshold)
	{
		return;
	}

	// Lazy-init: Request pooled instance data on first evaluation.
	if (!bInitialized)
	{
		if (!InitFromPool(Evaluator))
		{
			return;
		}
	}

	const FRigLogicDNAContext& DNAContext = InstanceData->DNAContext;
	const FSharedRigRuntimeContext* RigRuntimeContext = DNAContext.RigRuntimeContext.Get();
	const FDNAIndexMapping* DNAIndexMapping = DNAContext.DNAIndexMapping.Get();
	if (!RigRuntimeContext || !DNAIndexMapping)
	{
		return;
	}

	const FRigLogic* RigLogic = RigRuntimeContext->RigLogic.Get();
	if (!RigLogic)
	{
		return;
	}

	// Pop our input pose from the evaluation stack.
	FPoseValueBundleCoWRef InputRef = Evaluator.GetEvaluationStack().Pop();
	FPoseValueBundle* Pose = FPoseValueBundle::AsMutable(InputRef);

	TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransforms = Pose->FindBoneTransforms();
	TBoundValueMap<FFloatAnimationAttribute>* FloatMap = Pose->FindFloatCurves();

	if (!BoneTransforms)
	{
		Evaluator.GetEvaluationStack().Push(MoveTemp(InputRef));
		return;
	}

	FRigInstance* CurrentRigInstance = RigInstance.Get();
	const int32 LODLevel = FMath::Clamp(Evaluator.GetCurrentLOD(), 0, (int32)DNAContext.RigRuntimeContext->VariableJointIndicesPerLOD.Num() - 1);
	const TArrayView<const float> NeutralJointValues = RigLogic->GetNeutralJointValues();

	// 1. Feed input curves and joint rotations to RigLogic.
	RunUpdateControlCurves(CurrentRigInstance,
		FloatMap,
		DNAIndexMapping->ControlAttributeCurves,
		InstanceData->ControlCurveIndexMap,
		DNAIndexMapping->MLMaskCurves,
		InstanceData->MLMaskCurveIndexMap,
		NeutralJointValues,
		BoneTransforms,
		InstanceData->SparseDriverMappingsPerLOD[LODLevel],
		InstanceData->DenseDriverMappingsPerLOD[LODLevel]);

	// 2. Evaluate RigLogic.
	CurrentRigInstance->SetLOD(LODLevel);
	RigLogic->Calculate(CurrentRigInstance);

	// 3. Apply RigLogic outputs to bone transforms and curves, gated by rig configuration.
	const FRigLogicConfiguration& RigLogicConfig = RigLogic->GetConfiguration();

	if (RigLogicConfig.LoadJoints)
	{
		RunUpdateJoints(InstanceData->BoneMappingsPerLOD[LODLevel],
			NeutralJointValues,
			CurrentRigInstance->GetJointOutputs(),
			BoneTransforms);
	}

	if (FloatMap)
	{
		if (RigLogicConfig.LoadBlendShapes)
		{
			RunUpdateBlendShapeCurves(DNAIndexMapping->MorphTargetCurvesPerLOD[LODLevel],
				CurrentRigInstance->GetBlendShapeOutputs(), FloatMap,
				InstanceData->MorphTargetCurveIndexMapPerLOD[LODLevel]);
		}
		if (RigLogicConfig.LoadAnimatedMaps)
		{
			RunUpdateAnimMapCurves(DNAIndexMapping->MaskMultiplierCurvesPerLOD[LODLevel],
				CurrentRigInstance->GetAnimatedMapOutputs(), FloatMap,
				InstanceData->MaskMultiplierCurveIndexMapPerLOD[LODLevel]);
		}
	}

	Evaluator.GetEvaluationStack().Push(MoveTemp(InputRef));
}
