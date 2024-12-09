// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Rigs/RigHierarchyPoseAdapter.h"
#include "Rigs/RigHierarchyDefines.h"
#include "BonePose.h"

class UControlRig;
class URigHierarchy;
class UNodeMappingContainer;
struct FBoneContainer;
struct FBlendedCurve;
struct FRigElementKeyAndIndex;

class CONTROLRIG_API FControlRigPoseAdapter : public FRigHierarchyPoseAdapter
{
public:
	FControlRigPoseAdapter() = default;

	// --- FRigHierarchyPoseAdapter overrides start ---
	virtual void PostLinked(URigHierarchy* InHierarchy) override;
	virtual void PreUnlinked(URigHierarchy* InHierarchy) override;
	virtual bool IsUpdateToDate(const URigHierarchy* InHierarchy) const override;
	// --- FRigHierarchyPoseAdapter overrides end ---

	const TArray<int32>& GetBonesToResetToInitial() const
	{
		return BonesToResetToInitial;
	}

	const TArray<FTransform>& GetLocalPose() const
	{
		return LocalPose;
	}

	const TArray<FTransform> GetGlobalPose() const
	{
		return LocalPose;
	}

	void CopyBonesFrom(const FCompactPose& InPose)
	{
		InPose.CopyBonesTo(LocalPose);
	}

	const TMap<FName, int32> GetHierarchyCurveLookup() const
	{
		return HierarchyCurveLookup;
	}

	bool GetTransferInLocalSpace() const
	{
		return bTransferInLocalSpace;
	}

	void SetHierarchyCurvesLookup(const TArray<FRigBaseElement*>& InHierarchyCurves);

	const TArray<int32>& GetPoseCurveToHierarchyCurve() const
	{
		return PoseCurveToHierarchyCurve;
	}

	void SetPoseCurveToHierarchyCurve(const TArray<FRigBaseElement*> InHierarchyCurves, const FBlendedCurve& InCurve);

	void UpdateInputOutputMappingIfRequired(UControlRig* InControlRig
		, URigHierarchy* InHierarchy
		, const FBoneContainer& InRequiredBones
		, const TWeakObjectPtr<UNodeMappingContainer>& InNodeMappingContainer
		, bool bInTransferPoseInGlobalSpace
		, bool bInResetInputPoseToInitial);

	void ConvertToLocalPose();
	void ConvertToGlobalPose();
	const FTransform& GetLocalTransform(int32 InIndex);
	const FTransform& GetGlobalTransform(int32 InIndex);

	void UpdateDirtyStates(const TOptional<bool> InLocalIsPrimary = TOptional<bool>());
	void ComputeDependentTransforms();
	void MarkDependentsDirty();

	void UnlinkTransformStorage();

protected:
	struct FDependentTransform
	{
		FDependentTransform()
			: KeyAndIndex()
			, TransformType(ERigTransformType::InitialLocal)
			, StorageType(ERigTransformStorageType::Pose)
			, DirtyState(nullptr)
		{}

		FDependentTransform(const FRigElementKeyAndIndex& InKeyAndIndex, ERigTransformType::Type InTransformType, ERigTransformStorageType::Type InStorageType, FRigLocalAndGlobalDirtyState* InDirtyState)
			: KeyAndIndex(InKeyAndIndex)
			, TransformType(InTransformType)
			, StorageType(InStorageType)
			, DirtyState(InDirtyState)
		{}

		FRigElementKeyAndIndex KeyAndIndex;
		ERigTransformType::Type TransformType;
		ERigTransformStorageType::Type StorageType;
		FRigLocalAndGlobalDirtyState* DirtyState;
	};

	TArray<int32> ParentPoseIndices;
	TArray<bool> RequiresHierarchyForSpaceConversion;
	TArray<FTransform> LocalPose;
	TArray<FTransform> GlobalPose;
	TArray<bool> LocalPoseIsDirty;
	TArray<bool> GlobalPoseIsDirty;
	TArray<int32> PoseCurveToHierarchyCurve;
	
	TMap<FName, int32> HierarchyCurveLookup;
	TArray<int32> BonesToResetToInitial;

	TMap<uint16, uint16> ElementIndexToPoseIndex;
	TArray<int32> PoseIndexToElementIndex;

	TArray<FDependentTransform> Dependents;

	URigHierarchy* Hierarchy = nullptr;

	bool bTransferInLocalSpace = true;
	bool bRequiresResetPoseToInitial = true;
	bool bEnabled = true;

	friend struct FAnimNode_ControlRigBase;
};
