// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UControlRig;
class URigHierarchy;
class UNodeMappingContainer;
class FControlRigPoseAdapter;
class USkeletalMeshComponent;
struct FBoneContainer;
struct FBoneReference;
struct FPoseContext;
struct FControlRigIOSettings;
struct FCompactPose;

template <class T>
class TAutoConsoleVariable;

extern TAutoConsoleVariable<int32> CVarControlRigEnableAnimNodePerformanceOptimizations;

struct CONTROLRIG_API FControlRigHierarchyMappings
{
	FControlRigHierarchyMappings() = default;

	void InitializeInstance();

	void LinkToHierarchy(URigHierarchy* InHierarchy);

	bool CanExecute() const
	{
		return !bEnablePoseAdapter || PoseAdapter.IsValid();
	}

	bool IsPoseAdapterEnabled() const
	{
		return bEnablePoseAdapter;
	}

	void ResetRefPoseSetterHash()
	{
		RefPoseSetterHash.Reset();
	}

	void UpdateControlRigRefPoseIfNeeded(UControlRig* ControlRig
		, const UObject* InstanceObject
		, const USkeletalMeshComponent* SkeletalMeshComponent
		, const FBoneContainer& RequiredBones
		, bool bInSetRefPoseFromSkeleton
		, bool bIncludePoseInHash);

	void UpdateInputOutputMappingIfRequired(UControlRig* InControlRig
		, URigHierarchy* InHierarchy
		, const FBoneContainer& InRequiredBones
		, const TArray<FBoneReference>& InInputBonesToTransfer
		, const TArray<FBoneReference>& InOutputBonesToTransfer
		, const TWeakObjectPtr<UNodeMappingContainer>& InNodeMappingContainer
		, bool bInTransferPoseInGlobalSpace
		, bool bResetInputPoseToInitial);

	void UpdateInput(UControlRig* ControlRig
		, FPoseContext& InOutput
		, const FControlRigIOSettings& InInputSettings
		, const FControlRigIOSettings& InOutputSettings
		, TWeakObjectPtr<UNodeMappingContainer>& InNodeMappingContainer
		, bool bInExecute
		, bool bInTransferInputPose
		, bool bInResetInputPoseToInitial
		, bool bInTransferPoseInGlobalSpace
		, bool bInTransferInputCurves);

	void UpdateOutput(UControlRig* ControlRig
		, FPoseContext& InOutput
		, const FControlRigIOSettings& InOutputSettings
		, TWeakObjectPtr<UNodeMappingContainer>& InNodeMappingContainer
		, bool bInExecute
		, bool bInTransferPoseInGlobalSpace);

	const TArray<TPair<uint16, uint16>>& GetControlRigBoneInputMappingByIndex() const
	{
		return ControlRigBoneInputMappingByIndex;
	}

	TArray<TPair<uint16, uint16>>& GetControlRigBoneOutputMappingByIndex()
	{
		return ControlRigBoneOutputMappingByIndex;
	}

	const TMap<FName, uint16>& GetControlRigBoneInputMappingByName() const
	{
		return ControlRigBoneInputMappingByName;
	}

	TMap<FName, uint16>& GetControlRigBoneOutputMappingByName()
	{
		return ControlRigBoneOutputMappingByName;
	}

	bool CheckPoseAdapter() const;
	bool IsUpdateToDate(const URigHierarchy* InHierarchy) const;
	void PerformUpdateToDate(UControlRig* ControlRig
		, URigHierarchy* InHierarchy
		, const FBoneContainer& InRequiredBones
		, const TWeakObjectPtr<UNodeMappingContainer>& InNodeMappingContainer
		, bool bInTransferPoseInGlobalSpace
		, bool bInResetInputPoseToInitial);

private:
	void SetEnablePoseAdapter(bool bInEnablePoseAdapter);

	// Update IO whithout PoseAdapter
	void UpdateInputOutputMappingIfRequiredImpl(UControlRig* InControlRig
		, URigHierarchy* InHierarchy
		, const FBoneContainer& InRequiredBones
		, const TArray<FBoneReference>& InInputBonesToTransfer
		, const TArray<FBoneReference>& InOutputBonesToTransfer
		, const TWeakObjectPtr<UNodeMappingContainer>& InNodeMappingContainer);

	/** Complete mapping from skeleton to control rig bone index */
	TArray<TPair<uint16, uint16>> ControlRigBoneInputMappingByIndex;
	TArray<TPair<uint16, uint16>> ControlRigBoneOutputMappingByIndex;

	/** Complete mapping from skeleton to curve name */
	TArray<TPair<uint16, FName>> ControlRigCurveMappingByIndex;

	/** Rig Hierarchy bone name to required array index mapping */
	TMap<FName, uint16> ControlRigBoneInputMappingByName;
	TMap<FName, uint16> ControlRigBoneOutputMappingByName;

	/** Rig Curve name to Curve mapping */
	TMap<FName, FName> ControlRigCurveMappingByName;

	TArray<bool> HierarchyCurveCopied;

	TSharedPtr<FControlRigPoseAdapter> PoseAdapter;

	// A hash to encode the pointer to anim instance
	TOptional<int32> RefPoseSetterHash;

	bool bEnablePoseAdapter = false;
};
