// Copyright Epic Games, Inc. All Rights Reserved.

#include "MorphTargetEditorTool.h"

#include "ToolBuilderUtil.h"
#include "InteractiveToolManager.h"
#include "ModelingToolTargetUtil.h"
#include "ToolTargetManager.h"
#include "StaticMeshAttributes.h"
#include "Engine/SkeletalMesh.h"
#include "Components/SkeletalMeshComponent.h"
#include "MeshDescriptionToDynamicMesh.h"
#include "DynamicMeshToMeshDescription.h"
#include "TargetInterfaces/PrimitiveComponentBackedTarget.h"

#define LOCTEXT_NAMESPACE "MorphTargetEditorTool"

bool UMorphTargetManagerToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	return UMultiSelectionMeshEditingToolBuilder::CanBuildTool(SceneState) &&
		SceneState.TargetManager->CountSelectedAndTargetableWithPredicate(SceneState, GetTargetRequirements(),
			[](UActorComponent& Component) { return !ToolBuilderUtil::IsVolume(Component); }) >= 1;
}

UMultiSelectionMeshEditingTool* UMorphTargetManagerToolBuilder::CreateNewTool(const FToolBuilderState& SceneState) const
{
	return NewObject<UMorphTargetManagerTool>(SceneState.ToolManager);
}

void UMorphTargetManagerTool::Setup()
{
	UInteractiveTool::Setup();

	if (Targets.Num() != 1)
	{
		return;		
	}

	// Get SkeletalMesh
	UPrimitiveComponent* TargetComponent = UE::ToolTarget::GetTargetComponent(Targets[0]);
	USkeletalMeshComponent* Component = Cast<USkeletalMeshComponent>(TargetComponent);
	USkeletalMesh* SkeletalMesh = Component ? Component->GetSkeletalMeshAsset() : nullptr;
	if (!SkeletalMesh)
	{
		return;
	}

	// setup modifier
	Modifier = NewObject<UMorphTargetModifier>(this);
	Modifier->Init(SkeletalMesh);

	// setup properties
	Properties = NewObject<UMorphTargetManagerProperties>();
	Properties->Initialize(this);
	Properties->RestoreProperties(this);
	AddToolPropertySource(Properties);

	// Update Lists
	Modifier->GetMorphTargetNames(Properties->MorphTargetNames);
}

void UMorphTargetEditorTool::HandleSkeletalMeshModified(const TArray<FName>& BoneNames, const ESkeletalMeshNotifyType InNotifyType)
{
	if (GetNotifier().Notifying())
	{
		return;
	}

	// TODO: Add Morph edits to ESkeletalMeshNotifyType
}

void UMorphTargetEditorTool::CommitResult(UBaseDynamicMeshComponent* Component, bool bModifiedTopology)
{
	GetToolManager()->BeginUndoTransaction(LOCTEXT("SculptMeshToolTransactionName", "Sculpt Mesh"));
	
	switch (Properties->Operation)
	{
		case EMorphTargetEditorOperation::Add:
			AddMorphTarget();
			break;
		case EMorphTargetEditorOperation::Edit:
			CommitEditMorphTarget();
			break;
	}

	GetToolManager()->EndUndoTransaction();
}

void UMorphTargetManagerTool::Shutdown(EToolShutdownType ShutdownType)
{
	if (ShutdownType == EToolShutdownType::Accept)
	{
		GetToolManager()->BeginUndoTransaction(LOCTEXT("MorphTargetEditorTool", "Commit Skeleton Editing"));
		// Modifier->CommitMorphTargetsToSkeletalMesh();
		GetToolManager()->EndUndoTransaction();

		// to force to refresh the tree
		if (NeedsNotification())
		{
			GetNotifier().Notify({}, ESkeletalMeshNotifyType::BonesAdded);
		}
	}
	
	Super::Shutdown(ShutdownType);

	// save properties	
	Properties->SaveProperties(this);	
}

void UMorphTargetManagerTool::RenameMorphTarget()
{
	GetToolManager()->BeginUndoTransaction(LOCTEXT("SculptMeshToolTransactionName", "Sculpt Mesh"));

	// Modify SkeletalMesh
	const FName& OldName = Properties->RenameOldName;
	const FName& NewName = Properties->RenameNewName;
	Modifier->RenameMorphTarget(OldName, NewName);

	GetToolManager()->EndUndoTransaction();
}

void UMorphTargetManagerTool::RemoveMorphTarget()
{
	GetToolManager()->BeginUndoTransaction(LOCTEXT("SculptMeshToolTransactionName", "Sculpt Mesh"));

	// Modify SkeletalMesh
	const FName& Name = Properties->RemoveName;
	Modifier->RemoveMorphTarget(Name);
	
	GetToolManager()->EndUndoTransaction();
}

void UMorphTargetManagerTool::RemoveAllMorphTargets()
{
	GetToolManager()->BeginUndoTransaction(LOCTEXT("SculptMeshToolTransactionName", "Sculpt Mesh"));

	// Modify SkeletalMesh
	Modifier->RemoveAllMorphTargets();

	GetToolManager()->EndUndoTransaction();
}

void UMorphTargetManagerTool::OnTick(float DeltaTime)
{
	switch (PendingAction)
	{
		case EMorphTargetManagerToolActions::Rename:
			RenameMorphTarget();
			break;
		case EMorphTargetManagerToolActions::Remove:
			RemoveMorphTarget();
			break;
		case EMorphTargetManagerToolActions::RemoveAll:
			RemoveAllMorphTargets();
			break;
	}	
}

void UMorphTargetManagerTool::HandleSkeletalMeshModified(const TArray<FName>& InBoneNames, const ESkeletalMeshNotifyType InNotifyType)
{
	if (GetNotifier().Notifying())
	{
		return;
	}
}


void UMorphTargetManagerTool::RequestAction(const EMorphTargetManagerToolActions& ActionType)
{
	if (PendingAction == EMorphTargetManagerToolActions::NoAction)
	{
		PendingAction = ActionType;
	}
}

void UMorphTargetManagerProperties::Initialize(UMorphTargetManagerTool* ParentToolIn)
{
	ParentTool = ParentToolIn;
}

void UMorphTargetManagerProperties::PostAction(const EMorphTargetManagerToolActions& Action)
{
	if (ParentTool.IsValid() && Cast<UMorphTargetManagerTool>(ParentTool))
	{
		Cast<UMorphTargetManagerTool>(ParentTool)->RequestAction(Action);
	}
}

TArray<FName> UMorphTargetManagerProperties::GetMorphTargetNames()
{
	return MorphTargetNames;
}

UMeshSurfacePointTool* UMorphTargetEditorToolBuilder::CreateNewTool(const FToolBuilderState& SceneState) const
{
	UMorphTargetEditorTool* MorphTargetEditorTool = NewObject<UMorphTargetEditorTool>(SceneState.ToolManager);
	MorphTargetEditorTool->SetWorld(SceneState.World);
	return MorphTargetEditorTool;
}

void UMorphTargetEditorTool::Setup()
{
	// Add MorphTarget Actions
	Properties = NewObject<UMorphTargetEditorProperties>();
	Properties->Initialize(this);
	Properties->RestoreProperties(this);
	AddToolPropertySource(Properties);

	// Setup Vertex Sculpt Tool
	UMeshVertexSculptTool::Setup();
	
	// Set Tool Options
	SetToolDisplayName(LOCTEXT("MorphTargetEditorTool", "Sculpt Morph Target"));
	SetActiveBrushType(static_cast<uint8>(EMeshVertexSculptBrushType::Move));


	// Get SkeletalMesh Component
	const IPrimitiveComponentBackedTarget* TargetComponent = Cast<IPrimitiveComponentBackedTarget>(Target);
	USkeletalMeshComponent* Component = Cast<USkeletalMeshComponent>(TargetComponent->GetOwnerComponent());
	USkeletalMesh* SkeletalMesh = Component->GetSkeletalMeshAsset();

	// Create Modifier
	Modifier = NewObject<UMorphTargetModifier>(this);
	Modifier->Init(SkeletalMesh);

	// Update Lists
	Modifier->GetMorphTargetNames(Properties->MorphTargetNames);

}

void UMorphTargetEditorTool::Shutdown(EToolShutdownType ShutdownType)
{
	if (ShutdownType == EToolShutdownType::Accept)
	{
		// to force to refresh the tree
		if (NeedsNotification())
		{
			GetNotifier().Notify({}, ESkeletalMeshNotifyType::BonesAdded);
		}
	}

	Super::Shutdown(ShutdownType);
}

void UMorphTargetEditorTool::AddMorphTarget()
{
	// Check if Add Operation
	if (Properties->Operation != EMorphTargetEditorOperation::Add)
	{
		return;
	}

	// Check if target already exists
	const FName& MorphTargetName = Properties->NewMorphTargetName;
	if (!Modifier->FindMorphTarget(MorphTargetName))
	{
		// Get ScultMesh
		const FDynamicMesh3* SculptMesh = GetSculptMesh();
		
		// Convert to MeshkDescription
		FMeshDescription SculptMeshDescription;
		FStaticMeshAttributes Attributes(SculptMeshDescription);
		Attributes.Register();

		FDynamicMeshToMeshDescription Converter;
		Converter.Convert(SculptMesh, SculptMeshDescription, false);

		// Edit SkeletalMesh
		Modifier->AddMorphTarget(MorphTargetName, SculptMeshDescription);
	}
}


void UMorphTargetEditorTool::SetupEditMorphTarget()
{
	// Check if Edit Operation
	if (Properties->Operation != EMorphTargetEditorOperation::Edit)
	{
		return;
	}

	// Check if target already exists
	const FName& MorphTargetName = Properties->EditMorphTargetName;
	const float MorphTargetWeight = FMath::Clamp(Properties->EditMorphTargetWeight, 0.f, 1.f);

	if (MorphTargetWeight > UE_KINDA_SMALL_NUMBER &&
		Modifier->FindMorphTarget(MorphTargetName))
	{
		USkeletalMeshComponent* SkeletalMeshComponent = CastChecked<USkeletalMeshComponent>(UE::ToolTarget::GetTargetComponent(Target));
		static FTransform T;
		T = SkeletalMeshComponent->GetRefPoseTransform(1);
		// Copy Target as MeshDescription
		FMeshDescription UpdatedTarget = UE::ToolTarget::GetMeshDescriptionCopy(Target);
		
		if (Modifier->ApplyMorphTarget(MorphTargetName, UpdatedTarget, MorphTargetWeight))
		{	
			BeginChange();
			{
				FDynamicMesh3* SculptMesh = GetSculptMesh();
				SculptMesh->Clear();

				// Get MeshDescription as FDynamicMesh3
				FDynamicMesh3 TargetDescriptionCopy;
				FMeshDescriptionToDynamicMesh Converter;
				Converter.Convert(&UpdatedTarget, *SculptMesh, false/*bCopyTangents*/);
			}
			EndChange();


			GetSculptMeshComponent()->NotifyMeshUpdated();
		}
	}
}

void UMorphTargetEditorTool::CommitEditMorphTarget()
{
	// Check if Edit Operation
	if (Properties->Operation != EMorphTargetEditorOperation::Edit)
	{
		return;
	}

	// Check if target exists
	const FName& MorphTargetName = Properties->EditMorphTargetName;
	if (Modifier->FindMorphTarget(MorphTargetName))
	{
		// Get ScultMesh
		const FDynamicMesh3* SculptMesh = GetSculptMesh();

		// Convert Sculpt to MeshDescription
		FMeshDescription SculptMeshDescription;
		FStaticMeshAttributes Attributes(SculptMeshDescription);
		Attributes.Register();

		FDynamicMeshToMeshDescription Converter;
		Converter.Convert(SculptMesh, SculptMeshDescription, false);

		// Edit SkeletalMesh
		Modifier->UpdateMorphTarget(MorphTargetName, SculptMeshDescription);
	}
}

void UMorphTargetEditorTool::SetMorphTargetName(FName InName)
{
	Properties->Operation = EMorphTargetEditorOperation::Edit;
	Properties->EditMorphTargetName = InName;
	FPropertyChangedEvent Event(UMorphTargetEditorProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMorphTargetEditorProperties, EditMorphTargetName)));
	Properties->PostEditChangeProperty(Event);
}

void UMorphTargetEditorProperties::Initialize(UMorphTargetEditorTool* InParentTool)
{
	ParentTool = InParentTool;
}

TArray<FName> UMorphTargetEditorProperties::GetMorphTargetNames()
{
	if (!MorphTargetNames.IsEmpty())
	{
		TArray<FName> NoneAndNames = { NAME_None };
		NoneAndNames.Append(MorphTargetNames);
		return NoneAndNames;
	}

	return MorphTargetNames;
}

void UMorphTargetEditorProperties::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
	Super::PostEditChangeProperty(Event);

	const FName PropertyName = (Event.Property != nullptr) ? Event.Property->GetFName() : NAME_None;
	
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UMorphTargetEditorProperties, EditMorphTargetName) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(UMorphTargetEditorProperties, EditMorphTargetWeight))
	{
		// Edit
		ParentTool->SetupEditMorphTarget();
	}
}

#undef LOCTEXT_NAMESPACE

