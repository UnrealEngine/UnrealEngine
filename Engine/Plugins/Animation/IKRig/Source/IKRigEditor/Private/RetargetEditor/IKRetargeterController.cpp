// Copyright Epic Games, Inc. All Rights Reserved.

#include "RetargetEditor/IKRetargeterController.h"

#include "ScopedTransaction.h"
#include "Algo/LevenshteinDistance.h"
#include "Engine/SkeletalMesh.h"
#include "Retargeter/IKRetargeter.h"
#include "RigEditor/IKRigController.h"
#include "IKRigEditor.h"
#include "RetargetEditor/IKRetargeterPoseGenerator.h"
#include "Retargeter/IKRetargetOps.h"
#include "Retargeter/RetargetOps/FKChainsOp.h"
#include "Retargeter/RetargetOps/IKChainsOp.h"
#include "Retargeter/RetargetOps/PelvisMotionOp.h"
#include "Retargeter/RetargetOps/RootMotionGeneratorOp.h"
#include "Retargeter/RetargetOps/RunIKRigOp.h"
#include "RigEditor/IKRigDetailCustomizations.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(IKRetargeterController)

#define LOCTEXT_NAMESPACE "IKRetargeterController"


UIKRetargeterController* UIKRetargeterController::GetController(const UIKRetargeter* InRetargeterAsset)
{
	if (!InRetargeterAsset)
	{
		return nullptr;
	}

	if (!InRetargeterAsset->Controller)
	{
		UIKRetargeterController* Controller = NewObject<UIKRetargeterController>();
		Controller->Asset = const_cast<UIKRetargeter*>(InRetargeterAsset);
		Controller->Asset->Controller = Controller;
	}

	return Cast<UIKRetargeterController>(InRetargeterAsset->Controller);
}

UIKRetargeterController::UIKRetargeterController()
{
	StructViewer = CreateDefaultSubobject<UIKRigStructViewer>(TEXT("RetargetSettingsViewer"));
	StructViewer->OnStructPropertyEdited().AddLambda([this]()
	{
		BroadcastNeedsReinitialized();
	});
}

void UIKRetargeterController::PostInitProperties()
{
	Super::PostInitProperties();
	AutoPoseGenerator = MakeUnique<FRetargetAutoPoseGenerator>(this);
}

UIKRetargeter* UIKRetargeterController::GetAsset() const
{
	return Asset;
}

void UIKRetargeterController::CleanAsset() const
{
	FScopeLock Lock(&ControllerLock);
	Asset->GetChainMapping().CleanMapping(GetIKRig(ERetargetSourceOrTarget::Source), GetIKRig(ERetargetSourceOrTarget::Target));
	CleanPoseList(ERetargetSourceOrTarget::Source);
	CleanPoseList(ERetargetSourceOrTarget::Target);
}

void UIKRetargeterController::SetIKRig(const ERetargetSourceOrTarget SourceOrTarget, UIKRigDefinition* IKRig) const
{
	FScopeLock Lock(&ControllerLock);
	
	FScopedReinitializeIKRetargeter Reinitialize(this);
	
	if (SourceOrTarget == ERetargetSourceOrTarget::Source)
	{
		Asset->SourceIKRigAsset = IKRig;
		Asset->SourcePreviewMesh = IKRig ? IKRig->GetPreviewMesh() : nullptr;
	}
	else
	{
		Asset->TargetIKRigAsset = IKRig;
		Asset->TargetPreviewMesh = IKRig ? IKRig->GetPreviewMesh() : nullptr;
	}
	
	// re-ask to fix root height for this mesh
	if (IKRig)
	{
		SetAskedToFixRootHeightForMesh(GetPreviewMesh(SourceOrTarget), false);
	}

	Asset->GetChainMapping().CleanMapping(GetIKRig(ERetargetSourceOrTarget::Source), GetIKRig(ERetargetSourceOrTarget::Target));
	
	constexpr bool bForceRemap = false;
	AutoMapChains(EAutoMapChainType::Exact, bForceRemap);

	// update any editors attached to this asset
	BroadcastIKRigReplaced(SourceOrTarget);
	BroadcastPreviewMeshReplaced(SourceOrTarget);
}

const UIKRigDefinition* UIKRetargeterController::GetIKRig(const ERetargetSourceOrTarget SourceOrTarget) const
{
	FScopeLock Lock(&ControllerLock);
	return Asset->GetIKRig(SourceOrTarget);
}

UIKRigDefinition* UIKRetargeterController::GetIKRigWriteable(const ERetargetSourceOrTarget SourceOrTarget) const
{
	FScopeLock Lock(&ControllerLock);
	return Asset->GetIKRigWriteable(SourceOrTarget);
}

void UIKRetargeterController::SetPreviewMesh(
	const ERetargetSourceOrTarget SourceOrTarget,
	USkeletalMesh* PreviewMesh) const
{
	FScopeLock Lock(&ControllerLock);

	FScopedTransaction Transaction(LOCTEXT("SetPreviewMesh_Transaction", "Set Preview Mesh"));
	FScopedReinitializeIKRetargeter Reinitialize(this);
	
	if (SourceOrTarget == ERetargetSourceOrTarget::Source)
	{
		Asset->SourcePreviewMesh = PreviewMesh;
	}
	else
	{
		Asset->TargetPreviewMesh = PreviewMesh;
	}
	
	// re-ask to fix root height for this mesh
	SetAskedToFixRootHeightForMesh(PreviewMesh, false);
	
	// update any editors attached to this asset
	BroadcastPreviewMeshReplaced(SourceOrTarget);
}

USkeletalMesh* UIKRetargeterController::GetPreviewMesh(const ERetargetSourceOrTarget SourceOrTarget) const
{
	FScopeLock Lock(&ControllerLock);
	
	// can't preview anything if target IK Rig is null
	const UIKRigDefinition* IKRig = GetIKRig(SourceOrTarget);
	if (!IKRig)
	{
		return nullptr;
	}

	// optionally prefer override if one is provided
	const TSoftObjectPtr<USkeletalMesh> PreviewMesh = SourceOrTarget == ERetargetSourceOrTarget::Source ? Asset->SourcePreviewMesh : Asset->TargetPreviewMesh;
	if (!PreviewMesh.IsNull())
	{
		return PreviewMesh.LoadSynchronous();
	}

	// fallback to preview mesh from IK Rig asset
	return IKRig->GetPreviewMesh();
}

int32 UIKRetargeterController::AddRetargetOp(const FString InIKRetargetOpType, const bool bAllowDuplicates, const bool bRunInitialSetup) const
{
	UScriptStruct* OpType = FindObject<UScriptStruct>(nullptr, *InIKRetargetOpType);
	if (!OpType)
	{
		UE_LOG(LogIKRigEditor, Warning, TEXT("Specified retarget op type was not found, %s."), *InIKRetargetOpType);
		return INDEX_NONE;
	}

	return AddRetargetOp(OpType, NAME_None, bAllowDuplicates, bRunInitialSetup);
}

bool UIKRetargeterController::RemoveRetargetOp(const int32 OpIndex) const
{
	check(Asset)
	
	if (!Asset->RetargetOps.IsValidIndex(OpIndex))
	{
		UE_LOG(LogIKRigEditor, Warning, TEXT("Retarget Op not removed. Invalid index, %d."), OpIndex);
		return false;
	}

	FScopedTransaction Transaction(LOCTEXT("RemoveRetargetOp_Label", "Remove Retarget Op"));
	FScopedReinitializeIKRetargeter Reinitialize(this);
	Asset->Modify();

	TArray<int32> IndicesToRemove = GetChildOpIndices(OpIndex);
	IndicesToRemove.Add(OpIndex);
	Algo::Reverse(IndicesToRemove); // high to low (children are always before parent)
	for (const int32 OpToRemove : IndicesToRemove)
	{
		Asset->RetargetOps.RemoveAt(OpToRemove);
	}
	
	return true;
}

bool UIKRetargeterController::RemoveAllOps() const
{
	check(Asset)
	if (Asset->RetargetOps.IsEmpty())
	{
		return false;
	}

	FScopedTransaction Transaction(LOCTEXT("RemoveAllRetargetOps_Label", "Remove All Retarget Ops"));
	FScopedReinitializeIKRetargeter Reinitialize(this);
	Asset->Modify();
	Asset->RetargetOps.Empty();
	return true;
}

FName UIKRetargeterController::SetOpName(const FName InName, const int32 InOpIndex) const
{
	FIKRetargetOpBase* Op = GetOpAtIndex(InOpIndex);
	if (!Op)
	{
		return NAME_None;
	}
	
	FScopedTransaction Transaction(LOCTEXT("SetOpName_Label", "Rename Retarget Op"));
	FScopedReinitializeIKRetargeter Reinitialize(this);
	Asset->Modify();

	const FName OldOpName = GetOpName(InOpIndex);
	FName UniqueName = GetUniqueOpName(InName, InOpIndex);
	Op->SetName(UniqueName);
	
	// update any children pointing at the old name
	if (OldOpName != NAME_None)
	{
		for (FInstancedStruct& OpStruct : Asset->RetargetOps)
		{
			FIKRetargetOpBase& OtherOp = OpStruct.GetMutable<FIKRetargetOpBase>();
			if (OtherOp.GetParentOpName() == OldOpName)
			{
				OtherOp.SetParentOpName(UniqueName);
			}
		}
	}
	
	return UniqueName;
}

FName UIKRetargeterController::GetOpName(const int32 InOpIndex) const
{
	const FIKRetargetOpBase* Op = GetOpAtIndex(InOpIndex);
	if (!Op)
	{
		return NAME_None;
	}
	
	return Op->GetName();
}

bool UIKRetargeterController::SetParentOpByName(
	const FName InChildOpName,
	const FName InParentOpName) const
{
	FIKRetargetOpBase* ChildOp = GetRetargetOpByName(InChildOpName);
	if (!ChildOp)
	{
		return false; // child not found
	}

	FIKRetargetOpBase* ParentOp = GetRetargetOpByName(InParentOpName);
	if (!ParentOp)
	{
		return false; // parent not found
	}

	if (ChildOp->GetParentOpType() != ParentOp->GetType())
	{
		return false; // wrong type of parent
	}

	FScopedTransaction Transaction(LOCTEXT("SetOpParent_Label", "Set Op Parent"));
	FScopedReinitializeIKRetargeter Reinitialize(this);
	Asset->Modify();
	
	ChildOp->SetParentOpName(InParentOpName);
	
	Asset->CleanOpStack();
	
	return true;
}

FName UIKRetargeterController::GetParentOpByName(const FName InOpName) const
{
	FIKRetargetOpBase* Op = GetRetargetOpByName(InOpName);
	if (!Op)
	{
		return NAME_None; // child not found
	}
	
	return Op->GetParentOpName();
}

int32 UIKRetargeterController::GetIndexOfOpByName(const FName InOpName) const
{
	return Asset->RetargetOps.IndexOfByPredicate([&](const FInstancedStruct& InOpStruct)
	{
		const FIKRetargetOpBase* Op = InOpStruct.GetPtr<FIKRetargetOpBase>();
		return Op->GetName().IsEqual(InOpName, ENameCase::IgnoreCase); 
	});
}

void UIKRetargeterController::AddDefaultOps(const bool bRunInitialSetup) const
{
	FScopedTransaction Transaction(LOCTEXT("AddDefaultOps_Label", "Add Default Ops"));
	FScopedReinitializeIKRetargeter Reinitialize(this);
	Asset->Modify();

	// add set of default ops for basic retargeting
	constexpr bool bAllowDuplicateOps = false;
	AddRetargetOp(FIKRetargetPelvisMotionOp::StaticStruct(), NAME_None, bAllowDuplicateOps, bRunInitialSetup);
	AddRetargetOp(FIKRetargetFKChainsOp::StaticStruct(), NAME_None,bAllowDuplicateOps, bRunInitialSetup);
	AddRetargetOp(FIKRetargetIKChainsOp::StaticStruct(), NAME_None,bAllowDuplicateOps, bRunInitialSetup);
	AddRetargetOp(FIKRetargetRunIKRigOp::StaticStruct(), NAME_None,bAllowDuplicateOps, bRunInitialSetup);
	AddRetargetOp(FIKRetargetRootMotionOp::StaticStruct(), NAME_None,bAllowDuplicateOps, bRunInitialSetup);
}

void UIKRetargeterController::RunOpInitialSetup(const int32 InOpIndex) const
{
	FIKRetargetOpBase* Op = GetOpAtIndex(InOpIndex);
	if (!Op)
	{
		UE_LOG(LogIKRigEditor, Warning, TEXT("Retarget Op initial setup skipped. Invalid index, %d."), InOpIndex);
		return;
	}
	
	FScopedTransaction Transaction(LOCTEXT("RunOpInitialSetup_Label", "Run Op Initial Setup"));
	FScopedReinitializeIKRetargeter Reinitialize(this);
	Asset->Modify();
	Op->RunInitialSetup(GetAsset());
}

FIKRetargetOpBase* UIKRetargeterController::GetOpAtIndex(const int32 InOpIndex) const
{
	check(Asset)

	if (Asset->RetargetOps.IsValidIndex(InOpIndex))
	{
		return Asset->RetargetOps[InOpIndex].GetMutablePtr<FIKRetargetOpBase>();
	}
	
	return nullptr;
}

FIKRetargetOpBase* UIKRetargeterController::GetRetargetOpByName(const FName InOpName) const
{
	return GetOpAtIndex(GetIndexOfOpByName(InOpName));
}

TArray<int32> UIKRetargeterController::GetChildOpIndices(const int32 InOpIndex) const
{
	check(Asset)
	
	if (!Asset->RetargetOps.IsValidIndex(InOpIndex))
	{
		return TArray<int32>{};
	}

	const FName InOpName = GetOpName(InOpIndex);

	TArray<int32> ChildrenOpIndices;
	for (int32 OtherOpIndex = 0; OtherOpIndex < Asset->RetargetOps.Num(); OtherOpIndex++)
	{
		const FIKRetargetOpBase* OtherOp = Asset->RetargetOps[OtherOpIndex].GetPtr<FIKRetargetOpBase>();
		if (OtherOp->GetParentOpName() == InOpName)
		{
			ChildrenOpIndices.Add(OtherOpIndex);
		}
	}
	
	return MoveTemp(ChildrenOpIndices);
}

bool UIKRetargeterController::GetCanOpHaveChildren(const int32 InOpIndex) const
{
	if (FIKRetargetOpBase* Op = GetOpAtIndex(InOpIndex))
	{
		return Op->CanHaveChildOps();
	}
	return false;
}

int32 UIKRetargeterController::GetParentOpIndex(const int32 InOpIndex) const
{
	check(Asset)

	if (FIKRetargetOpBase* Op = GetOpAtIndex(InOpIndex))
	{
		return GetIndexOfOpByName(Op->GetParentOpName());
	}
	
	return INDEX_NONE;	
}

FName UIKRetargeterController::GetUniqueOpName(const FName InNameToMakeUnique, int32 InOpIndexToIgnore) const
{
	// check if any other op using name
	auto OpNameInUse = [this, InOpIndexToIgnore](const FName InOpNameToCheck)
	{
		for (int32 OpIndex=0; OpIndex<Asset->RetargetOps.Num(); ++OpIndex)
		{
			if (OpIndex == InOpIndexToIgnore)
			{
				continue;
			}
		
			const FIKRetargetOpBase* Op = Asset->RetargetOps[OpIndex].GetPtr<FIKRetargetOpBase>();
			if (Op->GetName() == InOpNameToCheck)
			{
				return true;
			}
		}
		return false;
	};

	if (!OpNameInUse(InNameToMakeUnique))
	{
		return InNameToMakeUnique;
	}
	
	// keep concatenating an incremented integer suffix until name is unique
	int32 Number = InNameToMakeUnique.GetNumber() + 1;
	while(OpNameInUse(FName(InNameToMakeUnique, Number)))
	{
		Number++;
	}

	return FName(InNameToMakeUnique, Number);
}

int32 UIKRetargeterController::GetIndexOfRetargetOp(FIKRetargetOpBase* RetargetOp) const
{
	check(Asset)

	if (!RetargetOp)
	{
		return INDEX_NONE;
	}
	
	for (int32 OpIndex=0; OpIndex<Asset->RetargetOps.Num(); ++OpIndex)
	{
		const FIKRetargetOpBase* Op = Asset->RetargetOps[OpIndex].GetPtr<FIKRetargetOpBase>();
		if (Op == RetargetOp)
		{
			return OpIndex;
		}
	}
	
	return INDEX_NONE;
}

FInstancedStruct* UIKRetargeterController::GetRetargetOpStructAtIndex(int32 Index) const
{
	check(Asset);
	if (Asset->RetargetOps.IsValidIndex(Index))
	{
		return &Asset->RetargetOps[Index];
	}
	
	return nullptr;
}

int32 UIKRetargeterController::GetNumRetargetOps() const
{
	check(Asset)
	return Asset->RetargetOps.Num();
}

bool UIKRetargeterController::MoveRetargetOpInStack(int32 OpToMoveIndex, int32 TargetIndex) const
{
	// ensure target is within range
	TargetIndex = FMath::Clamp(TargetIndex, 0, Asset->RetargetOps.Num() - 1);
	
	if (!Asset->RetargetOps.IsValidIndex(OpToMoveIndex))
	{
		UE_LOG(LogIKRigEditor, Warning, TEXT("Retarget Op not moved. Invalid source index, %d."), OpToMoveIndex);
		return false;
	}

	if (!Asset->RetargetOps.IsValidIndex(TargetIndex))
	{
		UE_LOG(LogIKRigEditor, Warning, TEXT("Retarget Op not moved. Invalid target index, %d."), TargetIndex);
		return false;
	}

	if (OpToMoveIndex == TargetIndex)
	{
		UE_LOG(LogIKRigEditor, Warning, TEXT("Retarget Op not moved. Source and target index cannot be the same."));
		return false;
	}

	FScopedTransaction Transaction(LOCTEXT("ReorderRetargetOps_Label", "Reorder Retarget Ops"));
	FScopedReinitializeIKRetargeter Reinitialize(this);
	Asset->Modify();

	// extract the element to move
	FInstancedStruct MovedOp = MoveTemp(Asset->RetargetOps[OpToMoveIndex]);
	// Remove the element without shrinking the array
	Asset->RetargetOps.RemoveAt(OpToMoveIndex, 1, EAllowShrinking::No);
	// Insert at the corrected TargetIndex
	Asset->RetargetOps.Insert(MoveTemp(MovedOp), TargetIndex);

	// enforce ordering constraints
	Asset->CleanOpStack();
	
	return true;
}

bool UIKRetargeterController::SetRetargetOpEnabled(int32 RetargetOpIndex, bool bIsEnabled) const
{
	if (!Asset->RetargetOps.IsValidIndex(RetargetOpIndex))
	{
		UE_LOG(LogIKRigEditor, Warning, TEXT("Retarget op not found. Invalid index, %d."), RetargetOpIndex);
		return false;
	}
	
	FScopedTransaction Transaction(LOCTEXT("SetRetargetOpEnabled_Label", "Enable/Disable Op"));
	FScopedReinitializeIKRetargeter Reinitialize(this);
	Asset->Modify();
	GetOpAtIndex(RetargetOpIndex)->SetEnabled(bIsEnabled);
	return true;
}

bool UIKRetargeterController::GetRetargetOpEnabled(int32 RetargetOpIndex) const
{
	if (!Asset->RetargetOps.IsValidIndex(RetargetOpIndex))
	{
		UE_LOG(LogIKRigEditor, Warning, TEXT("Invalid retarget op index, %d."), RetargetOpIndex);
		return false;
	}

	return GetOpAtIndex(RetargetOpIndex)->IsEnabled();
}

UIKRetargetOpControllerBase* UIKRetargeterController::GetOpController(int32 OpIndex)
{
	if (FIKRetargetOpBase* OpAtIndex = GetOpAtIndex(OpIndex))
	{
		return OpAtIndex->GetController(this);
	}
	return nullptr;
}

void UIKRetargeterController::ResetChainSettingsInAllOps(const FName InTargetChainName) const
{
	FScopedTransaction Transaction(LOCTEXT("ResetChainSettings_Label", "Reset Settings for Chain"));
	FScopedReinitializeIKRetargeter Reinitialize(this);
	Asset->Modify();
	for (int32 OpIndex=0; OpIndex<Asset->RetargetOps.Num(); ++OpIndex)
	{
		FIKRetargetOpBase& Op = Asset->RetargetOps[OpIndex].GetMutable<FIKRetargetOpBase>();
		Op.SetChainSettingsToDefault(InTargetChainName);
	}
}

const FRetargetChainMapping& UIKRetargeterController::GetChainMapping() const
{
	return Asset->GetChainMapping();
}

bool UIKRetargeterController::ChainHasNonDefaultSettings(const FName InTargetChainName) const
{
	for (int32 OpIndex=0; OpIndex<Asset->RetargetOps.Num(); ++OpIndex)
	{
		FIKRetargetOpBase& Op = Asset->RetargetOps[OpIndex].GetMutable<FIKRetargetOpBase>();
		if (!Op.AreChainSettingsAtDefault(InTargetChainName))
		{
			return true;
		}
	}
	return false;
}

int32 UIKRetargeterController::AddRetargetOp(
	const UScriptStruct* InRetargetOpType,
	const FName InParentOpName,
	const bool bAllowDuplicates,
	const bool bRunInitialSetup) const
{
	check(Asset)

	if (!InRetargetOpType)
	{
		UE_LOG(LogIKRigEditor, Warning, TEXT("Could not add retarget operation. No type specified."));
		return INDEX_NONE;
	}

	if (!InRetargetOpType->IsChildOf(FIKRetargetOpBase::StaticStruct()))
	{
		UE_LOG(LogIKRigEditor, Warning, TEXT("Could not add retarget operations. Invalid op-type specified. Must be child of FIKRetargetOpBase."));
		return INDEX_NONE;
	}

	// optionally avoid duplicate ops of the same type
	if (!bAllowDuplicates)
	{
		for (int32 OpIndex=0; OpIndex<Asset->RetargetOps.Num(); ++OpIndex)
		{
			const FInstancedStruct& Op = Asset->RetargetOps[OpIndex];
			if (Op.GetScriptStruct() == InRetargetOpType)
			{
				return OpIndex;
			}
		}
	}

	FScopedTransaction Transaction(LOCTEXT("AddRetargetOp_Label", "Add Retarget Op"));
	FScopedReinitializeIKRetargeter Reinitialize(this);
	Asset->Modify();

	// add the op
	int32 NewOpIndex = Asset->RetargetOps.Emplace(InRetargetOpType);

	// give a unique default name
	FIKRetargetOpBase* NewOp = GetOpAtIndex(NewOpIndex);
	const FName NewOpName = GetUniqueOpName(NewOp->GetDefaultName(), NewOpIndex);
	NewOp->SetName(NewOpName);

	// assign to parent
	NewOp->SetParentOpName(InParentOpName);

	// enforce correct execution order
	Asset->CleanOpStack();

	// optionally run the initial setup
	if (bRunInitialSetup)
	{
		NewOp->RunInitialSetup(GetAsset());
	}

	// in the unlikely event that cleaning the op stack reshuffled the indices, get the index again
	NewOpIndex = GetIndexOfOpByName(NewOpName);
	
	return NewOpIndex;
}

bool UIKRetargeterController::GetAskedToFixRootHeightForMesh(USkeletalMesh* Mesh) const
{
	return GetAsset()->MeshesAskedToFixRootHeightFor.Contains(Mesh);
}

void UIKRetargeterController::SetAskedToFixRootHeightForMesh(USkeletalMesh* Mesh, bool InAsked) const
{
	FScopeLock Lock(&ControllerLock);
	if (InAsked)
	{
		GetAsset()->MeshesAskedToFixRootHeightFor.Add(Mesh);
	}
	else
	{
		GetAsset()->MeshesAskedToFixRootHeightFor.Remove(Mesh);
	}
}

FName UIKRetargeterController::GetRetargetRootBone(const ERetargetSourceOrTarget SourceOrTarget) const
{
	FScopeLock Lock(&ControllerLock);
	const UIKRigDefinition* IKRig = GetIKRig(SourceOrTarget);
	return IKRig ? IKRig->GetRetargetRoot() : FName("None");
}

void UIKRetargeterController::CleanPoseList(const ERetargetSourceOrTarget SourceOrTarget) const
{
	const UIKRigDefinition* IKRig = GetIKRig(SourceOrTarget);
	if (!IKRig)
	{
		return;
	}
	
	// remove all bone offsets that are no longer part of the skeleton
	const TArray<FName> AllowedBoneNames = IKRig->GetSkeleton().BoneNames;
	TMap<FName, FIKRetargetPose>& RetargetPoses = GetRetargetPoses(SourceOrTarget);
	for (TTuple<FName, FIKRetargetPose>& Pose : RetargetPoses)
	{
		// find bone offsets no longer in target skeleton
		TArray<FName> BonesToRemove;
		for (TTuple<FName, FQuat>& BoneOffset : Pose.Value.BoneRotationOffsets)
		{
			if (!AllowedBoneNames.Contains(BoneOffset.Key))
			{
				BonesToRemove.Add(BoneOffset.Key);
			}
		}
		
		// remove bone offsets
		for (const FName& BoneToRemove : BonesToRemove)
		{
			Pose.Value.BoneRotationOffsets.Remove(BoneToRemove);
		}

		// sort the pose offset from leaf to root
		Pose.Value.SortHierarchically(IKRig->GetSkeleton());
	}
}

UIKRigStructViewer* UIKRetargeterController::GetStructViewer()
{
	StructViewer->Reset();
	return StructViewer;
}

void UIKRetargeterController::AutoMapChains(const EAutoMapChainType AutoMapType, const bool bForceRemap) const
{
	auto GetChainNames = [this](const ERetargetSourceOrTarget SourceOrTarget, TArray<FName>& OutNames)
	{
		if (const UIKRigDefinition* IKRig = GetIKRig(SourceOrTarget))
		{
			const TArray<FBoneChain>& Chains = IKRig->GetRetargetChains();
			for (const FBoneChain& Chain : Chains)
			{
				OutNames.Add(Chain.ChainName);
			}
		}
	};
	
	FScopeLock Lock(&ControllerLock);
	FScopedTransaction Transaction(LOCTEXT("AutoMapRetargetChains", "Auto-Map Retarget Chains"));
	FScopedReinitializeIKRetargeter Reinitialize(this);
	Asset->Modify();

	// get the chain mapping from the asset
	FRetargetChainMapping& ChainMapping = Asset->GetChainMapping();

	// clean the chain map
	const UIKRigDefinition* SourceIKRig = GetIKRig(ERetargetSourceOrTarget::Source);
	const UIKRigDefinition* TargetIKRig = GetIKRig(ERetargetSourceOrTarget::Target);
	ChainMapping.CleanMapping(SourceIKRig, TargetIKRig);

	// get names of all the potential chains we could map to on the source
	TArray<FName> SourceChainNames;
	GetChainNames(ERetargetSourceOrTarget::Source, SourceChainNames);

	// iterate over all the chain pairs and find matching source chain
	TArray<FRetargetChainPair>& ChainPairs = Asset->GetChainMapping().GetChainPairs();
	for (FRetargetChainPair& ChainPair : ChainPairs)
	{
		const bool bIsMappedAlready = ChainPair.SourceChainName != NAME_None;
		if (bIsMappedAlready && !bForceRemap)
		{
			continue; // already set by user
		}

		// find a source chain to map to
		int32 SourceChainIndexToMapTo = -1;

		switch (AutoMapType)
		{
		case EAutoMapChainType::Fuzzy:
			{
				// auto-map chains using a fuzzy string comparison
				FString TargetNameLowerCase = ChainPair.TargetChainName.ToString().ToLower();
				float HighestScore = 0.2f;
				for (int32 ChainIndex=0; ChainIndex<SourceChainNames.Num(); ++ChainIndex)
				{
					FString SourceNameLowerCase = SourceChainNames[ChainIndex].ToString().ToLower();
					float WorstCase = static_cast<float>(TargetNameLowerCase.Len() + SourceNameLowerCase.Len());
					WorstCase = WorstCase < 1.0f ? 1.0f : WorstCase;
					const float Score = 1.0f - (static_cast<float>(Algo::LevenshteinDistance(TargetNameLowerCase, SourceNameLowerCase)) / WorstCase);
					if (Score > HighestScore)
					{
						HighestScore = Score;
						SourceChainIndexToMapTo = ChainIndex;
					}
				}
				break;
			}
		case EAutoMapChainType::Exact:
			{
				// if no exact match is found, then set to None
				ChainPair.SourceChainName = NAME_None;
				
				// auto-map chains with EXACT same name
				for (int32 ChainIndex=0; ChainIndex<SourceChainNames.Num(); ++ChainIndex)
				{
					if (SourceChainNames[ChainIndex] == ChainPair.TargetChainName)
					{
						SourceChainIndexToMapTo = ChainIndex;
						break;
					}
				}
				break;
			}
		case EAutoMapChainType::Clear:
			{
				ChainPair.SourceChainName = NAME_None;
				break;
			}
		default:
			checkNoEntry();
		}

		// apply source if any decent matches were found
		if (SourceChainNames.IsValidIndex(SourceChainIndexToMapTo))
		{
			ChainPair.SourceChainName = SourceChainNames[SourceChainIndexToMapTo];
		}
	}

	// sort asset mapping again
	ChainMapping.SortMapping(TargetIKRig);
}

void UIKRetargeterController::HandleRetargetChainAdded(UIKRigDefinition* IKRig) const
{
	const bool bIsTargetRig = IKRig == Asset->GetIKRig(ERetargetSourceOrTarget::Target);
	if (!bIsTargetRig)
	{
		// if a source chain is added, it will simply be available as a new option, no need to reinitialize until it's used
		return;
	}

	FScopedReinitializeIKRetargeter Reinitialize(this);
	
	// clean the chain map (this will add the new chain automatically)
	const UIKRigDefinition* SourceIKRig = GetIKRig(ERetargetSourceOrTarget::Source);
	const UIKRigDefinition* TargetIKRig = GetIKRig(ERetargetSourceOrTarget::Target);
	Asset->GetChainMapping().CleanMapping(SourceIKRig, TargetIKRig);
}

void UIKRetargeterController::HandleRetargetChainRenamed(UIKRigDefinition* IKRig, FName OldChainName, FName NewChainName) const
{
	const bool bIsSourceRig = IKRig == Asset->GetIKRig(ERetargetSourceOrTarget::Source);
	const bool bIsTargetRig = IKRig == Asset->GetIKRig(ERetargetSourceOrTarget::Target);
	if (!ensure(bIsSourceRig || bIsTargetRig))
	{
		return;
	}
	
	FRetargetChainMapping& ChainMapping = Asset->GetChainMapping();
	for (FRetargetChainPair& ChainPair : ChainMapping.GetChainPairs())
	{
		FName& ChainNameToUpdate = bIsSourceRig ? ChainPair.SourceChainName : ChainPair.TargetChainName;
		if (ChainNameToUpdate == OldChainName)
		{
			FScopedTransaction Transaction(LOCTEXT("RetargetChainRenamed_Label", "Retarget Chain Renamed"));
			FScopedReinitializeIKRetargeter Reinitialize(this);
			Asset->Modify();
			ChainNameToUpdate = NewChainName;
			return;
		}
	}
}

void UIKRetargeterController::HandleRetargetChainRemoved(UIKRigDefinition* IKRig, const FName& InChainRemoved) const
{
	const bool bIsSourceRig = IKRig == Asset->GetIKRig(ERetargetSourceOrTarget::Source);
	const bool bIsTargetRig = IKRig == Asset->GetIKRig(ERetargetSourceOrTarget::Target);
	if (!ensure(bIsSourceRig || bIsTargetRig))
	{
		return;
	}
	
	FScopedTransaction Transaction(LOCTEXT("RetargetChainRemoved_Label", "Retarget Chain Removed"));
	FScopedReinitializeIKRetargeter Reinitialize(this);
	Asset->Modify();

	FRetargetChainMapping& ChainMapping = Asset->GetChainMapping();
	TArray<FRetargetChainPair>& ChainPairs = ChainMapping.GetChainPairs();
	
	// set source chain name to NONE if it has been deleted 
	if (bIsSourceRig)
	{
		for (FRetargetChainPair& ChainPair : ChainPairs)
		{
			if (ChainPair.SourceChainName == InChainRemoved)
			{
				ChainPair.SourceChainName = NAME_None;
				return;
			}
		}
		return;
	}
	
	// remove target mapping if the target chain has been removed
	const int32 ChainIndex = ChainPairs.IndexOfByPredicate([&InChainRemoved](const FRetargetChainPair& ChainPair)
	{
		return ChainPair.TargetChainName == InChainRemoved;
	});
	
	if (ChainIndex != INDEX_NONE)
	{
		ChainPairs.RemoveAt(ChainIndex);
	}
}

bool UIKRetargeterController::SetSourceChain(FName SourceChainName, FName TargetChainName) const
{
	FScopeLock Lock(&ControllerLock);
	FRetargetChainMapping& ChainMap = Asset->GetChainMapping();
	if (!ChainMap.HasChain(TargetChainName, ERetargetSourceOrTarget::Target))
	{
		UE_LOG(LogIKRigEditor, Warning, TEXT("Could not map target chain. Target chain not found, %s."), *TargetChainName.ToString());
		return false;
	}
	
	FScopedTransaction Transaction(LOCTEXT("SetRetargetChainSource", "Set Retarget Chain Source"));
	FScopedReinitializeIKRetargeter Reinitialize(this);
	Asset->Modify();
	ChainMap.SetChainMapping(TargetChainName, SourceChainName);
	return true;
}

FName UIKRetargeterController::GetSourceChain(const FName& TargetChainName) const
{
	FRetargetChainMapping& ChainMap = Asset->GetChainMapping();
	if (!ChainMap.HasChain(TargetChainName, ERetargetSourceOrTarget::Target))
	{
		UE_LOG(LogIKRigEditor, Warning, TEXT("Could not get source chain. Target chain not found, %s."), *TargetChainName.ToString());
		return NAME_None;
	}
	
	return ChainMap.GetChainMappedTo(TargetChainName, ERetargetSourceOrTarget::Target);
}

bool UIKRetargeterController::IsChainGoalConnectedToASolver(const FName& GoalName) const
{
	const UIKRigDefinition* TargetIKRig = GetIKRig(ERetargetSourceOrTarget::Target);
	if (!TargetIKRig)
	{
		return false;
	}

	const UIKRigController* RigController = UIKRigController::GetController(TargetIKRig);
	return RigController->IsGoalConnectedToAnySolver(GoalName);
}

FName UIKRetargeterController::CreateRetargetPose(const FName& NewPoseName, const ERetargetSourceOrTarget SourceOrTarget) const
{
	FScopeLock Lock(&ControllerLock);
	FScopedTransaction Transaction(LOCTEXT("CreateRetargetPose", "Create Retarget Pose"));
	FScopedReinitializeIKRetargeter Reinitialize(this);
	Asset->Modify();

	// create a new pose with a unique name 
	const FName UniqueNewPoseName = MakePoseNameUnique(NewPoseName.ToString(), SourceOrTarget);
	GetRetargetPoses(SourceOrTarget).Add(UniqueNewPoseName);

	// set new pose as the current pose
	FName& CurrentRetargetPoseName = SourceOrTarget == ERetargetSourceOrTarget::Source ? Asset->CurrentSourceRetargetPose : Asset->CurrentTargetRetargetPose;
	CurrentRetargetPoseName = UniqueNewPoseName;

	return UniqueNewPoseName;
}

bool UIKRetargeterController::RemoveRetargetPose(const FName& PoseToRemove, const ERetargetSourceOrTarget SourceOrTarget) const
{
	if (PoseToRemove == Asset->GetDefaultPoseName())
	{
		return false; // cannot remove default pose
	}

	TMap<FName, FIKRetargetPose>& Poses = GetRetargetPoses(SourceOrTarget);
	if (!Poses.Contains(PoseToRemove))
	{
		return false; // cannot remove pose that doesn't exist
	}

	FScopeLock Lock(&ControllerLock);
	FScopedTransaction Transaction(LOCTEXT("RemoveRetargetPose", "Remove Retarget Pose"));
	FScopedReinitializeIKRetargeter Reinitialize(this);
	Asset->Modify();

	Poses.Remove(PoseToRemove);

	// did we remove the currently used pose?
	if (GetCurrentRetargetPoseName(SourceOrTarget) == PoseToRemove)
	{
		SetCurrentRetargetPose(UIKRetargeter::GetDefaultPoseName(), SourceOrTarget);
	}
	
	return true;
}

FName UIKRetargeterController::DuplicateRetargetPose( const FName PoseToDuplicate, const FName NewPoseName, const ERetargetSourceOrTarget SourceOrTarget) const
{
	TMap<FName, FIKRetargetPose>& Poses = GetRetargetPoses(SourceOrTarget);
	if (!Poses.Contains(PoseToDuplicate))
	{
		UE_LOG(LogIKRigEditor, Warning, TEXT("Trying to duplicate pose that does not exist, %s."), *PoseToDuplicate.ToString());
		return NAME_None; // cannot duplicate pose that doesn't exist
	}

	FScopeLock Lock(&ControllerLock);
	FScopedTransaction Transaction(LOCTEXT("DuplicateRetargetPose", "Duplicate Retarget Pose"));
	FScopedReinitializeIKRetargeter Reinitialize(this);
	Asset->Modify();

	// create a new pose with a unique name
	const FName UniqueNewPoseName = MakePoseNameUnique(NewPoseName.ToString(), SourceOrTarget);
	FIKRetargetPose& NewPose = Poses.Add(UniqueNewPoseName);
	// duplicate the pose data
	NewPose.RootTranslationOffset = Poses[PoseToDuplicate].RootTranslationOffset;
	NewPose.BoneRotationOffsets = Poses[PoseToDuplicate].BoneRotationOffsets;

	// set duplicate to be the current pose
	FName& CurrentRetargetPoseName = SourceOrTarget == ERetargetSourceOrTarget::Source ? Asset->CurrentSourceRetargetPose : Asset->CurrentTargetRetargetPose;
	CurrentRetargetPoseName = UniqueNewPoseName;
	return UniqueNewPoseName;
}

bool UIKRetargeterController::RenameRetargetPose(const FName OldPoseName, const FName NewPoseName, const ERetargetSourceOrTarget SourceOrTarget) const
{
	FScopeLock Lock(&ControllerLock);
	
	// does the old pose exist?
	if (!GetRetargetPoses(SourceOrTarget).Contains(OldPoseName))
	{
		UE_LOG(LogIKRigEditor, Warning, TEXT("Trying to rename pose that does not exist, %s."), *OldPoseName.ToString());
		return false;
	}

	// do not allow renaming the default pose (this is disallowed from the UI, but must be done here as well for API usage)
	if (OldPoseName == UIKRetargeter::GetDefaultPoseName())
	{
		UE_LOG(LogIKRigEditor, Warning, TEXT("Trying to rename the default pose. This is not allowed."));
    	return false;
	}

	// check if we're renaming the current pose
	const bool bWasCurrentPose = GetCurrentRetargetPoseName(SourceOrTarget) == OldPoseName;
	
	FScopedTransaction Transaction(LOCTEXT("RenameRetargetPose", "Rename Retarget Pose"));
	FScopedReinitializeIKRetargeter Reinitialize(this);
	Asset->Modify();

	// make sure new name is unique
	const FName UniqueNewPoseName = MakePoseNameUnique(NewPoseName.ToString(), SourceOrTarget);

	// replace key in the map
	TMap<FName, FIKRetargetPose>& Poses = GetRetargetPoses(SourceOrTarget);
	const FIKRetargetPose OldPoseData = Poses[OldPoseName];
	Poses.Remove(OldPoseName);
	Poses.Shrink();
	Poses.Add(UniqueNewPoseName, OldPoseData);

	// make this the current retarget pose, iff the old one was
	if (bWasCurrentPose)
	{
		SetCurrentRetargetPose(UniqueNewPoseName, SourceOrTarget);
	}
	return true;
}

void UIKRetargeterController::ResetRetargetPose(
	const FName& PoseToReset,
	const TArray<FName>& BonesToReset,
	const ERetargetSourceOrTarget SourceOrTarget) const
{
	FScopeLock Lock(&ControllerLock);
	
	TMap<FName, FIKRetargetPose>& Poses = GetRetargetPoses(SourceOrTarget);
	if (!Poses.Contains(PoseToReset))
	{
		return; // cannot reset pose that doesn't exist
	}
	
	FIKRetargetPose& PoseToEdit = Poses[PoseToReset];

	FScopedReinitializeIKRetargeter Reinitialize(this);
	
	if (BonesToReset.IsEmpty())
	{
		FScopedTransaction Transaction(LOCTEXT("ResetRetargetPose", "Reset Retarget Pose"));
		Asset->Modify();

		PoseToEdit.BoneRotationOffsets.Reset();
		PoseToEdit.RootTranslationOffset = FVector::ZeroVector;
	}
	else
	{
		FScopedTransaction Transaction(LOCTEXT("ResetRetargetBonePose", "Reset Bone Pose"));
		Asset->Modify();
		
		const FName RootBoneName = GetRetargetRootBone(SourceOrTarget);
		for (const FName& BoneToReset : BonesToReset)
		{
			if (PoseToEdit.BoneRotationOffsets.Contains(BoneToReset))
			{
				PoseToEdit.BoneRotationOffsets.Remove(BoneToReset);
			}

			if (BoneToReset == RootBoneName)
			{
				PoseToEdit.RootTranslationOffset = FVector::ZeroVector;	
			}
		}
	}
}

FName UIKRetargeterController::GetCurrentRetargetPoseName(const ERetargetSourceOrTarget SourceOrTarget) const
{
	FScopeLock Lock(&ControllerLock);
	return SourceOrTarget == ERetargetSourceOrTarget::Source ? GetAsset()->CurrentSourceRetargetPose : GetAsset()->CurrentTargetRetargetPose;
}

bool UIKRetargeterController::SetCurrentRetargetPose(FName NewCurrentPose, const ERetargetSourceOrTarget SourceOrTarget) const
{
	FScopeLock Lock(&ControllerLock);
	
	const TMap<FName, FIKRetargetPose>& Poses = GetRetargetPoses(SourceOrTarget);
	if (!Poses.Contains(NewCurrentPose))
	{
		UE_LOG(LogIKRigEditor, Warning, TEXT("Trying to set current pose to a pose that does not exist, %s."), *NewCurrentPose.ToString());
		return false;
	}
	
	FScopedTransaction Transaction(LOCTEXT("SetCurrentPose", "Set Current Pose"));
	FScopedReinitializeIKRetargeter Reinitialize(this);
	Asset->Modify();
	FName& CurrentPose = SourceOrTarget == ERetargetSourceOrTarget::Source ? Asset->CurrentSourceRetargetPose : Asset->CurrentTargetRetargetPose;
	CurrentPose = NewCurrentPose;
	return true;
}

TMap<FName, FIKRetargetPose>& UIKRetargeterController::GetRetargetPoses(const ERetargetSourceOrTarget SourceOrTarget) const
{
	FScopeLock Lock(&ControllerLock);
	return SourceOrTarget == ERetargetSourceOrTarget::Source ? GetAsset()->SourceRetargetPoses : GetAsset()->TargetRetargetPoses;
}

FIKRetargetPose& UIKRetargeterController::GetCurrentRetargetPose(const ERetargetSourceOrTarget SourceOrTarget) const
{
	FScopeLock Lock(&ControllerLock);
	return GetRetargetPoses(SourceOrTarget)[GetCurrentRetargetPoseName(SourceOrTarget)];
}

void UIKRetargeterController::SetRotationOffsetForRetargetPoseBone(
	const FName& BoneName,
	const FQuat& RotationOffset,
	const ERetargetSourceOrTarget SourceOrTarget) const
{
	FScopeLock Lock(&ControllerLock);
	FIKRetargetPose& Pose = GetCurrentRetargetPose(SourceOrTarget);
	Pose.SetDeltaRotationForBone(BoneName, RotationOffset);
	const UIKRigDefinition* IKRig = GetAsset()->GetIKRig(SourceOrTarget);
	Pose.SortHierarchically(IKRig->GetSkeleton());
}

FQuat UIKRetargeterController::GetRotationOffsetForRetargetPoseBone(
	const FName& BoneName,
	const ERetargetSourceOrTarget SourceOrTarget) const
{
	FScopeLock Lock(&ControllerLock);
	
	TMap<FName, FQuat>& BoneOffsets = GetCurrentRetargetPose(SourceOrTarget).BoneRotationOffsets;
	if (!BoneOffsets.Contains(BoneName))
	{
		return FQuat::Identity;
	}
	
	return BoneOffsets[BoneName];
}

void UIKRetargeterController::SetRootOffsetInRetargetPose(
	const FVector& TranslationOffset,
	const ERetargetSourceOrTarget SourceOrTarget) const
{
	FScopeLock Lock(&ControllerLock);
	GetCurrentRetargetPose(SourceOrTarget).AddToRootTranslationDelta(TranslationOffset);
}

FVector UIKRetargeterController::GetRootOffsetInRetargetPose(
	const ERetargetSourceOrTarget SourceOrTarget) const
{
	FScopeLock Lock(&ControllerLock);
	return GetCurrentRetargetPose(SourceOrTarget).GetRootTranslationDelta();
}

void UIKRetargeterController::AutoAlignAllBones(ERetargetSourceOrTarget SourceOrTarget, const ERetargetAutoAlignMethod Method) const
{
	// undo transaction
	constexpr bool bShouldTransact = true;
	FScopedTransaction Transaction(LOCTEXT("AutoAlignAllBones", "Auto Align All Bones"), bShouldTransact);
	Asset->Modify();
	
	FScopedReinitializeIKRetargeter Reinitialize(this);

	// first reset the entire retarget pose
	ResetRetargetPose(GetCurrentRetargetPoseName(SourceOrTarget), TArray<FName>(), SourceOrTarget);

	// suppress warnings about bones that cannot be aligned when aligning ALL bones
	constexpr bool bSuppressWarnings = true;
	AutoPoseGenerator.Get()->AlignBones(
		TArray<FName>(), // empty list means "all bones"
		Method,
		SourceOrTarget,
		bSuppressWarnings);
}

void UIKRetargeterController::AutoAlignBones(
	const TArray<FName>& BonesToAlign,
	const ERetargetAutoAlignMethod Method,
	ERetargetSourceOrTarget SourceOrTarget) const
{
	// undo transaction
	constexpr bool bShouldTransact = true;
	FScopedTransaction Transaction(LOCTEXT("AutoAlignBones", "Auto Align Bones"), bShouldTransact);
	Asset->Modify();

	FScopedReinitializeIKRetargeter Reinitialize(this);
	
	// allow warnings about bones that cannot be aligned when bones are explicitly specified by user
	constexpr bool bSuppressWarnings = false;
	AutoPoseGenerator.Get()->AlignBones(
		BonesToAlign,
		Method,
		SourceOrTarget,
		bSuppressWarnings);
}

void UIKRetargeterController::SnapBoneToGround(FName ReferenceBone, ERetargetSourceOrTarget SourceOrTarget)
{
	// undo transaction
	constexpr bool bShouldTransact = true;
	FScopedTransaction Transaction(LOCTEXT("SnapBoneToGround", "Snap Bone to Ground"), bShouldTransact);
	Asset->Modify();

	AutoPoseGenerator.Get()->SnapToGround(ReferenceBone, SourceOrTarget);
}

FName UIKRetargeterController::MakePoseNameUnique(const FString& PoseName, const ERetargetSourceOrTarget SourceOrTarget) const
{
	FString UniqueName = PoseName;
	
	if (UniqueName.IsEmpty())
	{
		UniqueName = Asset->GetDefaultPoseName().ToString();
	}
	
	int32 Suffix = 1;
	const TMap<FName, FIKRetargetPose>& Poses = GetRetargetPoses(SourceOrTarget);
	while (Poses.Contains(FName(UniqueName)))
	{
		UniqueName = PoseName + "_" + FString::FromInt(Suffix);
		++Suffix;
	}
	return FName(UniqueName);
}

//
// BEGIN DEPRECATED API
//
PRAGMA_DISABLE_DEPRECATION_WARNINGS

FTargetRootSettings UIKRetargeterController::GetRootSettings() const
{
	FScopeLock Lock(&ControllerLock);
	return GetAsset()->GetRootSettingsUObject()->Settings;
}

void UIKRetargeterController::SetRootSettings(const FTargetRootSettings& RootSettings) const
{
	FScopeLock Lock(&ControllerLock);
	FScopedTransaction Transaction(LOCTEXT("SetRootSettings_Transaction", "Set Root Settings"));
	FScopedReinitializeIKRetargeter Reinitialize(this);
	GetAsset()->Modify();
	GetAsset()->GetRootSettingsUObject()->Settings = RootSettings;
}

FRetargetGlobalSettings UIKRetargeterController::GetGlobalSettings() const
{
	FScopeLock Lock(&ControllerLock);
	return GetAsset()->GetGlobalSettingsUObject()->Settings;
}

void UIKRetargeterController::SetGlobalSettings(const FRetargetGlobalSettings& GlobalSettings) const
{
	FScopeLock Lock(&ControllerLock);
	FScopedTransaction Transaction(LOCTEXT("SetGlobalSettings_Transaction", "Set Global Settings"));
	FScopedReinitializeIKRetargeter Reinitialize(this);
	GetAsset()->Modify();
	GetAsset()->GetGlobalSettingsUObject()->Settings = GlobalSettings;
}

FTargetChainSettings UIKRetargeterController::GetRetargetChainSettings(const FName& TargetChainName) const
{
	FScopeLock Lock(&ControllerLock);
	
	const URetargetChainSettings* ChainSettings = GetChainSettings(TargetChainName);
	if (!ChainSettings)
	{
		return FTargetChainSettings();
	}

	return ChainSettings->Settings;
}

bool UIKRetargeterController::SetRetargetChainSettings(const FName& TargetChainName, const FTargetChainSettings& Settings) const
{
	FScopeLock Lock(&ControllerLock);

	FScopedTransaction Transaction(LOCTEXT("SetChainSettings_Transaction", "Set Chain Settings"));
	FScopedReinitializeIKRetargeter Reinitialize(this);
	
	if (URetargetChainSettings* ChainSettings = GetChainSettings(TargetChainName))
	{
		ChainSettings->Modify();
		ChainSettings->Settings = Settings;
		return true;
	}

	return false;
}

const TArray<URetargetChainSettings*>& UIKRetargeterController::GetAllChainSettings() const
{
	return Asset->ChainSettings_DEPRECATED;
}

URetargetChainSettings* UIKRetargeterController::GetChainSettings(const FName& TargetChainName) const
{
	for (URetargetChainSettings* ChainMap : Asset->ChainSettings_DEPRECATED)
	{
		if (ChainMap->TargetChain == TargetChainName)
		{
			return ChainMap;
		}
	}

	return nullptr;
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS
//
// END DEPRECATED API
//

#undef LOCTEXT_NAMESPACE

