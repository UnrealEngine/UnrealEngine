// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorFaceEditingTools.h"
#include "MetaHumanCharacterEditorMeshEditingTools.h"
#include "MetaHumanCharacterEditorToolCommandChange.h"
#include "MetaHumanCharacterEditorToolTargetUtil.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "MetaHumanCharacterEditorActor.h"
#include "MetaHumanCharacterEditorSettings.h"
#include "MetaHumanCharacterEditorLog.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanRigEvaluatedState.h"
#include "TargetInterfaces/PrimitiveComponentBackedTarget.h"
#include "DynamicMesh/MeshNormals.h"
#include "ToolTargetManager.h"
#include "InteractiveToolManager.h"
#include "InteractiveToolChange.h"
#include "InteractiveToolObjects.h"
#include "CanvasItem.h"
#include "ModelingToolTargetUtil.h"
#include "Editor/EditorEngine.h"
#include "EditorViewportClient.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/StaticMesh.h"
#include "PrimitiveDrawingUtils.h"
#include "BaseGizmos/TransformGizmoUtil.h"
#include "BaseGizmos/TransformProxy.h"
#include "BaseGizmos/CombinedTransformGizmo.h"
#include "SceneView.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditorFaceEditingTools"

extern UNREALED_API UEditorEngine* GEditor;

static TAutoConsoleVariable<bool> CVarMHCharacterShowSculptingVertices
{
	TEXT("mh.Character.ShowSculptingVertices"),
	false,
	TEXT("Set to true to show the face vertices during sculpting."),
	ECVF_Default
};


/**
 * Face Tool Command change for undo/redo transactions.
 */
class FMetaHumanCharacterEditorFaceToolCommandChange : public FMetaHumanCharacterEditorToolCommandChange
{
public:
	FMetaHumanCharacterEditorFaceToolCommandChange(
		TSharedRef<const FMetaHumanCharacterIdentity::FState> InOldState, 
		TNotNull<UMetaHumanCharacter*> InCharacter, 
		TNotNull<UInteractiveToolManager*> InToolManager)
		: FMetaHumanCharacterEditorToolCommandChange(InToolManager)
		, OldState{ InOldState }
		, NewState{ GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>()->CopyFaceState(InCharacter) }
	{
	}

	//~Begin FToolCommandChange interface
	virtual void Apply(UObject* InObject) override
	{
		UMetaHumanCharacter* Character = CastChecked<UMetaHumanCharacter>(InObject);
		GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>()->CommitFaceState(Character, NewState);
	}

	virtual void Revert(UObject* InObject) override
	{
		UMetaHumanCharacter* Character = CastChecked<UMetaHumanCharacter>(InObject);
		GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>()->CommitFaceState(Character, OldState);
	}
//~End FToolCommandChange interface

private:
	TSharedRef<const FMetaHumanCharacterIdentity::FState> OldState;
	TSharedRef<const FMetaHumanCharacterIdentity::FState> NewState;
};


UInteractiveTool* UMetaHumanCharacterEditorFaceEditingToolBuilder::BuildTool(const FToolBuilderState& InSceneState) const
{
	UToolTarget* Target = InSceneState.TargetManager->BuildFirstSelectedTargetable(InSceneState, GetTargetRequirements());
	check(Target);

	switch (ToolType)
	{
		case EMetaHumanCharacterFaceEditingTool::Reset:
		{
			UMetaHumanCharacterEditorResetTool* ResetTool = NewObject<UMetaHumanCharacterEditorResetTool>(InSceneState.ToolManager);
			ResetTool->SetTarget(Target);

			return ResetTool;
		}

		case EMetaHumanCharacterFaceEditingTool::Move:
		{
			UMetaHumanCharacterEditorFaceMoveTool* MoveTool = NewObject<UMetaHumanCharacterEditorFaceMoveTool>(InSceneState.ToolManager);
			MoveTool->SetTarget(Target);
			MoveTool->SetWorld(InSceneState.World);
			return MoveTool;
		}

		case EMetaHumanCharacterFaceEditingTool::Sculpt:
		{
			UMetaHumanCharacterEditorFaceSculptTool* SculptTool = NewObject<UMetaHumanCharacterEditorFaceSculptTool>(InSceneState.ToolManager);
			SculptTool->SetTarget(Target);
			SculptTool->SetWorld(InSceneState.World);
			return SculptTool;
		}

		case EMetaHumanCharacterFaceEditingTool::Blend:
		{
			UMetaHumanCharacterEditorFaceBlendTool* BlendTool = NewObject<UMetaHumanCharacterEditorFaceBlendTool>(InSceneState.ToolManager);
			BlendTool->SetTarget(Target);
			BlendTool->SetWorld(InSceneState.World);
			return BlendTool;
		}

		default:
			check(false);
			break;
	}


	return nullptr;
}

const FToolTargetTypeRequirements& UMetaHumanCharacterEditorFaceEditingToolBuilder::GetTargetRequirements() const
{
	static FToolTargetTypeRequirements TypeRequirements(
		TArray<const UClass*>
		{
			UPrimitiveComponentBackedTarget::StaticClass(),
		}
	);

	return TypeRequirements;
}

// -----------------------------------------------------
// ResetTool implementation ------------------------
// -----------------------------------------------------

void UMetaHumanCharacterEditorResetTool::Setup()
{
	Super::Setup();

	SetToolDisplayName(LOCTEXT("ResetToolName", "Reset"));

	// This is actually the call to Randomize button.
	UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	check(MetaHumanCharacter);

	// Save the original state to restored in case the tool is cancelled
	const UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	OriginalState = Subsystem->CopyFaceState(MetaHumanCharacter);

	Reset();
}

void UMetaHumanCharacterEditorResetTool::Reset()
{
	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();

	UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	check(MetaHumanCharacter);

	TSharedPtr<FMetaHumanCharacterIdentity::FState> NewState = Subsystem->CopyFaceState(MetaHumanCharacter);
	NewState->Reset();
	Subsystem->CommitFaceState(MetaHumanCharacter, NewState.ToSharedRef());

	TUniquePtr<FMetaHumanCharacterEditorFaceToolCommandChange> CommandChange = MakeUnique<FMetaHumanCharacterEditorFaceToolCommandChange>(OriginalState.ToSharedRef(), MetaHumanCharacter, GetToolManager());
	GetToolManager()->GetContextTransactionsAPI()->AppendChange(MetaHumanCharacter, MoveTemp(CommandChange), LOCTEXT("FaceResetCommandChange", "Reset Face"));
}

// -----------------------------------------------------
// FaceStateChangeTransactor implementation ------------
// -----------------------------------------------------

FSimpleMulticastDelegate& UFaceStateChangeTransactor::GetStateChangedDelegate(UMetaHumanCharacter* InMetaHumanCharacter)
{
	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	return Subsystem->OnFaceStateChanged(InMetaHumanCharacter);
}

void UFaceStateChangeTransactor::StoreSetupState(UMetaHumanCharacter* InMetaHumanCharacter)
{
	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	OriginalState = Subsystem->CopyFaceState(InMetaHumanCharacter);
}

void UFaceStateChangeTransactor::CommitShutdownState(UInteractiveToolManager* InToolManager, UMetaHumanCharacter* InMetaHumanCharacter, EToolShutdownType InShutdownType, const FText& InCommandChangeDescription)
{
	// If BeginDragState is valid it means the user has made some changes so we create a transaction
	// that can be reversed
	if (BeginDragState.IsValid())
	{
		UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();

		if (InShutdownType == EToolShutdownType::Accept)
		{
			Subsystem->CommitFaceState(InMetaHumanCharacter, Subsystem->GetFaceState(InMetaHumanCharacter));
		}
		else if (InShutdownType == EToolShutdownType::Cancel)
		{
			Subsystem->CommitFaceState(InMetaHumanCharacter, OriginalState.ToSharedRef());
		}

		const FText CommandChangeDescription = FText::Format(LOCTEXT("FaceEditingCommandChangeTransaction", "{0} {1}"),
															 UEnum::GetDisplayValueAsText(InShutdownType),
															 InCommandChangeDescription);

		// Creates a command change that allows the user to revert back the state
		TUniquePtr<FMetaHumanCharacterEditorFaceToolCommandChange> CommandChange = MakeUnique<FMetaHumanCharacterEditorFaceToolCommandChange>(BeginDragState.ToSharedRef(), InMetaHumanCharacter, InToolManager);
		InToolManager->GetContextTransactionsAPI()->AppendChange(InMetaHumanCharacter, MoveTemp(CommandChange), CommandChangeDescription);
	}

}
	
void UFaceStateChangeTransactor::StoreBeginDragState(UMetaHumanCharacter* InMetaHumanCharacter)
{
	// Stores the face state when the drag start to allow it to be undone while the tool is active
	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	BeginDragState = Subsystem->CopyFaceState(InMetaHumanCharacter);
}

void UFaceStateChangeTransactor::CommitEndDragState(UInteractiveToolManager* InToolManager, UMetaHumanCharacter* InMetaHumanCharacter, const FText& InCommandChangeDescription)
{
	TUniquePtr<FMetaHumanCharacterEditorFaceToolCommandChange> CommandChange = MakeUnique<FMetaHumanCharacterEditorFaceToolCommandChange>(
		BeginDragState.ToSharedRef(), 
		InMetaHumanCharacter, 
		InToolManager);

	InToolManager->GetContextTransactionsAPI()->AppendChange(InMetaHumanCharacter, MoveTemp(CommandChange), InCommandChangeDescription);
	BeginDragState = nullptr;
}

TSharedRef<FMetaHumanCharacterIdentity::FState> UFaceStateChangeTransactor::GetBeginDragState() const
{
	return BeginDragState.ToSharedRef();
}

bool UFaceStateChangeTransactor::IsDragStateValid() const
{
	return BeginDragState.IsValid();
}

// -----------------------------------------------------
// FaceMoveTool implementation -------------------------
// -----------------------------------------------------

void UMetaHumanCharacterEditorFaceMoveToolProperties::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	// Override function to process EPropertyChangeType::ValueSet events for the edited properties
	Super::PostEditChangeProperty(PropertyChangedEvent);

	OnPropertyValueSetDelegate.ExecuteIfBound(PropertyChangedEvent);
}

void UMetaHumanCharacterEditorFaceMoveTool::Setup()
{
	// Instead of this just create a function for adding UTransformProxy to all of the Manipulators
	Super::Setup();

	MoveProperties = NewObject<UMetaHumanCharacterEditorFaceMoveToolProperties>(this);
	AddToolPropertySource(MoveProperties);

	MoveProperties->OnPropertyValueSetDelegate.BindWeakLambda(this, [this](const FPropertyChangedEvent& PropertyChangedEvent)
	{
		for (int32 ManipulatorIndex = 0; ManipulatorIndex < ManipulatorComponents.Num(); ++ManipulatorIndex)
		{	
			switch(MoveProperties->GizmoType)
			{
				case EMetaHumanCharacterMoveToolManipulationGizmos::ScreenSpace:
					TransformGizmo->ActiveGizmoMode = EToolContextTransformGizmoMode::NoGizmo;
					SelectedGizmoManipulator = INDEX_NONE;
					break;
				case EMetaHumanCharacterMoveToolManipulationGizmos::Translate:
					TransformGizmo->ActiveGizmoMode = EToolContextTransformGizmoMode::Translation;
					break;
				case EMetaHumanCharacterMoveToolManipulationGizmos::Rotate:
					TransformGizmo->ActiveGizmoMode = EToolContextTransformGizmoMode::Rotation;
					break;
				case EMetaHumanCharacterMoveToolManipulationGizmos::UniformScale:
					TransformGizmo->ActiveGizmoMode = EToolContextTransformGizmoMode::Scale;
					break;
			}
		}
	});


	TransformProxy = NewObject<UTransformProxy>(this);
	// Give random position initially
	TransformProxy->SetTransform(ManipulatorComponents[0]->GetComponentTransform());
	TransformProxy->bRotatePerObject = true;

	UInteractiveGizmoManager* GizmoManager = GetToolManager()->GetPairedGizmoManager();
	TransformGizmo = GizmoManager->CreateCustomTransformGizmo(ETransformGizmoSubElements::TranslateAllAxes | ETransformGizmoSubElements::TranslateAllPlanes | ETransformGizmoSubElements::RotateAllAxes
		| ETransformGizmoSubElements::ScaleUniform | ETransformGizmoSubElements::FreeTranslate, this);
	TransformGizmo->SetActiveTarget(TransformProxy, GetToolManager());
	TransformGizmo->SetVisibility(false);
	FVector BaseScale = ManipulatorComponents[0]->GetRelativeScale3D();

	TransformGizmo->ActiveGizmoMode = EToolContextTransformGizmoMode::NoGizmo;
		
	TransformGizmo->bUseContextGizmoMode = false;
	TransformGizmo->bSnapToWorldGrid = false;
	TransformGizmo->bSnapToWorldRotGrid = false;
	TransformGizmo->bSnapToScaleGrid = false;

	TransformProxy->OnBeginTransformEdit.AddLambda([this](UTransformProxy* Proxy)
	{		
		if (MoveProperties->GizmoType != EMetaHumanCharacterMoveToolManipulationGizmos::ScreenSpace && SelectedGizmoManipulator != INDEX_NONE)
		{
			UStaticMeshComponent* ManipulatorComponent = ManipulatorComponents[SelectedGizmoManipulator];
			SetManipulatorDragState(SelectedGizmoManipulator, true);
			MeshStateChangeTransactor->StoreBeginDragState(MetaHumanCharacter);

			BeginDragMoveDelta = FVector3f::ZeroVector;
			PendingMoveDelta = FVector3f::ZeroVector;

			if (MeshEditingToolProperties->bHideWhileDragging)
			{
				for (int32 ManipulatorIndex = 0; ManipulatorIndex < ManipulatorComponents.Num(); ++ManipulatorIndex)
				{
					const bool bIsSelected = ManipulatorIndex == SelectedGizmoManipulator;
					ManipulatorComponents[ManipulatorIndex]->SetVisibility(bIsSelected);
				}
			}
		}
	});

	TransformProxy->OnTransformChanged.AddLambda([this, BaseScale](UTransformProxy* Proxy, FTransform NewTransform)
	{
		if (SelectedGizmoManipulator != INDEX_NONE)
		{
			UStaticMeshComponent* ManipulatorComponent = ManipulatorComponents[SelectedGizmoManipulator];

			if (MoveProperties->GizmoType == EMetaHumanCharacterMoveToolManipulationGizmos::Translate)
			{
				FVector PendingLocation = NewTransform.GetTranslation();

				FVector ManipulatorLocation = ManipulatorComponent->GetComponentLocation();

				FVector MoveDelta = PendingLocation - ManipulatorComponent->GetComponentLocation();
				PendingMoveDelta = FVector3f(MoveDelta);
			}

			if (MoveProperties->GizmoType == EMetaHumanCharacterMoveToolManipulationGizmos::Rotate)
			{
				FRotator RotationDelta = NewTransform.GetRotation().Rotator();

				PendingRotationDelta = FVector3f(RotationDelta.Pitch, RotationDelta.Yaw, RotationDelta.Roll);
			}

			if (MoveProperties->GizmoType == EMetaHumanCharacterMoveToolManipulationGizmos::UniformScale)
			{
				PendingScaleDelta = NewTransform.GetScale3D().X / BaseScale.X;
			}
		}
	});

	TransformProxy->OnEndTransformEdit.AddLambda([this](UTransformProxy* Proxy)
	{
		UStaticMeshComponent* ManipulatorComponent = ManipulatorComponents[SelectedGizmoManipulator];
		
		if (MoveProperties->GizmoType != EMetaHumanCharacterMoveToolManipulationGizmos::ScreenSpace && SelectedGizmoManipulator != INDEX_NONE)
		{
			if (ManipulatorComponents.IsValidIndex(SelectedGizmoManipulator))
			{
				SetManipulatorDragState(SelectedGizmoManipulator, false);
				TransformGizmo->ReinitializeGizmoTransform(ManipulatorComponents[SelectedGizmoManipulator]->GetComponentTransform());
			}

			// Restore the visibility of all manipulators
			for (int32 ManipulatorIndex = 0; ManipulatorIndex < ManipulatorComponents.Num(); ++ManipulatorIndex)
			{
				ManipulatorComponents[ManipulatorIndex]->SetVisibility(true);
			}

			// Reset the pending move delta to avoid OnTick moving manipulators that were not selected in BeginDragTranslateManipulator
			PendingMoveDelta = FVector3f::ZeroVector;
			PendingRotationDelta = FVector3f::ZeroVector;
			PendingScaleDelta = 0.0f;
				

			MeshStateChangeTransactor->CommitEndDragState(GetToolManager(), MetaHumanCharacter, GetCommandChangeIntermediateDescription());
		}	
	});
}

void UMetaHumanCharacterEditorFaceMoveTool::Shutdown(EToolShutdownType InShutdownType)
{	
	Super::Shutdown(InShutdownType);

	GetToolManager()->GetPairedGizmoManager()->DestroyAllGizmosByOwner(this);
}

void UMetaHumanCharacterEditorFaceMoveTool::OnTick(float InDeltaTime)
{
	if(SelectedManipulator != INDEX_NONE && MoveProperties->GizmoType != EMetaHumanCharacterMoveToolManipulationGizmos::ScreenSpace)
	{
		SelectedGizmoManipulator = SelectedManipulator;
		TransformGizmo->ReinitializeGizmoTransform(ManipulatorComponents[SelectedManipulator]->GetComponentTransform());
		TransformGizmo->SetVisibility(true);
	}

	//Update the manipulators hover state
	for (int32 ManipulatorIndex = 0; ManipulatorIndex < ManipulatorComponents.Num(); ++ManipulatorIndex)
	{
		const bool bIsSelected = (ManipulatorIndex == SelectedManipulator) || (ManipulatorIndex == SelectedGizmoManipulator);
		SetManipulatorHoverState(ManipulatorIndex, bIsSelected);
	}

	if (Cast<UFaceStateChangeTransactor>(MeshStateChangeTransactor.GetObject())->IsDragStateValid())
	{
		// Update Translation
		if (!PendingMoveDelta.IsZero())
		{
			int32 ManipulatorIndex = (MoveProperties->GizmoType == EMetaHumanCharacterMoveToolManipulationGizmos::ScreenSpace) ? SelectedManipulator : SelectedGizmoManipulator;
			if (ManipulatorIndex != INDEX_NONE)
			{
				BeginDragMoveDelta += PendingMoveDelta;

				// Translate the manipulator and Update the Face Mesh
				const TArray<FVector3f> ManipulatorPositions = TranslateManipulator(ManipulatorIndex, PendingMoveDelta);

				UpdateManipulatorPositions(ManipulatorPositions);

				PendingMoveDelta = FVector3f::ZeroVector;

				TransformGizmo->ReinitializeGizmoTransform(ManipulatorComponents[ManipulatorIndex]->GetComponentTransform());
			}
		}

		// Update Rotation
		if (!PendingRotationDelta.IsZero() && SelectedGizmoManipulator != INDEX_NONE)
		{
			const TArray<FVector3f> ManipulatorPositions = RotateManipulator(SelectedGizmoManipulator, PendingRotationDelta);

			UpdateManipulatorPositions(ManipulatorPositions);
			PendingRotationDelta = FVector3f::ZeroVector;

			TransformGizmo->ReinitializeGizmoTransform(ManipulatorComponents[SelectedGizmoManipulator]->GetComponentTransform());
		}

		// Update Scale
		if (PendingScaleDelta != 0.0f)
		{
			const TArray<FVector3f> ManipulatorPositions = ScaleManipulator(SelectedGizmoManipulator, PendingScaleDelta);

			UpdateManipulatorPositions(ManipulatorPositions);
			PendingScaleDelta = 0.0f;

			TransformGizmo->ReinitializeGizmoTransform(ManipulatorComponents[SelectedGizmoManipulator]->GetComponentTransform());
		}
	}
}

void UMetaHumanCharacterEditorFaceMoveTool::OnClickPress(const FInputDeviceRay& InClickPos)
{
	if(MoveProperties->GizmoType == EMetaHumanCharacterMoveToolManipulationGizmos::ScreenSpace)
	{
		Super::OnClickPress(InClickPos);
	}
}

void UMetaHumanCharacterEditorFaceMoveTool::OnClickDrag(const FInputDeviceRay& InDragPos)
{
	if (MoveProperties->GizmoType == EMetaHumanCharacterMoveToolManipulationGizmos::ScreenSpace)
	{
		Super::OnClickDrag(InDragPos);
	}
}

void UMetaHumanCharacterEditorFaceMoveTool::OnBeginDrag(const FRay& InRay)
{
	if (MoveProperties->GizmoType == EMetaHumanCharacterMoveToolManipulationGizmos::ScreenSpace)
	{
		Super::OnBeginDrag(InRay);
	}
}

void UMetaHumanCharacterEditorFaceMoveTool::OnUpdateDrag(const FRay& InRay)
{
	if (MoveProperties->GizmoType == EMetaHumanCharacterMoveToolManipulationGizmos::ScreenSpace)
	{
		Super::OnUpdateDrag(InRay);
	}
}

void UMetaHumanCharacterEditorFaceMoveTool::OnEndDrag(const FRay& InRay)
{
	if (MoveProperties->GizmoType == EMetaHumanCharacterMoveToolManipulationGizmos::ScreenSpace)
	{
		Super::OnEndDrag(InRay);
	}
}

void UMetaHumanCharacterEditorFaceMoveTool::InitStateChangeTransactor()
{
	UFaceStateChangeTransactor* FaceStateChangeTransactor = NewObject<UFaceStateChangeTransactor>(this);
	if (FaceStateChangeTransactor && FaceStateChangeTransactor->GetClass()->ImplementsInterface(UMeshStateChangeTransactorInterface::StaticClass()))
	{
		MeshStateChangeTransactor.SetInterface(Cast<IMeshStateChangeTransactorInterface>(FaceStateChangeTransactor));
		MeshStateChangeTransactor.SetObject(FaceStateChangeTransactor);
	}
}

const FText UMetaHumanCharacterEditorFaceMoveTool::GetDescription() const
{
	return LOCTEXT("FaceMoveToolName", "Move");
}

const FText UMetaHumanCharacterEditorFaceMoveTool::GetCommandChangeDescription() const
{
	return LOCTEXT("FaceMoveToolCommandChange", "Face Move Tool");
}

const FText UMetaHumanCharacterEditorFaceMoveTool::GetCommandChangeIntermediateDescription() const
{
	return LOCTEXT("FaceMoveToolIntermediateCommandChange", "Move Face Gizmo");
}

UStaticMesh* UMetaHumanCharacterEditorFaceMoveTool::GetManipulatorMesh() const
{
	UStaticMesh* MoveManipulatorMesh = nullptr;

	const UMetaHumanCharacterEditorSettings* Settings = GetDefault<UMetaHumanCharacterEditorSettings>();
	if (!Settings->MoveManipulatorMesh.IsNull())
	{
		MoveManipulatorMesh = Settings->MoveManipulatorMesh.LoadSynchronous();
	}
	else
	{
		// Fallback to a simple sphere
		MoveManipulatorMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Script/Engine.StaticMesh'/Engine/BasicShapes/Sphere.Sphere'"));
	}

	check(MoveManipulatorMesh);
	return MoveManipulatorMesh;
}

UMaterialInterface* UMetaHumanCharacterEditorFaceMoveTool::GetManipulatorMaterial() const
{
	UMaterialInterface* MoveManipulatorMaterial = nullptr;

	const UMetaHumanCharacterEditorSettings* Settings = GetDefault<UMetaHumanCharacterEditorSettings>();
	if (!Settings->MoveManipulatorMesh.IsNull())
	{
		MoveManipulatorMaterial = Settings->MoveManipulatorMesh->GetMaterial(0);
	}
	else
	{
		// Fallback to a simple material
		MoveManipulatorMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.Material'/" UE_PLUGIN_NAME "/Tools/M_MoveTool_Gizmo.M_MoveTool_Gizmo'"));
	}

	check(MoveManipulatorMaterial);
	return MoveManipulatorMaterial;
}

float UMetaHumanCharacterEditorFaceMoveTool::GetManipulatorScale() const
{
	const float GizmoScale = 0.0035f;
	return GizmoScale;
}

TArray<FVector3f> UMetaHumanCharacterEditorFaceMoveTool::GetManipulatorPositions()
{
	return UMetaHumanCharacterEditorSubsystem::Get()->GetFaceGizmos(MetaHumanCharacter);
}

TArray<FVector3f> UMetaHumanCharacterEditorFaceMoveTool::TranslateManipulator(int32 InManipulatorIndex, const FVector3f& InDelta)
{
	UFaceStateChangeTransactor* FaceStateChangeTransactor = Cast<UFaceStateChangeTransactor>(MeshStateChangeTransactor.GetObject());
	if (FaceStateChangeTransactor && FaceStateChangeTransactor->IsDragStateValid())
	{
		return UMetaHumanCharacterEditorSubsystem::Get()->TranslateFaceGizmo(MetaHumanCharacter, FaceStateChangeTransactor->GetBeginDragState(), InManipulatorIndex, BeginDragMoveDelta * MeshEditingToolProperties->Speed, MeshEditingToolProperties->bSymmetricModeling);
	}
	else
	{
		return UMetaHumanCharacterEditorSubsystem::Get()->GetFaceGizmos(MetaHumanCharacter);
	}
}

TArray<FVector3f> UMetaHumanCharacterEditorFaceMoveTool::RotateManipulator(int32 InManipulatorIndex, const FVector3f& InDelta)
{
	UFaceStateChangeTransactor* FaceStateChangeTransactor = Cast<UFaceStateChangeTransactor>(MeshStateChangeTransactor.GetObject());
	if (FaceStateChangeTransactor && FaceStateChangeTransactor->IsDragStateValid())
	{
		return UMetaHumanCharacterEditorSubsystem::Get()->RotateFaceGizmo(MetaHumanCharacter, FaceStateChangeTransactor->GetBeginDragState(), InManipulatorIndex, InDelta * MeshEditingToolProperties->Speed, MeshEditingToolProperties->bSymmetricModeling);
	}
	else
	{
		return UMetaHumanCharacterEditorSubsystem::Get()->GetFaceGizmos(MetaHumanCharacter);
	}
}

TArray<FVector3f> UMetaHumanCharacterEditorFaceMoveTool::ScaleManipulator(int32 InManipulatorIndex, float InScale)
{
	UFaceStateChangeTransactor* FaceStateChangeTransactor = Cast<UFaceStateChangeTransactor>(MeshStateChangeTransactor.GetObject());
	if (FaceStateChangeTransactor && FaceStateChangeTransactor->IsDragStateValid())
	{
		return UMetaHumanCharacterEditorSubsystem::Get()->ScaleFaceGizmo(MetaHumanCharacter, FaceStateChangeTransactor->GetBeginDragState(), InManipulatorIndex, InScale * MeshEditingToolProperties->Speed, MeshEditingToolProperties->bSymmetricModeling);
	}
	else
	{
		return UMetaHumanCharacterEditorSubsystem::Get()->GetFaceGizmos(MetaHumanCharacter);
	}
}

// -----------------------------------------------------
// FaceSculptTool implementation -----------------------
// -----------------------------------------------------

void UMetaHumanCharacterEditorFaceSculptTool::InitStateChangeTransactor()
{
	UFaceStateChangeTransactor* FaceStateChangeTransactor = NewObject<UFaceStateChangeTransactor>(this);
	if (FaceStateChangeTransactor && FaceStateChangeTransactor->GetClass()->ImplementsInterface(UMeshStateChangeTransactorInterface::StaticClass()))
	{
		MeshStateChangeTransactor.SetInterface(Cast<IMeshStateChangeTransactorInterface>(FaceStateChangeTransactor));
		MeshStateChangeTransactor.SetObject(FaceStateChangeTransactor);
	}
}

void UMetaHumanCharacterEditorFaceSculptTool::Render(IToolsContextRenderAPI* InRenderAPI)
{
	Super::Render(InRenderAPI);

	if (FPrimitiveDrawInterface* PDI = InRenderAPI->GetPrimitiveDrawInterface())
	{
		// See if there is a better way to check if FHitResult is valid
		if (HitVertexID != INDEX_NONE)
		{
			// TODO: Extent this to allow the user to set these properties using UInteractiveToolPropertySet's
			const FVector StartPoint = HitVertex;
			const FVector EndPoint = HitVertex + HitNormal * 5.0;
			const uint8 DepthPriorityGroup = 0;
			const float DepthBias = 0.0f;
			const float Thickness = 0.0f;
			const bool bScreenSpace = false;
			PDI->DrawLine(StartPoint,
				EndPoint,
				FLinearColor::Red,
				DepthPriorityGroup,
				Thickness,
				DepthBias,
				bScreenSpace);
		}

		for (int32 k = 0; k < DebugVertices.Num(); ++k)
		{
			FVector pt(DebugVertices[k].X, DebugVertices[k].Y, DebugVertices[k].Z);
			PDI->DrawPoint(pt, FLinearColor::Red, 1.0f, 0);
		}
	}
}

void UMetaHumanCharacterEditorFaceSculptTool::OnTick(float InDeltaTime)
{
	if (GetCtrlToggle())
	{
		// Superclass detects if the manipulator is being hit, and updates the SelectedManipulator index.
		if (SelectedManipulator == IndexConstants::InvalidID)
		{
			HitVertexID = UMetaHumanCharacterEditorSubsystem::Get()->SelectFaceVertex(MetaHumanCharacter, LastWorldRay, HitVertex, HitNormal);			
		}

		// Update the manipulators hover state to red because it is potentially being deleted.
		for (int32 ManipulatorIndex = 0; ManipulatorIndex < ManipulatorComponents.Num(); ++ManipulatorIndex)
		{
			const bool bIsSelected = ManipulatorIndex == SelectedManipulator;
			// Some other UI indication for removing landmark would be suitable here.
			SetManipulatorMarkedState(ManipulatorIndex, bIsSelected);
		}
	}
	else
	{
		for (int32 ManipulatorIndex = 0; ManipulatorIndex < ManipulatorComponents.Num(); ++ManipulatorIndex)
		{
			SetManipulatorMarkedState(ManipulatorIndex, false);
		}
		CtrlToggledOnBeginDrag = false;
		HitVertexID = INDEX_NONE;
		Super::OnTick(InDeltaTime);
	}

	DebugVertices.Reset();
	if (CVarMHCharacterShowSculptingVertices.GetValueOnAnyThread())
	{
		DebugVertices = UMetaHumanCharacterEditorSubsystem::Get()->GetFaceState(MetaHumanCharacter)->Evaluate().Vertices;
		for (int32 Idx = 0; Idx < DebugVertices.Num(); ++Idx)
		{
			DebugVertices[Idx] = FVector3f(DebugVertices[Idx].X, DebugVertices[Idx].Z, DebugVertices[Idx].Y);
		}
	}
}

bool UMetaHumanCharacterEditorFaceSculptTool::HitTest(const FRay& InRay, FHitResult& OutHit)
{
	if (Super::HitTest(InRay, OutHit))
	{
		HitVertexID = INDEX_NONE;
		return true;
	}
	return (HitVertexID != INDEX_NONE);
}

void UMetaHumanCharacterEditorFaceSculptTool::OnBeginDrag(const FRay& InRay)
{
	CtrlToggledOnBeginDrag = GetCtrlToggle();

	if (!CtrlToggledOnBeginDrag)
	{
		Super::OnBeginDrag(InRay);
		return;
	}

	FHitResult HitResult;
	if (HitTest(InRay, HitResult))
	{
		// Stores the face state when the drag start to allow it to be undone while the tool is active
		MeshStateChangeTransactor->StoreBeginDragState(MetaHumanCharacter);
	}
}

void UMetaHumanCharacterEditorFaceSculptTool::OnUpdateDrag(const FRay& InRay)
{
	if (!CtrlToggledOnBeginDrag)
	{
		Super::OnUpdateDrag(InRay);
		return;
	}
}

void UMetaHumanCharacterEditorFaceSculptTool::OnEndDrag(const FRay& InRay)
{
	if (CtrlToggledOnBeginDrag)
	{
		if (SelectedManipulator != INDEX_NONE)
		{
			// First check if Manipulator is selected and remove it.
			if (ManipulatorComponents.IsValidIndex(SelectedManipulator))
			{
				GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>()->RemoveFaceLandmark(MetaHumanCharacter, SelectedManipulator);

				const TArray<FVector3f> ManipulatorPositions = GetManipulatorPositions();
				// Because of the symmetry it is possible that 2 landmarks are removed at the same time, so manipulators components will be reset an recreated.
				RecreateManipulators(ManipulatorPositions);
			}
		}
		else if (HitVertexID != INDEX_NONE)
		{
			GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>()->AddFaceLandmark(MetaHumanCharacter, HitVertexID);

			// Get the current number of landmarks since CreateManipulator changes the array
			const int32 NumLandmarks = ManipulatorComponents.Num();

			// Iterate over the newly added landmarks to create new manipulators
			const TArray<FVector3f> LandmarkPositions = GetManipulatorPositions();
			for (int32 NewLandmarkIndex = NumLandmarks; NewLandmarkIndex < LandmarkPositions.Num(); ++NewLandmarkIndex)
			{
				CreateManipulator(LandmarkPositions[NewLandmarkIndex]);
			}
		}
	}

	// After adding or removing a landmark the base class will create a command that can undo
	// the changes including adding or removing landmarks
	Super::OnEndDrag(InRay);
}

void UMetaHumanCharacterEditorFaceSculptTool::OnCancelDrag()
{
	SelectedManipulator = INDEX_NONE;
	HitVertexID = INDEX_NONE;
}

const FText UMetaHumanCharacterEditorFaceSculptTool::GetDescription() const
{
	return LOCTEXT("FaceSculptToolName", "Sculpt");
}

const FText UMetaHumanCharacterEditorFaceSculptTool::GetCommandChangeDescription() const
{
	return LOCTEXT("FaceSculptToolCommandChange", "Face Sculpt Tool");
}

const FText UMetaHumanCharacterEditorFaceSculptTool::GetCommandChangeIntermediateDescription() const
{
	if (CtrlToggledOnBeginDrag)
	{
		return LOCTEXT("FaceSculptToolCommandAddRemoveLandmarkChange", "Change Face Landmarks");
	}
	else
	{
		return LOCTEXT("FaceSculptToolCommandIntermediateChange", "Move Face Landmark");
	}
}

UStaticMesh* UMetaHumanCharacterEditorFaceSculptTool::GetManipulatorMesh() const
{
	UStaticMesh* SculptManipulatorMesh = nullptr;

	const UMetaHumanCharacterEditorSettings* Settings = GetDefault<UMetaHumanCharacterEditorSettings>();
	if (!Settings->SculptManipulatorMesh.IsNull())
	{
		SculptManipulatorMesh = Settings->SculptManipulatorMesh.LoadSynchronous();
	}
	else
	{
		// Fallback to a simple sphere
		SculptManipulatorMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Script/Engine.StaticMesh'/Engine/BasicShapes/Sphere.Sphere'"));
	}

	check(SculptManipulatorMesh);
	return SculptManipulatorMesh;
}

UMaterialInterface* UMetaHumanCharacterEditorFaceSculptTool::GetManipulatorMaterial() const
{
	UMaterialInterface* SculptManipulatorMaterial = nullptr;

	const UMetaHumanCharacterEditorSettings* Settings = GetDefault<UMetaHumanCharacterEditorSettings>();
	if (!Settings->SculptManipulatorMesh.IsNull())
	{
		SculptManipulatorMaterial = Settings->SculptManipulatorMesh->GetMaterial(0);
	}
	else
	{
		// Fallback to a simple material
		SculptManipulatorMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.Material'/" UE_PLUGIN_NAME "/Tools/M_MoveTool_Gizmo.M_MoveTool_Gizmo'"));
	}

	check(SculptManipulatorMaterial);
	return SculptManipulatorMaterial;
}

float UMetaHumanCharacterEditorFaceSculptTool::GetManipulatorScale() const
{
	const UMetaHumanCharacterEditorSettings* Settings = GetDefault<UMetaHumanCharacterEditorSettings>();
	const float GizmoScale = Settings->SculptManipulatorMesh.IsNull() ? 0.004f : 0.0017f;
	return GizmoScale * MeshEditingToolProperties->Size;
}

TArray<FVector3f> UMetaHumanCharacterEditorFaceSculptTool::GetManipulatorPositions()
{
	UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterEditorSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	return MetaHumanCharacterEditorSubsystem->GetFaceLandmarks(MetaHumanCharacter);
}

TArray<FVector3f> UMetaHumanCharacterEditorFaceSculptTool::TranslateManipulator(int32 InGizmoIndex, const FVector3f& InDelta)
{
	UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterEditorSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	TSharedRef<FMetaHumanCharacterIdentity::FState> BeginDragState = Cast<UFaceStateChangeTransactor>(MeshStateChangeTransactor.GetObject())->GetBeginDragState();
	return MetaHumanCharacterEditorSubsystem->TranslateFaceLandmark(MetaHumanCharacter, BeginDragState, SelectedManipulator, BeginDragMoveDelta * MeshEditingToolProperties->Speed, MeshEditingToolProperties->bSymmetricModeling);
}

// -----------------------------------------------------
// FaceBlendTool implementation ------------------------
// -----------------------------------------------------

void UMetaHumanCharacterEditorFaceBlendTool::InitStateChangeTransactor()
{
	UFaceStateChangeTransactor* FaceStateChangeTransactor = NewObject<UFaceStateChangeTransactor>(this);
	if (FaceStateChangeTransactor && FaceStateChangeTransactor->GetClass()->ImplementsInterface(UMeshStateChangeTransactorInterface::StaticClass()))
	{
		MeshStateChangeTransactor.SetInterface(Cast<IMeshStateChangeTransactorInterface>(FaceStateChangeTransactor));
		MeshStateChangeTransactor.SetObject(FaceStateChangeTransactor);
	}
}

void UMetaHumanCharacterEditorFaceBlendTool::Setup()
{
	Super::Setup();
	
	BlendProperties = NewObject<UMetaHumanCharacterEditorFaceBlendToolProperties>(this);
	AddToolPropertySource(BlendProperties);

	BlendProperties->RestoreProperties(this, GetCommandChangeDescription().ToString());

	UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	check(Character);

	BlendProperties->CopyFrom(Character->FaceEvaluationSettings);

	PreviousFaceEvaluationSettings = Character->FaceEvaluationSettings;

	// Bind to the ValueSet event of the Blend Properties to fill in the undo stack
	GetBlendToolProperties()->OnPropertyValueSetDelegate.BindWeakLambda(this, [this](const FPropertyChangedEvent& PropertyChangedEvent)
		{
			if (UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target))
			{
				// update the face settings only if they differ
				FMetaHumanCharacterFaceEvaluationSettings NewFaceEvaluationSettings = Character->FaceEvaluationSettings;
				GetBlendToolProperties()->CopyTo(NewFaceEvaluationSettings);

				if (Character->FaceEvaluationSettings == NewFaceEvaluationSettings)
				{
					return;
				}
				
				UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
				check(Subsystem);
				
				if ((PropertyChangedEvent.ChangeType & (EPropertyChangeType::ValueSet | EPropertyChangeType::ResetToDefault)) != 0u && ((PropertyChangedEvent.ChangeType & EPropertyChangeType::Interactive) == 0u))
				{
					Subsystem->CommitFaceEvaluationSettings(Character, NewFaceEvaluationSettings);

					FOnSettingsUpdateDelegate OnSettingsUpdateDelegate;
					OnSettingsUpdateDelegate.BindWeakLambda(this, [this](TWeakObjectPtr<UInteractiveToolManager> ToolManager, const FMetaHumanCharacterFaceEvaluationSettings& FaceEvaluationSettings)
						{
							UpdateFaceBlendToolProperties(ToolManager, FaceEvaluationSettings);
						});

					TUniquePtr<FMetaHumanCharacterEditorFaceEvaluationSettingsCommandChange> CommandChange = MakeUnique<FMetaHumanCharacterEditorFaceEvaluationSettingsCommandChange>(Character, PreviousFaceEvaluationSettings, OnSettingsUpdateDelegate, GetToolManager());
					GetToolManager()->GetContextTransactionsAPI()->AppendChange(Character, MoveTemp(CommandChange), LOCTEXT("FaceBlendToolCommandChange", "Face Blend Tool Vertex Delta"));
					PreviousFaceEvaluationSettings = NewFaceEvaluationSettings;
				}
				else
				{
					Subsystem->ApplyFaceEvaluationSettings(Character, NewFaceEvaluationSettings);
				}
			}
		});
}

void UMetaHumanCharacterEditorFaceBlendTool::UpdateFaceBlendToolProperties(TWeakObjectPtr<UInteractiveToolManager> ToolManager, const FMetaHumanCharacterFaceEvaluationSettings& FaceEvaluationSettings)
{
	if (ToolManager.IsValid())
	{
		if (UMetaHumanCharacterEditorFaceBlendTool* FaceBlendTool = Cast<UMetaHumanCharacterEditorFaceBlendTool>(ToolManager->GetActiveTool(EToolSide::Left)))
		{
			UMetaHumanCharacterEditorFaceBlendToolProperties* FaceBlendToolProperties = nullptr;
			if (FaceBlendTool->GetToolProperties().FindItemByClass<UMetaHumanCharacterEditorFaceBlendToolProperties>(&FaceBlendToolProperties))
			{
				FaceBlendToolProperties->CopyFrom(FaceEvaluationSettings);
				FaceBlendToolProperties->SilentUpdateWatched();

				// Restore the PreviousSkinSettings of the tool to what we are applying so that
				// new commands are created with the correct previous settings
				PreviousFaceEvaluationSettings = FaceEvaluationSettings;
			}
		}
	}
}

const FText UMetaHumanCharacterEditorFaceBlendTool::GetDescription() const
{
	return LOCTEXT("FaceBlendToolName", "Blend");
}

const FText UMetaHumanCharacterEditorFaceBlendTool::GetCommandChangeDescription() const
{
	return LOCTEXT("FaceBlendToolCommandChange", "Face Blend Tool");
}

const FText UMetaHumanCharacterEditorFaceBlendTool::GetCommandChangeIntermediateDescription() const
{ 
	return LOCTEXT("FaceBlendToolIntermediateCommandChange", "Move Face Blend Manipulator");
}

TArray<FVector3f> UMetaHumanCharacterEditorFaceBlendTool::GetManipulatorPositions()
{
	UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterEditorSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	return MetaHumanCharacterEditorSubsystem->GetFaceGizmos(MetaHumanCharacter);
}

TArray<FVector3f> UMetaHumanCharacterEditorFaceBlendTool::BlendPresets(int32 InManipulatorIndex, const TArray<float>& Weights)
{
	UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterEditorSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	TSharedRef<const FMetaHumanCharacterIdentity::FState> BeginDragState = Cast<UFaceStateChangeTransactor>(MeshStateChangeTransactor.GetObject())->GetBeginDragState();	
	const UMetaHumanCharacterEditorFaceBlendToolProperties* FaceBlendProperties = Cast<UMetaHumanCharacterEditorFaceBlendToolProperties>(BlendProperties);
	return MetaHumanCharacterEditorSubsystem->BlendFaceRegion(MetaHumanCharacter, InManipulatorIndex, BeginDragState, PresetStates, Weights, FaceBlendProperties->BlendOptions, FaceBlendProperties->bBlendSymmetrically);
}

void UMetaHumanCharacterEditorFaceBlendTool::AddMetaHumanCharacterPreset(UMetaHumanCharacter* InCharacterPreset, int32 InItemIndex)
{
	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	TSharedPtr<FMetaHumanCharacterIdentity::FState> PresetState = Subsystem->CopyFaceState(MetaHumanCharacter);
	PresetState->Deserialize(InCharacterPreset->GetFaceStateData());
	if (PresetStates.Num() <= InItemIndex)
	{
		PresetStates.AddDefaulted(InItemIndex - PresetStates.Num() + 1);
	}
	PresetStates[InItemIndex] = PresetState;
}

void UMetaHumanCharacterEditorFaceBlendTool::RemoveMetaHumanCharacterPreset(int32 InItemIndex)
{
	if (InItemIndex < PresetStates.Num())
	{
		PresetStates[InItemIndex].Reset();
	}
}

void UMetaHumanCharacterEditorFaceBlendTool::BlendToMetaHumanCharacterPreset(UMetaHumanCharacter* InCharacterPreset)
{
	MeshStateChangeTransactor->StoreBeginDragState(MetaHumanCharacter);

	UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterEditorSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	const UMetaHumanCharacterEditorFaceBlendToolProperties* FaceBlendProperties = Cast<UMetaHumanCharacterEditorFaceBlendToolProperties>(BlendProperties);
	TSharedPtr<const FMetaHumanCharacterIdentity::FState> InitState = MetaHumanCharacterEditorSubsystem->CopyFaceState(MetaHumanCharacter);
	TSharedPtr<FMetaHumanCharacterIdentity::FState> State = MetaHumanCharacterEditorSubsystem->CopyFaceState(MetaHumanCharacter);
	State->Deserialize(InCharacterPreset->GetFaceStateData());
	TArray<TSharedPtr<const FMetaHumanCharacterIdentity::FState>> States = { State };
	TArray<float> Weights = { 1.0f };
	TArray<FVector3f> ManipulatorPositions = MetaHumanCharacterEditorSubsystem->BlendFaceRegion(MetaHumanCharacter, -1, InitState, States, Weights, FaceBlendProperties->BlendOptions, /*bInBlendSymmetrically*/ true);
	UpdateManipulatorPositions(ManipulatorPositions);

	MeshStateChangeTransactor->CommitEndDragState(GetToolManager(), MetaHumanCharacter, GetCommandChangeIntermediateDescription());
}

#undef LOCTEXT_NAMESPACE

