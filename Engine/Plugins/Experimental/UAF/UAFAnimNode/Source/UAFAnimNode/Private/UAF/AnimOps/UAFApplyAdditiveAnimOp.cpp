// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "UAF/AnimOps/UAFApplyAdditiveAnimOp.h"

#include "Animation/Skeleton.h"
#include "Animation/SkeletonRemappingRegistry.h"
#include "Logging/StructuredLog.h"
#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"
#include "UAF/ValueRuntime/Transformers/AdditiveSpace.h"
#include "UAF/ValueRuntime/Transformers/BoneSpace.h"
#include "UAF/ValueRuntime/WeightValueBundle.h"

namespace UE::UAF
{
	FUAFApplyAdditiveAnimOp::FUAFApplyAdditiveAnimOp()
		: FUAFAnimOp(2, 1)
	{
		InitializeAs<FUAFApplyAdditiveAnimOp>();
	}

	void FUAFApplyAdditiveAnimOp::EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator)
	{
		SCOPED_NAMED_EVENT(AnimOp_ApplyAdditive, FColor::Blue);

		UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "AdditiveWeight", AdditiveWeight);
		UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "OptionalBlendMask", OptionalBlendMask.Get());

		const FUAFAnimOpValueEvaluationContext& AnimOpEvaluationContext = Evaluator.GetActiveEvaluationContext();

		// Pop our inputs - the additive being on top and base the next underneath
		FPoseValueBundleCoWRef AdditiveInput = Evaluator.GetEvaluationStack().Pop();
		FPoseValueBundleCoWRef BaseInput = Evaluator.GetEvaluationStack().Pop();

		const FPoseValueBundle& Additive = AdditiveInput.Get();

		// If the additive is not relevant or empty, we simply fall back to the base pose
		// Both scenarios are valid and do not necessarily indicate a setup error so we will not raise a warning
		if (!FAnimWeight::IsRelevant(AdditiveWeight) || Additive.IsEmpty())
		{
			Evaluator.GetEvaluationStack().Push(MoveTemp(BaseInput));
			return;
		}

		// If the additive animation is not empty, but it also is not an additive warn the user and fall back to the base pose instead
		if (!Additive.IsAdditive())
		{
			Evaluator.GetEvaluationStack().Push(MoveTemp(BaseInput));
			UE_LOGF(LogAnimation, Error, "FUAFApplyAdditiveAnimOp::EvaluateValues: The provided additive animation is not an additive");
			return;
		}

		// The base is written in-place when the additive is applied
		FPoseValueBundle& Base = BaseInput.GetMutable();

		// If the base is empty init it with default values
		if (Base.IsEmpty())
		{
			Base.InitPoseWithValueSpace(FValueSpace(EValueSpaceType::Local));

			UE_LOGF(LogAnimation, Warning, "FUAFApplyAdditiveAnimOp::EvaluateValues: The base input is empty. Will use a ref pose instead.")
		}
		// If the base is not empty, verify that it itself is not an additive
		else if (Base.IsAdditive())
		{
			FPoseValueBundleStack EmptyBundle(AnimOpEvaluationContext.GetNamedSet());
			Evaluator.GetEvaluationStack().Push(FPoseValueBundleCoWRef::MakeFrom(MoveTemp(EmptyBundle)));
			UE_LOGF(LogAnimation, Error, "FUAFApplyAdditiveAnimOp::EvaluateValues: The base input is additive. Cannot apply the additive, pushing a ref pose instead.")
			return;
		}
		
		// Named sets must match as it ensures that our inputs have the same sizes/shapes
		check(&Base.GetNamedSet() == &Additive.GetNamedSet());

		if (OptionalBlendMask)
		{
			FWeightValueBundleStack PerValueWeights(Evaluator.GetActiveNamedSet());
			BuildPerValueWeights(Evaluator, Base, PerValueWeights);
			ApplyInAdditiveSpace(Evaluator, Base, Additive, &PerValueWeights, AdditiveWeight);
		}
		else
		{
			ApplyInAdditiveSpace(Evaluator, Base, Additive, nullptr, AdditiveWeight);
		}
		
		Evaluator.GetEvaluationStack().Push(MoveTemp(BaseInput));
	}

	void FUAFApplyAdditiveAnimOp::ApplyInAdditiveSpace(const FUAFAnimOpValueEvaluator& Evaluator, FPoseValueBundle& Base, const FPoseValueBundle& Additive,
		const FWeightValueBundle* PerValueWeights, float DefaultWeight)
	{
		const FValueSpace BaseSpace = Base.GetValueSpace();
		const FValueSpace AdditiveSpace = Additive.GetValueSpace();
		const EMixedSpaceFlags BaseRotationSpace = BaseSpace.GetMixedSpaceFlags() & RotationSpaceFlags;
		const EMixedSpaceFlags AdditiveRotationSpace = AdditiveSpace.GetMixedSpaceFlags() & RotationSpaceFlags;

		// Only the rotation space has to match, other mixed space flags (e.g. mesh scale) do not affect how additives are applied.
		// A base without a rotation space is converted into the rotation space of the additive.
		// A base in any other rotation space is left untouched.
		// A base outside local and mixed space also has no rotation flags, but it cannot convert.
		const bool bIsBaseInAdditiveRotationSpace = BaseSpace.GetType() == AdditiveSpace.GetType() && BaseRotationSpace == AdditiveRotationSpace;
		const bool bIsBaseLocalOrMixed = BaseSpace.GetType() == EValueSpaceType::Local || BaseSpace.GetType() == EValueSpaceType::Mixed;
		const bool bConvertBase = bIsBaseLocalOrMixed &&!bIsBaseInAdditiveRotationSpace && BaseRotationSpace == EMixedSpaceFlags::None && AdditiveRotationSpace != EMixedSpaceFlags::None;
		if (!bIsBaseInAdditiveRotationSpace && !bConvertBase)
		{
			UE_LOGFMT(LogAnimation, Error,
				"FUAFApplyAdditiveAnimOp::ApplyInAdditiveSpace: The base [{BaseSpace}] must be in local space or in the rotation space of the additive [{AdditiveSpace}]. Skipping the additive.",
				Base.GetValueSpace().ToString(), Additive.GetValueSpace().ToString());
			return;
		}

		// Root space additives are relative to the root bone and must never move it, whatever delta they hold for it.
		// The bone space conversions skip the root, so its value is the same in local space and in the space of the additive.
		// Like those conversions, the first bone of the set acts as the root even when the set does not contain the skeleton root.
		const FAttributeSetIndex RootBoneSetIndex(0);
		FBoneTransformAnimationAttribute BaseRootTransform;
		bool bRestoreBaseRoot = false;
		if (AdditiveRotationSpace == EMixedSpaceFlags::RootRotation)
		{
			const TBoundValueMap<FBoneTransformAnimationAttribute>* RootSourceTransforms = Base.FindBoneTransforms();
			if (RootSourceTransforms == nullptr)
			{
				// A base without bone transforms is applied onto the reference pose, so that is the root to keep.
				if (const TBoundValueMap<FBoneTransformAnimationAttribute>* AdditiveBoneTransforms = Additive.FindBoneTransforms())
				{
					const FBoundValueMap* ReferenceMap = Base.GetNamedSet().GetDefaultAttributeValues().GetBoundValueMaps().Find(AdditiveBoneTransforms->GetMappingKey());
					RootSourceTransforms = Cast<FBoneTransformAnimationAttribute>(ReferenceMap);
				}
			}

			if (RootSourceTransforms != nullptr && RootSourceTransforms->Num() > 0)
			{
				BaseRootTransform = RootSourceTransforms->GetValue(RootBoneSetIndex);
				bRestoreBaseRoot = true;
			}
		}

		if (bConvertBase)
		{
			if (AdditiveRotationSpace == EMixedSpaceFlags::MeshRotation)
			{
				Transformers::FBoneSpace::LocalToMeshRotation(Base, Base);
			}
			else if (AdditiveRotationSpace == EMixedSpaceFlags::RootRotation)
			{
				Transformers::FBoneSpace::LocalToRootRotation(Base, Base);
			}
		}

		if (PerValueWeights != nullptr)
		{
			Transformers::FApplyAdditiveSpace::Apply(Evaluator.GetTransformerMap(), Base, Additive, *PerValueWeights, DefaultWeight, Base);
		}
		else
		{
			Transformers::FApplyAdditiveSpace::Apply(Evaluator.GetTransformerMap(), Base, Additive, DefaultWeight, Base);
		}

		if (bConvertBase)
		{
			if (AdditiveRotationSpace == EMixedSpaceFlags::MeshRotation)
			{
				Transformers::FBoneSpace::MeshRotationToLocal(Base, Base);
			}
			else if (AdditiveRotationSpace == EMixedSpaceFlags::RootRotation)
			{
				Transformers::FBoneSpace::RootRotationToLocal(Base, Base);
			}
		}

		if (bRestoreBaseRoot)
		{
			if (TBoundValueMap<FBoneTransformAnimationAttribute>* OutputBoneTransforms = Base.FindBoneTransforms())
			{
				OutputBoneTransforms->SetValue(RootBoneSetIndex, BaseRootTransform);
			}
		}
	}

	void FUAFApplyAdditiveAnimOp::SetAdditiveWeight(const float InWeight)
	{
		AdditiveWeight = InWeight;
	}

	float FUAFApplyAdditiveAnimOp::GetAdditiveWeight() const
	{
		return AdditiveWeight;
	}

	void FUAFApplyAdditiveAnimOp::SetBlendMask(const TObjectPtr<UUAFBlendMask> InBlendMask)
	{
		const bool bMaskChanged = OptionalBlendMask != InBlendMask;
		const bool bHadStaleMaskBoneWeights = bHasStaleMaskBoneWeights;
		OptionalBlendMask = InBlendMask;
		bHasStaleMaskBoneWeights = false;

		// Only a skeleton blend mask has bone weights to check.
		const UUAFSkeletonBlendMask* BlendMask = Cast<UUAFSkeletonBlendMask>(OptionalBlendMask);
		if (BlendMask == nullptr)
		{
			return;
		}

		// The bone weights follow the bone indices of the mask skeleton.
		// Virtual bones follow the raw bones, so adding a raw bone shifts every virtual bone index and the old weights then belong to other bones.
		// BuildPerValueWeights ignores weights whose count differs from the bone count of the mask skeleton.
		// A count check cannot catch bones that were reordered or renamed with the same count, but the editor caches the weights again when the skeleton hierarchy changes and when the mask saves.
		// The nodes call SetBlendMask on every update, so weights the editor caches again apply from the next update.
		const USkeleton* SourceSkeleton = BlendMask->GetSkeleton();
		const int32 NumMaskSkeletonBones = SourceSkeleton ? SourceSkeleton->GetReferenceSkeleton().GetNum() : 0;
		const int32 NumBoneWeights = BlendMask->GetSkeletonBoneWeights().Num();
		bHasStaleMaskBoneWeights = SourceSkeleton == nullptr || NumBoneWeights != NumMaskSkeletonBones;

		// The nodes call SetBlendMask on every update, so the op warns only when the mask changes or its weights become stale.
		if (bHasStaleMaskBoneWeights && (bMaskChanged || !bHadStaleMaskBoneWeights))
		{
			if (SourceSkeleton == nullptr)
			{
				UE_LOGFMT(LogAnimation, Warning,
					"FUAFApplyAdditiveAnimOp::SetBlendMask: The blend mask {BlendMask} has no skeleton. No bone receives the additive.",
					GetPathNameSafe(BlendMask));
			}
			else
			{
				UE_LOGFMT(LogAnimation, Warning,
					"FUAFApplyAdditiveAnimOp::SetBlendMask: The blend mask {BlendMask} has {NumWeights} bone weights, but its skeleton {Skeleton} has {NumBones} bones. No bone receives the additive. Resave or recook the blend mask.",
					GetPathNameSafe(BlendMask), NumBoneWeights, GetPathNameSafe(SourceSkeleton), NumMaskSkeletonBones);
			}
		}
	}

	void FUAFApplyAdditiveAnimOp::BuildPerValueWeights(const FUAFAnimOpValueEvaluator& Evaluator, const FPoseValueBundle& BaseInput, FWeightValueBundle& OutPerValueWeights)
	{
		if (OptionalBlendMask == nullptr)
		{
			return;
		}
		
		if (const UUAFSkeletonBlendMask* BlendMask = Cast<UUAFSkeletonBlendMask>(OptionalBlendMask))
		{
			const TObjectPtr<USkeleton> SourceSkeleton = BlendMask->GetSkeleton();
			const UUAFSkeletonBlendMask::FSkeletonBoneWeightArray& BoneMaskWeights = BlendMask->GetSkeletonBoneWeights(); 
			const UUAFSkeletonBlendMask::FSkeletonCurveWeightArray& CurveMaskWeights = BlendMask->GetSkeletonCurveWeights(); 
			const UUAFSkeletonBlendMask::FSkeletonAttributeWeightArray& AttributeMaskWeights = BlendMask->GetSkeletonAttributeWeights();
		
			// Build our per-value weights (only for bound values)
			for (auto It = BaseInput.GetBoundValueMaps().CreateConstIterator(); It; ++It)
			{
				const UScriptStruct* AttributeType = It.GetAttributeType();
				TBoundValueMap<FFloatAnimationAttribute>* SetWeights = OutPerValueWeights.FindOrAddWeights(AttributeType);
			
				// Bone transforms weights
				if (const TBoundValueMap<FBoneTransformAnimationAttribute>* BoneMap = Cast<FBoneTransformAnimationAttribute>(It.GetMap()))
				{
					const FTypedSetSchema& BoneSet =BoneMap->GetTypedSet();
					const int32 NumBonesInSet = BoneMap->Num();

					// Stale bone weights can belong to other bones, so no bone receives the additive.
					if (bHasStaleMaskBoneWeights)
					{
						SetWeights->FillWithValue(FFloatAnimationAttribute{ 0.0f });
						continue;
					}

					const USkeleton* TargetSkeleton = Evaluator.GetActiveEvaluationContext().GetSkeleton();
					const FSkeletonRemapping& SkeletonRemapping = UE::Anim::FSkeletonRemappingRegistry::Get().GetRemapping(SourceSkeleton, TargetSkeleton);

					// The skeleton remapping finds each bone of the set in the mask skeleton, and bones missing from the mask skeleton receive no additive.
					for (FAttributeSetIndex SetIndex(0); SetIndex < NumBonesInSet; ++SetIndex)
					{
						const FAttributeBindingIndex BindingIndex = BoneSet.GetBindingIndex(SetIndex);
						const FSkeletonPoseBoneIndex TargetSkeletonBoneIndex = BindingIndex;
						int32 WeightIndex = TargetSkeletonBoneIndex.GetInt();
						if (SkeletonRemapping.IsValid())
						{
							const FSkeletonPoseBoneIndex SourceSkeletonBoneIndex(SkeletonRemapping.GetSourceSkeletonBoneIndex(TargetSkeletonBoneIndex.GetInt()));
							WeightIndex = SourceSkeletonBoneIndex.IsValid() ? SourceSkeletonBoneIndex.GetInt() : INDEX_NONE;
						}

						SetWeights->SetValue(SetIndex, FFloatAnimationAttribute{ BoneMaskWeights.IsValidIndex(WeightIndex) ? (BoneMaskWeights[WeightIndex] * AdditiveWeight) : 0.0f });
					}
				}
				// Curve and attribute weights
				else if (const TBoundValueMap<FFloatAnimationAttribute>* FloatMap = Cast<FFloatAnimationAttribute>(It.GetMap()))
				{
					SetWeights->FillWithValue(FFloatAnimationAttribute{ 0.0f });
				
					// Curves
					const FTypedSetSchema& FloatSet = FloatMap->GetTypedSet();
					CurveMaskWeights.ForEachElement([&FloatSet, SetWeights, ActiveAdditiveWeight = AdditiveWeight](const UE::Anim::FCurveElement& Curve)
						{
							const FAttributeSetIndex SetIndex = FloatSet.FindIndex(Curve.Name);
							if (SetIndex.IsValid())
							{
								SetWeights->SetValue(SetIndex, FFloatAnimationAttribute{ Curve.Value * ActiveAdditiveWeight });
							}
						});
				
					// Attributes
					for (const FBlendProfileStandaloneCachedData::FMaskedAttributeWeight& AttributeWeight : AttributeMaskWeights)
					{
						const FAttributeSetIndex SetIndex = FloatSet.FindIndex(AttributeWeight.Attribute.GetName());
						if (SetIndex.IsValid())
						{
							SetWeights->SetValue(SetIndex, FFloatAnimationAttribute{ AttributeWeight.Weight * AdditiveWeight });
						}
					}
				}
				else
				{
					SetWeights->FillWithValue(FFloatAnimationAttribute{ 0.0f });

					const FTypedSetSchema& TypedSet = It.GetMap()->GetTypedSet();
					for (const FBlendProfileStandaloneCachedData::FMaskedAttributeWeight& AttributeWeight : AttributeMaskWeights)
					{
						const FAttributeSetIndex SetIndex = TypedSet.FindIndex(AttributeWeight.Attribute.GetName());
						if (SetIndex.IsValid())
						{
							SetWeights->SetValue(SetIndex, FFloatAnimationAttribute{ AttributeWeight.Weight * AdditiveWeight });
						}
					}
				}
			}
		}
		else
		{
			OptionalBlendMask->PopulateWeightsBundle(OutPerValueWeights);

			for (auto It = OutPerValueWeights.GetBoundValueMaps().CreateIterator(); It; ++It)
			{
				if (TBoundValueMap<FFloatAnimationAttribute>* WeightMap = Cast<FFloatAnimationAttribute>(It.GetMap()))
				{
					FFloatAnimationAttribute* Weights = WeightMap->GetData();
					const int32 NumWeights = WeightMap->Num();
					for (int32 WeightIndex = 0; WeightIndex < NumWeights; ++WeightIndex)
					{
						Weights[WeightIndex].Value *= AdditiveWeight;
					}
				}
			}
		}
	}
}
