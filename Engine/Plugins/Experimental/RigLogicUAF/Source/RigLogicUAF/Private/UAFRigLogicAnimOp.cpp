// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAFRigLogicAnimOp.h"

#include "DNA.h"
#include "DNAAsset.h"
#include "DNAAssetUserData.h"
#include "Engine/SkeletalMesh.h"
#include "RigLogicInstanceDataPool.h"
#include "RigLogicUAF.h"
#include "RigResidency.h"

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

	/**
	 * Unifies access to a pose's float curves across the two storage layouts, which can coexist:
	 *   - Bound:   Curves backed by Curve Metadata live in a typed set addressed by a pre-cached FAttributeSetIndex (O(1)).
	 *   - Unbound: Curves without metadata live in a name-keyed map looked up by FName (O(log N).
	 * Each curve is routed individually: A valid bound index reads/writes the bound set, otherwise the
	 * unbound map (by name). The unbound map is resolved read-only on construction and is created lazily
	 * on the first write of a curve that has no bound slot, so reads never mutate the pose.
	 */
	struct FFloatCurveAccessor
	{
		FPoseValueBundle* Pose = nullptr;
		TBoundValueMap<FFloatAnimationAttribute>* Bound = nullptr;
		TUnboundValueMap<FFloatAnimationAttribute>* Unbound = nullptr;

		/**
		 * Build an accessor over a pose. Resolves the bound typed set and any existing unbound map.
		 * Does not create the unbound map, that happens lazily in Set, so constructing/reading never mutates the pose.
		 */
		[[nodiscard]] static FFloatCurveAccessor For(FPoseValueBundle& InPose)
		{
			FFloatCurveAccessor Accessor;
			Accessor.Pose = &InPose;
			Accessor.Bound = InPose.FindFloatCurves();
			Accessor.Unbound = InPose.GetUnboundValueMaps().Find<FFloatAnimationAttribute>();
			return Accessor;
		}

		[[nodiscard]] bool IsValid() const { return Pose != nullptr; }

		/** Reads a curve value. A valid bound index reads the bound set, otherwise the unbound map by name.
		 *  Returns false if the curve is in neither. */
		[[nodiscard]] FORCEINLINE bool TryGet(FName Name, FAttributeSetIndex BoundIndex, float& OutValue) const
		{
			if (Bound && BoundIndex.IsValid())
			{
				OutValue = Bound->GetValue(BoundIndex).Value;
				return true;
			}
			if (Unbound)
			{
				if (const FFloatAnimationAttribute* Attr = Unbound->Find(Name))
				{
					OutValue = Attr->Value;
					return true;
				}
			}
			return false;
		}

		/** Writes a curve value. A valid bound index writes the bound set, otherwise the unbound
		 *  map by name, creating the unbound map on the pose on first use. */
		FORCEINLINE void Set(FName Name, FAttributeSetIndex BoundIndex, float Value)
		{
			if (Bound && BoundIndex.IsValid())
			{
				Bound->SetValue(BoundIndex, FFloatAnimationAttribute{ Value });
				return;
			}
			if (!Unbound && Pose)
			{
				Unbound = Pose->GetUnboundValueMaps().FindOrAdd<FFloatAnimationAttribute>();
			}
			if (Unbound)
			{
				if (FFloatAnimationAttribute* Existing = Unbound->Find(Name))
				{
					Existing->Value = Value;
				}
				else
				{
					Unbound->Add(Name, FFloatAnimationAttribute{Value});
				}
			}
		}
	};

		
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
		const FQuat Rotation = BoneTransforms.GetValue(FAttributeSetIndex(Mapping.BoneIndex)).Value.GetRotation();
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
		const FFloatCurveAccessor& FloatCurves,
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

		TArrayView<float> RawControlBuffer = InRigInstance->GetRawControlValues();

		// Feed facial expression control curves.
		int32 CurveIdx = 0;
		ControlAttributeCurves.ForEachElement([&](const UE::Anim::FCurveElementIndexed& ControlCurve)
		{
			float Value;
			if (ControlCurve.Index != INDEX_NONE && FloatCurves.TryGet(ControlCurve.Name, ControlCurveIndexMap[CurveIdx], Value))
			{
				RawControlBuffer[ControlCurve.Index] = Value;
			}
			CurveIdx++;
		});

		// Sparse driver joints are not guaranteed to supply all quaternion attributes.
		for (const FDriverJointMapping& Mapping : SparseDriverMappings)
		{
			const tdm::fquat Delta = ComputeDriverJointDelta(*BoneTransforms, Mapping, NeutralJointValues.GetData(), ATTR_COUNT_PER_JOINT);

			if (Mapping.RotationX != INDEX_NONE) { RawControlBuffer[Mapping.RotationX] = Delta.x; }
			if (Mapping.RotationY != INDEX_NONE) { RawControlBuffer[Mapping.RotationY] = Delta.y; }
			if (Mapping.RotationZ != INDEX_NONE) { RawControlBuffer[Mapping.RotationZ] = Delta.z; }
			if (Mapping.RotationW != INDEX_NONE) { RawControlBuffer[Mapping.RotationW] = Delta.w; }
		}

		// Dense driver joints are guaranteed to supply all quaternion attributes.
		for (const FDriverJointMapping& Mapping : DenseDriverMappings)
		{
			const tdm::fquat Delta = ComputeDriverJointDelta(*BoneTransforms, Mapping, NeutralJointValues.GetData(), ATTR_COUNT_PER_JOINT);

			RawControlBuffer[Mapping.RotationX] = Delta.x;
			RawControlBuffer[Mapping.RotationY] = Delta.y;
			RawControlBuffer[Mapping.RotationZ] = Delta.z;
			RawControlBuffer[Mapping.RotationW] = Delta.w;
		}

		// ML mask buffer.
		if (MLMaskCurves.Num() != 0)
		{
			TArrayView<float> MaskBuffer = InRigInstance->GetMLMaskValues();

			int32 MaskIdx = 0;
			MLMaskCurves.ForEachElement([&](const UE::Anim::FCurveElementIndexed& MaskCurve)
			{
				float Value;
				if (MaskCurve.Index != INDEX_NONE && FloatCurves.TryGet(MaskCurve.Name, MLMaskCurveIndexMap[MaskIdx], Value))
				{
					MaskBuffer[MaskCurve.Index] = Value;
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

		// VQVd storage holds one FTransform per bone: write it in place instead of through the type-erased setter.
		FVQVTransformd* VQVTransforms = BoneTransforms->GetTransformType() == EBoneTransformType::VQVd ? BoneTransforms->GetData<FVQVTransformd>() : nullptr;
		const int32 NumBoneTransforms = BoneTransforms->Num();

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

			if (VQVTransforms)
			{
				checkf(Mapping.BoneIndex < NumBoneTransforms, TEXT("Bone index out of bounds: %d into a map of size %d"), Mapping.BoneIndex, NumBoneTransforms);
				VQVTransforms[Mapping.BoneIndex] = FVQVTransformd(NewTransform);
			}
			else
			{
				BoneTransforms->SetValue(FAttributeSetIndex(Mapping.BoneIndex), FBoneTransformAnimationAttribute{ NewTransform });
			}
		}
	}


	static void RunUpdateOutputCurves(
		const FCachedIndexedCurve& Curves,
		const TArrayView<const float> RigOutputs,
		const FCachedCurveIndexMap& CurveIndexMap,
		FFloatCurveAccessor& FloatCurves)
	{
		int32 CurveIdx = 0;
		Curves.ForEachElement([&](const UE::Anim::FCurveElementIndexed& Curve)
		{
			if (RigOutputs.IsValidIndex(Curve.Index))
			{
				FloatCurves.Set(Curve.Name, CurveIndexMap[CurveIdx], RigOutputs[Curve.Index]);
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

void FUAFRigLogicAnimOp::ReleaseRuntimeBinding()
{
	// RigInstance holds a raw FRigLogic* into the snapshot; destroy it first.
	RigInstance.Reset();
	InstanceData.Reset();
	BoundRigRuntimeContext.Reset();
	BoundMesh.Reset();
}

bool FUAFRigLogicAnimOp::BindToSnapshot(const UE::UAF::FUAFAnimOpValueEvaluator& Evaluator, const TSharedRef<FSharedRigRuntimeContext>& Context)
{
	using namespace UE::UAF;

	const USkeletalMesh* SkeletalMesh = Evaluator.GetActiveEvaluationContext().GetSkeletalMesh();
	if (!SkeletalMesh)
	{
		ReleaseRuntimeBinding();
		return false;
	}

	// Pool entries are per (mesh, snapshot): a mesh swap must rebind even on the same snapshot.
	const FNamedSetSchema& NamedSet = Evaluator.GetActiveNamedSet();
	if (BoundRigRuntimeContext == Context && BoundMesh.Get() == SkeletalMesh && InstanceData.IsValid() && RigInstance.IsValid() && InstanceData->HasCompatibleSchema(NamedSet))
	{
		return true;
	}

	FRigLogicModule& Module = FModuleManager::GetModuleChecked<FRigLogicModule>("RigLogicUAF");
	InstanceData = Module.DataPool.RequestData(SkeletalMesh, NamedSet, Context);
	if (!InstanceData.IsValid()
		|| !InstanceData->DNAContext.DNAIndexMapping.IsValid()
		|| InstanceData->DNAContext.RigRuntimeContext.Pin() != Context)
	{
		ReleaseRuntimeBinding();
		return false;
	}

	RigInstance = MakeShareable(new FRigInstance(Context->RigLogic.Get()));
	BoundRigRuntimeContext = Context;
	BoundMesh = SkeletalMesh;
	return true;
}

void FUAFRigLogicAnimOp::EvaluateValues(UE::UAF::FUAFAnimOpValueEvaluator& Evaluator)
{
	using namespace UE::UAF;

	const int32 MeshLOD = Evaluator.GetCurrentLOD();
	const bool bWantsRig = (LODThreshold == INDEX_NONE) || (MeshLOD <= LODThreshold);

	UDNA* DNA = nullptr;
	UDNAAsset* LegacyDNAAsset = nullptr;
	const USkeletalMesh* SkeletalMesh = Evaluator.GetActiveEvaluationContext().GetSkeletalMesh();
	if (SkeletalMesh)
	{
		// GetAssetUserDataOfClass is non-const on IInterface_AssetUserData.
		USkeletalMesh* MutableMesh = const_cast<USkeletalMesh*>(SkeletalMesh);
		if (UDNAAssetUserData* DNAUserData = Cast<UDNAAssetUserData>(MutableMesh->GetAssetUserDataOfClass(UDNAAssetUserData::StaticClass())))
		{
			DNA = DNAUserData->DNAAsset;
		}
		else
		{
			LegacyDNAAsset = Cast<UDNAAsset>(MutableMesh->GetAssetUserDataOfClass(UDNAAsset::StaticClass()));
		}
	}

	if (DNA == nullptr && LegacyDNAAsset == nullptr)
	{
		ResidencyClaim.Reset();
		ReleaseRuntimeBinding();
		return;
	}

	if (!bWantsRig)
	{
		// Keep the binding across LOD flapping; drop it if the mesh changed or an evictable asset evicted.
		ResidencyClaim.Reset();
		if (BoundRigRuntimeContext.IsValid())
		{
			if (BoundMesh.Get() != SkeletalMesh)
			{
				ReleaseRuntimeBinding();
			}
			else if (DNA && DNA->GetResidency().IsEvictable())
			{
				DNA->GetResidency().EvictIfDue();
				if (DNA->GetRigRuntimeContext() != BoundRigRuntimeContext)
				{
					ReleaseRuntimeBinding();
				}
			}
		}
		return;
	}

	// Everything below reads from Pinned, never from the pool entry, so a concurrent republish
	// cannot pair this RigInstance with a different FRigLogic.
	TSharedPtr<FSharedRigRuntimeContext> Pinned;
	if (DNA)
	{
		// Request before reading: on a deferred asset the first read is always null.
		ResidencyClaim.Update(DNA);
		Pinned = DNA->GetRigRuntimeContext();
		if (!Pinned.IsValid() && DNA->GetResidency().GetState() != ERigResidencyState::Loading)
		{
			ResidencyClaim.Revalidate();
		}
	}
	else
	{
		ResidencyClaim.Reset();
		Pinned = LegacyDNAAsset->GetRigRuntimeContext();
	}

	if (!Pinned.IsValid())
	{
		ReleaseRuntimeBinding();
		return;
	}

	if (!BindToSnapshot(Evaluator, Pinned.ToSharedRef()))
	{
		return;
	}

	const FSharedRigRuntimeContext* RigRuntimeContext = Pinned.Get();
	const FDNAIndexMapping* DNAIndexMapping = InstanceData->DNAContext.DNAIndexMapping.Get();
	const FRigLogic* RigLogic = RigRuntimeContext->RigLogic.Get();
	if (!DNAIndexMapping || !RigLogic)
	{
		return;
	}

	// Pop our input pose from the evaluation stack.
	FPoseValueBundleCoWRef InputRef = Evaluator.GetEvaluationStack().Pop();

	// RigLogic drives joints and curves in place, so take write access up front
	FPoseValueBundle& Pose = FPoseValueBundle::AsMutable(InputRef);

	TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransforms = Pose.FindBoneTransforms();
	// A curve may live in the bound typed set or the unbound map.
	// The accessor routes each curve to whichever holds it, and lazily creates the unbound map
	// only when we first write a curve that has no bound slot.
	FFloatCurveAccessor FloatCurves = FFloatCurveAccessor::For(Pose);

	if (!BoneTransforms)
	{
		Evaluator.GetEvaluationStack().Push(MoveTemp(InputRef));
		return;
	}

	FRigInstance* CurrentRigInstance = RigInstance.Get();
	const int32 LODLevel = FMath::Clamp(Evaluator.GetCurrentLOD(), 0, (int32)RigRuntimeContext->VariableJointIndicesPerLOD.Num() - 1);
	const TArrayView<const float> NeutralJointValues = RigLogic->GetNeutralJointValues();

	// 1. Feed input curves and joint rotations to RigLogic.
	RunUpdateControlCurves(CurrentRigInstance,
		FloatCurves,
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

	if (FloatCurves.IsValid())
	{
		if (RigLogicConfig.LoadBlendShapes)
		{
			RunUpdateOutputCurves(DNAIndexMapping->MorphTargetCurvesPerLOD[LODLevel],
				CurrentRigInstance->GetBlendShapeOutputs(),
				InstanceData->MorphTargetCurveIndexMapPerLOD[LODLevel], FloatCurves);
		}
		if (RigLogicConfig.LoadAnimatedMaps)
		{
			RunUpdateOutputCurves(DNAIndexMapping->MaskMultiplierCurvesPerLOD[LODLevel],
				CurrentRigInstance->GetAnimatedMapOutputs(),
				InstanceData->MaskMultiplierCurveIndexMapPerLOD[LODLevel], FloatCurves);
		}
	}

	Evaluator.GetEvaluationStack().Push(MoveTemp(InputRef));
}
