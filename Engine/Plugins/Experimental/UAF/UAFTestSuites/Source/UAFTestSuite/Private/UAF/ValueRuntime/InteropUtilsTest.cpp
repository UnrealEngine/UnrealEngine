// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AnimNextTest.h"
#include "Animation/AnimCurveTypes.h"
#include "Animation/AttributesRuntime.h"
#include "Animation/BuiltInAttributeTypes.h"
#include "BoneIndices.h"
#include "ReferenceSkeleton.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonSetBinding.h"
#include "UAF/Attributes/AttributeBindingDataCache.h"
#include "UAF/Attributes/EngineAttributes.h"
#include "UAF/ValueRuntime/InteropUtils.h"
#include "UAF/ValueRuntime/PoseValueBundle.h"
#include "UAF/ValueRuntime/Transformers/TransformerTestUtil.h"
#include "ReferencePose.h"
#include "LODPose.h"
#include "UObject/Package.h"

namespace UE::UAF::Tests
{
	// Builds a minimal FReferencePose with a 1:1 LOD/Skeleton/Mesh bone mapping.
	// All bones live in a single LOD level. The first entry in BoneNames is the root.
	static void BuildSimpleReferencePose(USkeleton* Skeleton, const TArray<FName>& BoneNames, FReferencePose& OutRefPose)
	{
		const int32 NumBones = BoneNames.Num();

		TArray<FBoneIndexType> ParentMap;
		ParentMap.SetNum(NumBones);
		ParentMap[0] = INVALID_BONE_INDEX;
		for (int32 BoneIndex = 1; BoneIndex < NumBones; ++BoneIndex)
		{
			ParentMap[BoneIndex] = 0; // All non-root bones parented to root
		}

		TArray<FBoneIndexType> IdentityMap;
		IdentityMap.SetNum(NumBones);
		for (int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
		{
			IdentityMap[BoneIndex] = static_cast<FBoneIndexType>(BoneIndex);
		}

		const TArray<TArray<FBoneIndexType>> ParentMapPerLOD = { ParentMap };
		const TArray<TArray<FBoneIndexType>> MeshMapPerLOD = { IdentityMap };
		const TArray<TArray<FBoneIndexType>> SkeletonMapPerLOD = { IdentityMap };

		TArray<int32> LODNumBones;
		LODNumBones.Add(NumBones);

		TMap<FName, FBoneIndexType> NameToLODBoneIndexMap;
		for (int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
		{
			NameToLODBoneIndexMap.Add(BoneNames[BoneIndex], static_cast<FBoneIndexType>(BoneIndex));
		}

		UE::Anim::FBulkCurveFlags CurveFlags;

		OutRefPose.Initialize(
			Skeleton->GetReferenceSkeleton(),
			ParentMapPerLOD,
			MeshMapPerLOD,
			SkeletonMapPerLOD,
			IdentityMap,
			IdentityMap,
			LODNumBones,
			NameToLODBoneIndexMap,
			CurveFlags,
			/*bFastPath=*/true);

		OutRefPose.Skeleton = Skeleton;
	}

	// =========================================================================
	// ConvertCurves
	// =========================================================================

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInteropUtilsTests_ConvertCurves, "Animation.UAF.ValueRuntime.InteropUtils.ConvertCurves", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FInteropUtilsTests_ConvertCurves::RunTest(const FString& InParameters)
	{
		ON_SCOPE_EXIT{ FUtils::CleanupAfterTests(); };

		TValueOrError<TNonNullPtr<UAbstractSkeletonSetBinding>, FString> SetBindingResult = BuildSetBinding({});
		if (SetBindingResult.HasError())
		{
			AddError(SetBindingResult.GetError());
			return false;
		}
		TNonNullPtr<UAbstractSkeletonSetBinding> SetBinding = SetBindingResult.GetValue();
		const UAbstractSkeletonSetCollection* SetCollection = SetBinding->GetSetCollection();

		FUAFSetGuid SetAGuid = SetCollection->FindSetGuid(TEXT("SetA"));

		// Set A contains "BoundCurve" as a bound float attribute.
		// "UnboundCurve" is intentionally not bound to any set.
		SetBinding->AddAttributeToSet(FAnimationAttributeIdentifier(TEXT("BoundCurve"), INDEX_NONE, NAME_None, FFloatAnimationAttribute::StaticStruct()), SetAGuid);

		const FAttributeBindingDataPtr& BindingData = GAttributeBindingDataCache.GetOrAdd(SetBinding, nullptr);
		FAttributeNamedSetPtr SetA = BindingData->FindNamedSet(TEXT("SetA"));

		const float BoundValue = 0.5f;
		const float UnboundValue = 1.25f;

		// ----- FBlendedHeapCurve -> FPoseValueBundle -----
		AddInfo(TEXT("FBlendedHeapCurve -> FPoseValueBundle"));
		{
			FBlendedHeapCurve InputCurves;
			InputCurves.Add(TEXT("BoundCurve"), BoundValue);
			InputCurves.Add(TEXT("UnboundCurve"), UnboundValue);

			FPoseValueBundleHeap OutputBundle(SetA);
			OutputBundle.InitWithValueSpace(FValueSpace(EValueSpaceType::Local));

			ConvertCurves(InputCurves, OutputBundle);

			// Bound curve should land in the bound float map.
			if (TBoundValueMap<FFloatAnimationAttribute>* BoundFloats = OutputBundle.FindFloatCurves())
			{
				const FAttributeSetIndex Index = BoundFloats->GetTypedSet()->FindIndex(FName(TEXT("BoundCurve")));
				if (TestTrue(TEXT("Bound curve index resolves"), Index.IsValid()))
				{
					TestEqual(TEXT("Bound curve value matches"), (*BoundFloats)[Index].Value, BoundValue);
				}
			}
			else
			{
				AddError(TEXT("Output bundle should have a bound float curve map"));
			}

			// Unbound curve should land in the unbound float map.
			const TUnboundValueMap<FFloatAnimationAttribute>* UnboundFloats = OutputBundle.GetUnboundValueMaps().Find<FFloatAnimationAttribute>();
			if (TestNotNull(TEXT("Unbound float map exists"), UnboundFloats))
			{
				const FFloatAnimationAttribute* Found = UnboundFloats->Find(FName(TEXT("UnboundCurve")));
				if (TestNotNull(TEXT("Unbound curve found"), Found))
				{
					TestEqual(TEXT("Unbound curve value matches"), Found->Value, UnboundValue);
				}
			}
		}

		// ----- FBlendedCurve -> FPoseValueBundle -----
		AddInfo(TEXT("FBlendedCurve -> FPoseValueBundle"));
		{
			FMemMark MemMark(FMemStack::Get());
			FBlendedCurve InputCurves;
			InputCurves.Add(TEXT("BoundCurve"), BoundValue);
			InputCurves.Add(TEXT("UnboundCurve"), UnboundValue);

			FPoseValueBundleStack OutputBundle(SetA);
			OutputBundle.InitWithValueSpace(FValueSpace(EValueSpaceType::Local));

			ConvertCurves(InputCurves, OutputBundle);

			// Bound curve should land in the bound float map.
			if (TBoundValueMap<FFloatAnimationAttribute>* BoundFloats = OutputBundle.FindFloatCurves())
			{
				const FAttributeSetIndex Index = BoundFloats->GetTypedSet()->FindIndex(FName(TEXT("BoundCurve")));
				if (TestTrue(TEXT("Bound curve index resolves"), Index.IsValid()))
				{
					TestEqual(TEXT("Bound curve value matches"), (*BoundFloats)[Index].Value, BoundValue);
				}
			}
			else
			{
				AddError(TEXT("Output bundle should have a bound float curve map"));
			}

			// Unbound curve should land in the unbound float map.
			const TUnboundValueMap<FFloatAnimationAttribute>* UnboundFloats = OutputBundle.GetUnboundValueMaps().Find<FFloatAnimationAttribute>();
			if (TestNotNull(TEXT("Unbound float map exists"), UnboundFloats))
			{
				const FFloatAnimationAttribute* Found = UnboundFloats->Find(FName(TEXT("UnboundCurve")));
				if (TestNotNull(TEXT("Unbound curve found"), Found))
				{
					TestEqual(TEXT("Unbound curve value matches"), Found->Value, UnboundValue);
				}
			}
		}

		// ----- FPoseValueBundle -> FBlendedHeapCurve -----
		AddInfo(TEXT("FPoseValueBundle -> FBlendedHeapCurve"));
		{
			FPoseValueBundleHeap InputBundle(SetA);

			TBoundValueMap<FFloatAnimationAttribute>* BoundFloats = InputBundle.GetBoundValueMaps().FindOrAdd<FFloatAnimationAttribute>(FAttributeMappingKey::MakeFromTo<FFloatAnimationAttribute>());
			const FAttributeSetIndex BoundIndex = BoundFloats->GetTypedSet()->FindIndex(FName(TEXT("BoundCurve")));
			BoundFloats->SetValue(BoundIndex, FFloatAnimationAttribute{ BoundValue });

			TUnboundValueMap<FFloatAnimationAttribute>* UnboundFloats = InputBundle.GetUnboundValueMaps().FindOrAdd<FFloatAnimationAttribute>();
			UnboundFloats->Add(FName(TEXT("UnboundCurve")), FFloatAnimationAttribute{ UnboundValue });

			FBlendedHeapCurve OutputCurves;
			ConvertCurves(InputBundle, OutputCurves);

			bool bHasBound = false;
			const float OutBound = OutputCurves.Get(FName(TEXT("BoundCurve")), bHasBound);
			TestTrue(TEXT("Bound curve present in output"), bHasBound);
			TestEqual(TEXT("Bound curve value preserved"), OutBound, BoundValue);

			bool bHasUnbound = false;
			const float OutUnbound = OutputCurves.Get(FName(TEXT("UnboundCurve")), bHasUnbound);
			TestTrue(TEXT("Unbound curve present in output"), bHasUnbound);
			TestEqual(TEXT("Unbound curve value preserved"), OutUnbound, UnboundValue);
		}

		// ----- FPoseValueBundle -> FBlendedCurve -----
		AddInfo(TEXT("FPoseValueBundle -> FBlendedCurve"));
		{
			FMemMark MemMark(FMemStack::Get());

			FPoseValueBundleStack InputBundle(SetA);

			TBoundValueMap<FFloatAnimationAttribute>* BoundFloats = InputBundle.GetBoundValueMaps().FindOrAdd<FFloatAnimationAttribute>(FAttributeMappingKey::MakeFromTo<FFloatAnimationAttribute>());
			const FAttributeSetIndex BoundIndex = BoundFloats->GetTypedSet()->FindIndex(FName(TEXT("BoundCurve")));
			BoundFloats->SetValue(BoundIndex, FFloatAnimationAttribute{ BoundValue });

			TUnboundValueMap<FFloatAnimationAttribute>* UnboundFloats = InputBundle.GetUnboundValueMaps().FindOrAdd<FFloatAnimationAttribute>();
			UnboundFloats->Add(FName(TEXT("UnboundCurve")), FFloatAnimationAttribute{ UnboundValue });

			FBlendedCurve OutputCurves;
			ConvertCurves(InputBundle, OutputCurves);

			bool bHasBound = false;
			const float OutBound = OutputCurves.Get(FName(TEXT("BoundCurve")), bHasBound);
			TestTrue(TEXT("Bound curve present in output"), bHasBound);
			TestEqual(TEXT("Bound curve value preserved"), OutBound, BoundValue);

			bool bHasUnbound = false;
			const float OutUnbound = OutputCurves.Get(FName(TEXT("UnboundCurve")), bHasUnbound);
			TestTrue(TEXT("Unbound curve present in output"), bHasUnbound);
			TestEqual(TEXT("Unbound curve value preserved"), OutUnbound, UnboundValue);
		}

		return true;
	}

	// =========================================================================
	// ConvertAttributes
	// =========================================================================

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInteropUtilsTests_ConvertAttributes, "Animation.UAF.ValueRuntime.InteropUtils.ConvertAttributes", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FInteropUtilsTests_ConvertAttributes::RunTest(const FString& InParameters)
	{
		ON_SCOPE_EXIT{ FUtils::CleanupAfterTests(); };

		TValueOrError<TNonNullPtr<UAbstractSkeletonSetBinding>, FString> SetBindingResult = BuildSetBinding({});
		if (SetBindingResult.HasError())
		{
			AddError(SetBindingResult.GetError());
			return false;
		}
		TNonNullPtr<UAbstractSkeletonSetBinding> SetBinding = SetBindingResult.GetValue();
		const UAbstractSkeletonSetCollection* SetCollection = SetBinding->GetSetCollection();

		FUAFSetGuid SetAGuid = SetCollection->FindSetGuid(TEXT("SetA"));

		// Bind a vector attribute named "BoundVec" to SetA. "UnboundVec" is left unbound.
		SetBinding->AddAttributeToSet(FAnimationAttributeIdentifier(TEXT("BoundVec"), INDEX_NONE, NAME_None, FVectorAnimationAttribute::StaticStruct()), SetAGuid);

		const FAttributeBindingDataPtr& BindingData = GAttributeBindingDataCache.GetOrAdd(SetBinding, nullptr);
		FAttributeNamedSetPtr SetA = BindingData->FindNamedSet(TEXT("SetA"));

		const FVector BoundVecValue(1.0, 2.0, 3.0);
		const FVector UnboundVecValue(10.0, 20.0, 30.0);

		const FCompactPoseBoneIndex RootBoneIndex(0);

		// ----- FStackAttributeContainer -> FPoseValueBundle -----
		AddInfo(TEXT("FStackAttributeContainer -> FPoseValueBundle"));
		{
			FMemMark MemMark(FMemStack::Get());

			Anim::FStackAttributeContainer InputAttributes;
			FVectorAnimationAttribute BoundAttr;
			BoundAttr.Value = BoundVecValue;
			InputAttributes.Add<FVectorAnimationAttribute>(Anim::FAttributeId(FName(TEXT("BoundVec")), RootBoneIndex), BoundAttr);

			FVectorAnimationAttribute UnboundAttr;
			UnboundAttr.Value = UnboundVecValue;
			InputAttributes.Add<FVectorAnimationAttribute>(Anim::FAttributeId(FName(TEXT("UnboundVec")), RootBoneIndex), UnboundAttr);

			FPoseValueBundleStack OutputBundle(SetA);
			OutputBundle.InitWithValueSpace(FValueSpace(EValueSpaceType::Local));

			ConvertAttributes(InputAttributes, OutputBundle);

			TBoundValueMap<FVectorAnimationAttribute>* BoundVecs = OutputBundle.GetBoundValueMaps().Find<FVectorAnimationAttribute>(FAttributeMappingKey::MakeFromTo<FVectorAnimationAttribute>());
			if (TestNotNull(TEXT("Bound vec map exists"), BoundVecs))
			{
				const FAttributeSetIndex Index = BoundVecs->GetTypedSet()->FindIndex(FName(TEXT("BoundVec")));
				if (TestTrue(TEXT("Bound vec index valid"), Index.IsValid()))
				{
					TestTrue(TEXT("Bound vec value matches"), (*BoundVecs)[Index].Value.Equals(BoundVecValue));
				}
			}

			const TUnboundValueMap<FVectorAnimationAttribute>* UnboundVecs = OutputBundle.GetUnboundValueMaps().Find<FVectorAnimationAttribute>();
			if (TestNotNull(TEXT("Unbound vec map exists"), UnboundVecs))
			{
				const FVectorAnimationAttribute* Found = UnboundVecs->Find(FName(TEXT("UnboundVec")));
				if (TestNotNull(TEXT("Unbound vec found"), Found))
				{
					TestTrue(TEXT("Unbound vec value matches"), Found->Value.Equals(UnboundVecValue));
				}
			}
		}

		// ----- FHeapAttributeContainer -> FPoseValueBundle -----
		AddInfo(TEXT("FHeapAttributeContainer -> FPoseValueBundle"));
		{
			Anim::FHeapAttributeContainer InputAttributes;
			FVectorAnimationAttribute BoundAttr;
			BoundAttr.Value = BoundVecValue;
			InputAttributes.Add<FVectorAnimationAttribute>(Anim::FAttributeId(FName(TEXT("BoundVec")), RootBoneIndex), BoundAttr);

			FVectorAnimationAttribute UnboundAttr;
			UnboundAttr.Value = UnboundVecValue;
			InputAttributes.Add<FVectorAnimationAttribute>(Anim::FAttributeId(FName(TEXT("UnboundVec")), RootBoneIndex), UnboundAttr);

			FPoseValueBundleHeap OutputBundle(SetA);
			OutputBundle.InitWithValueSpace(FValueSpace(EValueSpaceType::Local));

			ConvertAttributes(InputAttributes, OutputBundle);

			TBoundValueMap<FVectorAnimationAttribute>* BoundVecs = OutputBundle.GetBoundValueMaps().Find<FVectorAnimationAttribute>(FAttributeMappingKey::MakeFromTo<FVectorAnimationAttribute>());
			if (TestNotNull(TEXT("Bound vec map exists"), BoundVecs))
			{
				const FAttributeSetIndex Index = BoundVecs->GetTypedSet()->FindIndex(FName(TEXT("BoundVec")));
				if (TestTrue(TEXT("Bound vec index valid"), Index.IsValid()))
				{
					TestTrue(TEXT("Bound vec value matches"), (*BoundVecs)[Index].Value.Equals(BoundVecValue));
				}
			}

			const TUnboundValueMap<FVectorAnimationAttribute>* UnboundVecs = OutputBundle.GetUnboundValueMaps().Find<FVectorAnimationAttribute>();
			if (TestNotNull(TEXT("Unbound vec map exists"), UnboundVecs))
			{
				const FVectorAnimationAttribute* Found = UnboundVecs->Find(FName(TEXT("UnboundVec")));
				if (TestNotNull(TEXT("Unbound vec found"), Found))
				{
					TestTrue(TEXT("Unbound vec value matches"), Found->Value.Equals(UnboundVecValue));
				}
			}
		}

		// ----- FMeshAttributeContainer -> FPoseValueBundle -----
		AddInfo(TEXT("FMeshAttributeContainer -> FPoseValueBundle"));
		{
			Anim::FMeshAttributeContainer InputAttributes;
			FVectorAnimationAttribute BoundAttr;
			BoundAttr.Value = BoundVecValue;
			InputAttributes.Add<FVectorAnimationAttribute>(Anim::FAttributeId(FName(TEXT("BoundVec")), RootBoneIndex), BoundAttr);

			FVectorAnimationAttribute UnboundAttr;
			UnboundAttr.Value = UnboundVecValue;
			InputAttributes.Add<FVectorAnimationAttribute>(Anim::FAttributeId(FName(TEXT("UnboundVec")), RootBoneIndex), UnboundAttr);

			FPoseValueBundleHeap OutputBundle(SetA);
			OutputBundle.InitWithValueSpace(FValueSpace(EValueSpaceType::Local));

			ConvertAttributes(InputAttributes, OutputBundle);

			TBoundValueMap<FVectorAnimationAttribute>* BoundVecs = OutputBundle.GetBoundValueMaps().Find<FVectorAnimationAttribute>(FAttributeMappingKey::MakeFromTo<FVectorAnimationAttribute>());
			if (TestNotNull(TEXT("Bound vec map exists"), BoundVecs))
			{
				const FAttributeSetIndex Index = BoundVecs->GetTypedSet()->FindIndex(FName(TEXT("BoundVec")));
				if (TestTrue(TEXT("Bound vec index valid"), Index.IsValid()))
				{
					TestTrue(TEXT("Bound vec value matches"), (*BoundVecs)[Index].Value.Equals(BoundVecValue));
				}
			}

			const TUnboundValueMap<FVectorAnimationAttribute>* UnboundVecs = OutputBundle.GetUnboundValueMaps().Find<FVectorAnimationAttribute>();
			if (TestNotNull(TEXT("Unbound vec map exists"), UnboundVecs))
			{
				const FVectorAnimationAttribute* Found = UnboundVecs->Find(FName(TEXT("UnboundVec")));
				if (TestNotNull(TEXT("Unbound vec found"), Found))
				{
					TestTrue(TEXT("Unbound vec value matches"), Found->Value.Equals(UnboundVecValue));
				}
			}
		}

		// ----- FPoseValueBundle -> FStackAttributeContainer -----
		AddInfo(TEXT("FPoseValueBundle -> FStackAttributeContainer"));
		{
			FMemMark MemMark(FMemStack::Get());

			FPoseValueBundleStack InputBundle(SetA);

			TBoundValueMap<FVectorAnimationAttribute>* BoundVecs = InputBundle.GetBoundValueMaps().FindOrAdd<FVectorAnimationAttribute>(FAttributeMappingKey::MakeFromTo<FVectorAnimationAttribute>());
			const FAttributeSetIndex BoundIndex = BoundVecs->GetTypedSet()->FindIndex(FName(TEXT("BoundVec")));
			FVectorAnimationAttribute BoundAttr;
			BoundAttr.Value = BoundVecValue;
			BoundVecs->SetValue(BoundIndex, BoundAttr);

			TUnboundValueMap<FVectorAnimationAttribute>* UnboundVecs = InputBundle.GetUnboundValueMaps().FindOrAdd<FVectorAnimationAttribute>();
			FVectorAnimationAttribute UnboundAttr;
			UnboundAttr.Value = UnboundVecValue;
			UnboundVecs->Add(FName(TEXT("UnboundVec")), UnboundAttr);

			Anim::FStackAttributeContainer OutputAttributes;
			ConvertAttributes(InputBundle, OutputAttributes);

			const FVectorAnimationAttribute* OutBound = OutputAttributes.Find<FVectorAnimationAttribute>(Anim::FAttributeId(FName(TEXT("BoundVec")), RootBoneIndex));
			if (TestNotNull(TEXT("Bound vec made it to output"), OutBound))
			{
				TestTrue(TEXT("Bound vec value preserved"), OutBound->Value.Equals(BoundVecValue));
			}

			const FVectorAnimationAttribute* OutUnbound = OutputAttributes.Find<FVectorAnimationAttribute>(Anim::FAttributeId(FName(TEXT("UnboundVec")), RootBoneIndex));
			if (TestNotNull(TEXT("Unbound vec made it to output"), OutUnbound))
			{
				TestTrue(TEXT("Unbound vec value preserved"), OutUnbound->Value.Equals(UnboundVecValue));
			}
		}

		// ----- FPoseValueBundle -> FHeapAttributeContainer -----
		AddInfo(TEXT("FPoseValueBundle -> FHeapAttributeContainer"));
		{
			FPoseValueBundleHeap InputBundle(SetA);

			TBoundValueMap<FVectorAnimationAttribute>* BoundVecs = InputBundle.GetBoundValueMaps().FindOrAdd<FVectorAnimationAttribute>(FAttributeMappingKey::MakeFromTo<FVectorAnimationAttribute>());
			const FAttributeSetIndex BoundIndex = BoundVecs->GetTypedSet()->FindIndex(FName(TEXT("BoundVec")));
			FVectorAnimationAttribute BoundAttr;
			BoundAttr.Value = BoundVecValue;
			BoundVecs->SetValue(BoundIndex, BoundAttr);

			TUnboundValueMap<FVectorAnimationAttribute>* UnboundVecs = InputBundle.GetUnboundValueMaps().FindOrAdd<FVectorAnimationAttribute>();
			FVectorAnimationAttribute UnboundAttr;
			UnboundAttr.Value = UnboundVecValue;
			UnboundVecs->Add(FName(TEXT("UnboundVec")), UnboundAttr);

			Anim::FHeapAttributeContainer OutputAttributes;
			ConvertAttributes(InputBundle, OutputAttributes);

			const FVectorAnimationAttribute* OutBound = OutputAttributes.Find<FVectorAnimationAttribute>(Anim::FAttributeId(FName(TEXT("BoundVec")), RootBoneIndex));
			if (TestNotNull(TEXT("Bound vec made it to output"), OutBound))
			{
				TestTrue(TEXT("Bound vec value preserved"), OutBound->Value.Equals(BoundVecValue));
			}

			const FVectorAnimationAttribute* OutUnbound = OutputAttributes.Find<FVectorAnimationAttribute>(Anim::FAttributeId(FName(TEXT("UnboundVec")), RootBoneIndex));
			if (TestNotNull(TEXT("Unbound vec made it to output"), OutUnbound))
			{
				TestTrue(TEXT("Unbound vec value preserved"), OutUnbound->Value.Equals(UnboundVecValue));
			}
		}

		// ----- FPoseValueBundle -> FMeshAttributeContainer -----
		AddInfo(TEXT("FPoseValueBundle -> FMeshAttributeContainer"));
		{
			FPoseValueBundleHeap InputBundle(SetA);

			TBoundValueMap<FVectorAnimationAttribute>* BoundVecs = InputBundle.GetBoundValueMaps().FindOrAdd<FVectorAnimationAttribute>(FAttributeMappingKey::MakeFromTo<FVectorAnimationAttribute>());
			const FAttributeSetIndex BoundIndex = BoundVecs->GetTypedSet()->FindIndex(FName(TEXT("BoundVec")));
			FVectorAnimationAttribute BoundAttr;
			BoundAttr.Value = BoundVecValue;
			BoundVecs->SetValue(BoundIndex, BoundAttr);

			TUnboundValueMap<FVectorAnimationAttribute>* UnboundVecs = InputBundle.GetUnboundValueMaps().FindOrAdd<FVectorAnimationAttribute>();
			FVectorAnimationAttribute UnboundAttr;
			UnboundAttr.Value = UnboundVecValue;
			UnboundVecs->Add(FName(TEXT("UnboundVec")), UnboundAttr);

			Anim::FMeshAttributeContainer OutputAttributes;
			ConvertAttributes(InputBundle, OutputAttributes);

			const FVectorAnimationAttribute* OutBound = OutputAttributes.Find<FVectorAnimationAttribute>(Anim::FAttributeId(FName(TEXT("BoundVec")), RootBoneIndex));
			if (TestNotNull(TEXT("Bound vec made it to output"), OutBound))
			{
				TestTrue(TEXT("Bound vec value preserved"), OutBound->Value.Equals(BoundVecValue));
			}

			const FVectorAnimationAttribute* OutUnbound = OutputAttributes.Find<FVectorAnimationAttribute>(Anim::FAttributeId(FName(TEXT("UnboundVec")), RootBoneIndex));
			if (TestNotNull(TEXT("Unbound vec made it to output"), OutUnbound))
			{
				TestTrue(TEXT("Unbound vec value preserved"), OutUnbound->Value.Equals(UnboundVecValue));
			}
		}

		return true;
	}

	// =========================================================================
	// ConvertBones
	// =========================================================================

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInteropUtilsTests_ConvertBones, "Animation.UAF.ValueRuntime.InteropUtils.ConvertBones", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FInteropUtilsTests_ConvertBones::RunTest(const FString& InParameters)
	{
		ON_SCOPE_EXIT{ FUtils::CleanupAfterTests(); };

		// Build a binding with a 3-bone skeleton: Root, ChildA, ChildB.
		TValueOrError<TNonNullPtr<UAbstractSkeletonSetBinding>, FString> SetBindingResult = BuildSetBinding([](TNonNullPtr<USkeleton> Skeleton)
			{
				FReferenceSkeleton& RefSkeleton = const_cast<FReferenceSkeleton&>(Skeleton->GetReferenceSkeleton());
				FReferenceSkeletonModifier SkeletonModifier(RefSkeleton, Skeleton);
				SkeletonModifier.Add(FMeshBoneInfo(TEXT("Root"), TEXT("Root"), INDEX_NONE), FTransform::Identity);
				SkeletonModifier.Add(FMeshBoneInfo(TEXT("ChildA"), TEXT("ChildA"), 0), FTransform::Identity);
				SkeletonModifier.Add(FMeshBoneInfo(TEXT("ChildB"), TEXT("ChildB"), 0), FTransform::Identity);
			});

		if (SetBindingResult.HasError())
		{
			AddError(SetBindingResult.GetError());
			return false;
		}
		TNonNullPtr<UAbstractSkeletonSetBinding> SetBinding = SetBindingResult.GetValue();
		const UAbstractSkeletonSetCollection* SetCollection = SetBinding->GetSetCollection();

		FUAFSetGuid SetAGuid = SetCollection->FindSetGuid(TEXT("SetA"));

		// Bind Root and ChildA to SetA. ChildB is intentionally unbound to verify pose fall-back to ref pose.
		SetBinding->AddBoneToSet(TEXT("Root"), SetAGuid);
		SetBinding->AddBoneToSet(TEXT("ChildA"), SetAGuid);

		const FAttributeBindingDataPtr& BindingData = GAttributeBindingDataCache.GetOrAdd(SetBinding, nullptr);
		FAttributeNamedSetPtr SetA = BindingData->FindNamedSet(TEXT("SetA"));

		// Build a minimal reference pose covering the three bones at LOD 0.
		USkeleton* Skeleton = const_cast<USkeleton*>(SetBinding->GetSkeleton().Get());
		FReferencePose RefPose;
		BuildSimpleReferencePose(Skeleton, { TEXT("Root"), TEXT("ChildA"), TEXT("ChildB") }, RefPose);

		const FTransform RootTransform(FQuat::Identity, FVector(1.0, 0.0, 0.0));
		const FTransform ChildATransform(FQuat::Identity, FVector(0.0, 2.0, 0.0));
		const FTransform ChildBTransform(FQuat::Identity, FVector(0.0, 0.0, 3.0));

		// ----- FLODPoseHeap -> FPoseValueBundle -----
		AddInfo(TEXT("FLODPoseHeap -> FPoseValueBundle"));
		{
			FLODPoseHeap InputPose(RefPose, /*LODLevel=*/0, /*bSetRefPose=*/false, /*bAdditive=*/false);
			InputPose.LocalTransformsView[0] = RootTransform;
			InputPose.LocalTransformsView[1] = ChildATransform;
			InputPose.LocalTransformsView[2] = ChildBTransform;

			FPoseValueBundleHeap OutputBundle(SetA);
			OutputBundle.InitWithValueSpace(FValueSpace(EValueSpaceType::Local));

			ConvertBones(InputPose, OutputBundle);

			TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransforms = OutputBundle.FindBoneTransforms();
			if (TestNotNull(TEXT("Bone transforms map exists"), BoneTransforms))
			{
				const FAttributeTypedSetPtr& TypedSet = BoneTransforms->GetTypedSet();

				const FAttributeSetIndex RootIndex = TypedSet->FindIndex(FName(TEXT("Root")));
				if (TestTrue(TEXT("Root index valid"), RootIndex.IsValid()))
				{
					TestTrue(TEXT("Root transform copied"), (*BoneTransforms)[RootIndex].Value.Equals(RootTransform));
				}

				const FAttributeSetIndex ChildAIndex = TypedSet->FindIndex(FName(TEXT("ChildA")));
				if (TestTrue(TEXT("ChildA index valid"), ChildAIndex.IsValid()))
				{
					TestTrue(TEXT("ChildA transform copied"), (*BoneTransforms)[ChildAIndex].Value.Equals(ChildATransform));
				}

				// ChildB was not bound to the set, so it should not appear.
				const FAttributeSetIndex ChildBIndex = TypedSet->FindIndex(FName(TEXT("ChildB")));
				TestFalse(TEXT("ChildB is not bound to SetA"), ChildBIndex.IsValid());
			}
		}

		// ----- FLODPoseStack -> FPoseValueBundle -----
		AddInfo(TEXT("FLODPoseStack -> FPoseValueBundle"));
		{
			FMemMark MemMark(FMemStack::Get());

			FLODPoseStack InputPose(RefPose, /*LODLevel=*/0, /*bSetRefPose=*/false, /*bAdditive=*/false);
			InputPose.LocalTransformsView[0] = RootTransform;
			InputPose.LocalTransformsView[1] = ChildATransform;
			InputPose.LocalTransformsView[2] = ChildBTransform;

			FPoseValueBundleStack OutputBundle(SetA);
			OutputBundle.InitWithValueSpace(FValueSpace(EValueSpaceType::Local));

			ConvertBones(InputPose, OutputBundle);

			TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransforms = OutputBundle.FindBoneTransforms();
			if (TestNotNull(TEXT("Bone transforms map exists"), BoneTransforms))
			{
				const FAttributeTypedSetPtr& TypedSet = BoneTransforms->GetTypedSet();

				const FAttributeSetIndex RootIndex = TypedSet->FindIndex(FName(TEXT("Root")));
				if (TestTrue(TEXT("Root index valid"), RootIndex.IsValid()))
				{
					TestTrue(TEXT("Root transform copied"), (*BoneTransforms)[RootIndex].Value.Equals(RootTransform));
				}

				const FAttributeSetIndex ChildAIndex = TypedSet->FindIndex(FName(TEXT("ChildA")));
				if (TestTrue(TEXT("ChildA index valid"), ChildAIndex.IsValid()))
				{
					TestTrue(TEXT("ChildA transform copied"), (*BoneTransforms)[ChildAIndex].Value.Equals(ChildATransform));
				}

				// ChildB was not bound to the set, so it should not appear.
				const FAttributeSetIndex ChildBIndex = TypedSet->FindIndex(FName(TEXT("ChildB")));
				TestFalse(TEXT("ChildB is not bound to SetA"), ChildBIndex.IsValid());
			}
		}

		// ----- FPoseValueBundle -> FLODPoseHeap -----
		AddInfo(TEXT("FPoseValueBundle -> FLODPoseHeap"));
		{
			FPoseValueBundleHeap InputBundle(SetA);
			InputBundle.InitWithValueSpace(FValueSpace(EValueSpaceType::Local));

			TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransforms = InputBundle.FindBoneTransforms();
			if (!TestNotNull(TEXT("Input bundle has bone transforms"), BoneTransforms))
			{
				return false;
			}

			const FAttributeTypedSetPtr& TypedSet = BoneTransforms->GetTypedSet();
			const FAttributeSetIndex RootIndex = TypedSet->FindIndex(FName(TEXT("Root")));
			const FAttributeSetIndex ChildAIndex = TypedSet->FindIndex(FName(TEXT("ChildA")));

			FBoneTransformAnimationAttribute RootAttr; RootAttr.Value = RootTransform;
			FBoneTransformAnimationAttribute ChildAAttr; ChildAAttr.Value = ChildATransform;
			BoneTransforms->SetValue(RootIndex, RootAttr);
			BoneTransforms->SetValue(ChildAIndex, ChildAAttr);

			// Pre-fill the LOD pose with sentinel values to verify Root/ChildA get overwritten and ChildB
			// falls back to ref-pose (because it is not bound in SetA).
			FLODPoseHeap OutputPose(RefPose, /*LODLevel=*/0, /*bSetRefPose=*/false, /*bAdditive=*/false);
			const FTransform Sentinel(FQuat::Identity, FVector(99.0, 99.0, 99.0));
			OutputPose.LocalTransformsView[0] = Sentinel;
			OutputPose.LocalTransformsView[1] = Sentinel;
			OutputPose.LocalTransformsView[2] = Sentinel;

			ConvertBones(InputBundle, OutputPose);

			TestTrue(TEXT("Root transform restored"), ((FTransform)OutputPose.LocalTransformsView[0]).Equals(RootTransform));
			TestTrue(TEXT("ChildA transform restored"), ((FTransform)OutputPose.LocalTransformsView[1]).Equals(ChildATransform));
			// ChildB is unbound, should fall back to its ref-pose transform (identity here).
			TestTrue(TEXT("ChildB falls back to ref pose"), ((FTransform)OutputPose.LocalTransformsView[2]).Equals(FTransform::Identity));
		}

		// ----- FPoseValueBundle -> FLODPoseStack -----
		AddInfo(TEXT("FPoseValueBundle -> FLODPoseStack"));
		{
			FMemMark MemMark(FMemStack::Get());

			FPoseValueBundleStack InputBundle(SetA);
			InputBundle.InitWithValueSpace(FValueSpace(EValueSpaceType::Local));

			TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransforms = InputBundle.FindBoneTransforms();
			if (!TestNotNull(TEXT("Input bundle has bone transforms"), BoneTransforms))
			{
				return false;
			}

			const FAttributeTypedSetPtr& TypedSet = BoneTransforms->GetTypedSet();
			const FAttributeSetIndex RootIndex = TypedSet->FindIndex(FName(TEXT("Root")));
			const FAttributeSetIndex ChildAIndex = TypedSet->FindIndex(FName(TEXT("ChildA")));

			FBoneTransformAnimationAttribute RootAttr; RootAttr.Value = RootTransform;
			FBoneTransformAnimationAttribute ChildAAttr; ChildAAttr.Value = ChildATransform;
			BoneTransforms->SetValue(RootIndex, RootAttr);
			BoneTransforms->SetValue(ChildAIndex, ChildAAttr);

			// Pre-fill the LOD pose with sentinel values to verify Root/ChildA get overwritten and ChildB
			// falls back to ref-pose (because it is not bound in SetA).
			FLODPoseStack OutputPose(RefPose, /*LODLevel=*/0, /*bSetRefPose=*/false, /*bAdditive=*/false);
			const FTransform Sentinel(FQuat::Identity, FVector(99.0, 99.0, 99.0));
			OutputPose.LocalTransformsView[0] = Sentinel;
			OutputPose.LocalTransformsView[1] = Sentinel;
			OutputPose.LocalTransformsView[2] = Sentinel;

			ConvertBones(InputBundle, OutputPose);

			TestTrue(TEXT("Root transform restored"), ((FTransform)OutputPose.LocalTransformsView[0]).Equals(RootTransform));
			TestTrue(TEXT("ChildA transform restored"), ((FTransform)OutputPose.LocalTransformsView[1]).Equals(ChildATransform));
			// ChildB is unbound, should fall back to its ref-pose transform (identity here).
			TestTrue(TEXT("ChildB falls back to ref pose"), ((FTransform)OutputPose.LocalTransformsView[2]).Equals(FTransform::Identity));
		}

		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
