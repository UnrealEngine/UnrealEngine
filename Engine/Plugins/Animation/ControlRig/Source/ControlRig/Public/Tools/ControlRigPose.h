// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
/**
*  Data To Store and Apply the Control Rig Pose
*/

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "TransformNoScale.h"
#include "Engine/SkeletalMesh.h"
#include "ControlRigToolAsset.h"
#include "Tools/ControlRigPoseMirrorTable.h"
#include "Rigs/RigControlHierarchy.h"
#include "ControlRigPose.generated.h"

#define UE_API CONTROLRIG_API

class UControlRig;
/**
* The Data Stored For Each Control in A Pose.
*/
USTRUCT(BlueprintType)
struct FRigControlCopy
{
	GENERATED_BODY()

		FRigControlCopy()
		: Name(NAME_None)
		, ControlType(ERigControlType::Transform)
		, ParentKey()
		, Value()
		, OffsetTransform(FTransform::Identity)
		, ParentTransform(FTransform::Identity)
		, LocalTransform(FTransform::Identity)
		, GlobalTransform(FTransform::Identity)

	{
	}

	FRigControlCopy(FRigControlElement* InControlElement, URigHierarchy* InHierarchy, bool bGetValues = true)
	{
		Name = InControlElement->GetFName();
		ControlType = InHierarchy->GetControlType(InControlElement);
		if (bGetValues)
		{
			Value = InHierarchy->GetControlValue(InControlElement, ERigControlValueType::Current);
			ParentKey = InHierarchy->GetFirstParent(InControlElement->GetKey());
			OffsetTransform = InHierarchy->GetControlOffsetTransform(InControlElement, ERigTransformType::CurrentLocal);

			ParentTransform = InHierarchy->GetParentTransform(InControlElement, ERigTransformType::CurrentGlobal);
			LocalTransform = InHierarchy->GetTransform(InControlElement, ERigTransformType::CurrentLocal);
			GlobalTransform = InHierarchy->GetTransform(InControlElement, ERigTransformType::CurrentGlobal);
		}
	}

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Names")
	FName Name;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Type")
	ERigControlType ControlType;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Names")
	FRigElementKey ParentKey;

	UPROPERTY()
	FRigControlValue Value;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Transforms")
	FTransform OffsetTransform;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Transforms")
	FTransform ParentTransform;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Transforms")
	FTransform LocalTransform;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Transforms")
	FTransform GlobalTransform;

};

/**
* Optional context for FControlRigControlPose::PastePoseInternal, used by the editor pose controller to
* paste at a specific time and key only specific channels (e.g. mirroring on selected keys). Left at its
* defaults it reproduces the legacy paste exactly: current time, all transform channels, per-call mirror table.
*/
struct FControlRigPastePoseContext
{
	/** Time in seconds to write keys at. FLT_MAX means "use the current sequencer time" (legacy behavior). */
	float LocalTimeSeconds = FLT_MAX;

	/**
	* When non-null, the paste is restricted to the controls in this map and each control keys only the
	* listed channels. When null, the legacy rule applies: selected controls paste with the full mask.
	*/
	const TMap<FName, EControlRigContextChannelToKey>* ChannelMask = nullptr;

	/**
	* Explicit set of controls to paste onto, overriding the default "paste onto the rig's currently selected
	* controls" rule. Only consulted when ChannelMask is null. A non-null empty set pastes the entire pose (every
	* control present in the pose); a non-null non-empty set pastes only the named controls; null keeps the legacy
	* rule (only the controls the rig currently has selected).
	*/
	const TSet<FName>* SelectedControls = nullptr;

	/** When non-null, shared across a multi-pose paste instead of building a per-call local mirror table. */
	FControlRigPoseMirrorTable* SharedMirrorTable = nullptr;

	/**
	* When true, control values are applied with EControlRigSetKey::Never - no per-control auto-key fan-out and no
	* forced additive solve. The caller is expected to key separately (e.g. one batched pass). Overrides bDoKey.
	*/
	bool bSuppressAutoKey = false;
};

/** Per-local-axis value flip signs (+1/-1) that mirroring applies to a control's translation, rotation and scale channels. */
struct FControlRigMirrorChannelSigns
{
	FVector Translation = FVector::OneVector;
	FVector Rotation = FVector::OneVector; // euler XYZ
	FVector Scale = FVector::OneVector;
};

/**
* Computes the per-axis value flip signs the pose mirror applies to ControlName - the matched-pair factors when a
* mirror match exists, otherwise the mirror-axis reflection. Scalar/Vector2D controls are not spatially mirrored
* (their values are copied), so their signs are all +1. Used to optionally flip copied key tangents when mirroring.
*/
UE_API FControlRigMirrorChannelSigns GetControlRigMirrorChannelSigns(UControlRig* ControlRig, const FName& ControlName);

/**
* The Data Stored For Each Pose and associated Functions to Store and Paste It
*/
USTRUCT(BlueprintType)
struct FControlRigControlPose
{
	GENERATED_USTRUCT_BODY()

	FControlRigControlPose() {};
	FControlRigControlPose(UControlRig* InControlRig, bool bUseAll)
	{
		SavePose(InControlRig, bUseAll);
	}
	~FControlRigControlPose() = default;

	UE_API void SavePose(UControlRig* ControlRig, bool bUseAll, bool bSaveValues = true);
	/** Saves only the named controls (cheaper than bUseAll when mirroring a subset - avoids per-control space-switch evaluates for controls you don't need). */
	UE_API void SavePose(UControlRig* ControlRig, const TSet<FName>& InControlNames, bool bSaveValues = true);
	UE_API void PastePose(UControlRig* ControlRig, bool bDoKey, bool bDoMirror, const TSet<FName>* InSelectedControls = nullptr);
	UE_API void SetControlMirrorTransform(bool bDoLocalSpace, UControlRig* ControlRig, const FName& Name, bool bIsMatched,
		const FTransform& GlobalTrnnsform, const FTransform& LocalTransform, bool bNotify, const  FRigControlModifiedContext& Context, bool bSetupUndo);
	UE_API void PastePoseInternal(UControlRig* ControlRig, bool bDoKey, bool bDoMirror, const TArray<FRigControlCopy>& ControlsToPaste);
	UE_API void PastePoseInternal(UControlRig* ControlRig, bool bDoKey, bool bDoMirror, const TArray<FRigControlCopy>& ControlsToPaste, const FControlRigPastePoseContext& PasteContext);
	UE_API void BlendWithInitialPoses(FControlRigControlPose& InitialPose, UControlRig* ControlRig, bool bDoKey, bool bDoMirror, float BlendValue, bool bDoAdditive = false);

	UE_API bool ContainsName(const FName& Name) const;
	UE_API void ReplaceControlName(const FName& Name, const FName& NewName);
	UE_API TArray<FName> GetControlNames() const;

	UE_API void SetUpControlMap();
	TArray<FRigControlCopy> GetPoses() const {return CopyOfControls;};

public:
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Controls")
	TArray<FRigControlCopy> CopyOfControls;

	//Cache of the Map, Used to make pasting faster.
	TMap<FName, int32>  CopyOfControlsNameToIndex;
};


/**
* An individual Pose made of Control Rig Controls
*/
UCLASS(MinimalAPI, BlueprintType)
class UControlRigPoseAsset : public UObject
{
	GENERATED_UCLASS_BODY()

public:

	//UOBJECT
	UE_API virtual void PostLoad() override;

	UFUNCTION(BlueprintCallable, Category = "Pose")
	UE_API void SavePose(UControlRig* InControlRig, bool bUseAll, bool bSaveValues = true);

	/**
	* Non-Blueprint overload taking an explicit control override (see FControlRigPastePoseContext::SelectedControls):
	* null keeps the legacy selection, an empty set pastes the whole pose, a non-empty set only its controls. Honored on
	* the non-additive path only. Intentionally has no default arg so it stays unambiguous with the 4-arg Blueprint overload.
	*/
	UE_API void PastePose(UControlRig* InControlRig, bool bDoKey, bool bDoMirror, bool bDoAdditive, const TSet<FName>* InSelectedControls);

	UFUNCTION(BlueprintCallable, Category = "Pose")
	UE_API void PastePose(UControlRig* InControlRig, bool bDoKey = false, bool bDoMirror = false, bool bDoAdditive = false);
	
	UFUNCTION(BlueprintCallable, Category = "Pose")
	UE_API void SelectControls(UControlRig* InControlRig, bool bDoMirror = false, bool bClearSelection = true);

	UE_API TArray<FRigControlCopy> GetCurrentPose(UControlRig* InControlRig);

	UFUNCTION(BlueprintCallable, Category = "Pose")
	UE_API void GetCurrentPose(UControlRig* InControlRig, FControlRigControlPose& OutPose);

	UFUNCTION(BlueprintPure, Category = "Pose")
	UE_API TArray<FName> GetControlNames() const;

	UFUNCTION(BlueprintCallable, Category = "Pose")
	UE_API void ReplaceControlName(const FName& CurrentName, const FName& NewName);

	UE_DEPRECATED(5.7, "Function is no longer needed.")
	UFUNCTION(BlueprintCallable, Category = "Pose")
	void SetUpMirrorMatchTable(UControlRig* InControlRig){};


	UFUNCTION(BlueprintPure, Category = "Pose")
	UE_API bool DoesMirrorMatch(UControlRig* ControlRig, const FName& ControlName);

	UE_API void BlendWithInitialPoses(FControlRigControlPose& InitialPose, UControlRig* ControlRig, bool bDoKey, bool bdoMirror, float BlendValue, bool bDoAdditive = false);

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Pose")
	FControlRigControlPose Pose;

private:
	FControlRigPoseMirrorTable MirrorMatchTable;
};

#undef UE_API
