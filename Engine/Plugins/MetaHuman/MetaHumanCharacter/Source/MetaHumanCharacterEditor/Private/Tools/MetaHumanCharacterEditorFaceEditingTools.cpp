// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorFaceEditingTools.h"
#include "MetaHumanCharacterEditorToolTargetUtil.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "MetaHumanCharacterEditorActor.h"
#include "MetaHumanCharacterEditorSettings.h"
#include "MetaHumanCharacterEditorLog.h"
#include "MetaHumanCharacter.h"
#include "TargetInterfaces/PrimitiveComponentBackedTarget.h"
#include "TargetInterfaces/MeshDescriptionProvider.h"
#include "TargetInterfaces/DynamicMeshProvider.h"
#include "DynamicMesh/MeshNormals.h"
#include "ToolTargetManager.h"
#include "InteractiveToolManager.h"
#include "InteractiveToolChange.h"
#include "InteractiveToolObjects.h"
#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "ModelingToolTargetUtil.h"
#include "Editor/EditorEngine.h"
#include "EditorViewportClient.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/StaticMesh.h"
#include "Collision.h"
#include "PrimitiveDrawingUtils.h"
#include "SceneView.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditor"

extern UNREALED_API UEditorEngine* GEditor;

/**
 * Face Tool Command change for undo/redo transactions.
 */
class FMetaHumanCharacterEditorFaceToolCommandChange : public FToolCommandChange
{
public:
	FMetaHumanCharacterEditorFaceToolCommandChange(
		TSharedRef<const FMetaHumanCharacterIdentity::FState> InOldState, 
		TNotNull<UMetaHumanCharacter*> InCharacter, 
		TNotNull<UInteractiveToolManager*> InToolManager)
		: OldState{ InOldState }
		, NewState{ GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>()->CopyFaceState(InCharacter) }
		, ToolManager{ InToolManager }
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

	virtual bool HasExpired(UObject* InObject) const override
	{
		// If the ToolManager is not valid anymore it means the asset editor was closed so mark the transaction as expired
		return !ToolManager.IsValid();
	}
	//~End FToolCommandChange interface

private:
	TSharedRef<const FMetaHumanCharacterIdentity::FState> OldState;
	TSharedRef<const FMetaHumanCharacterIdentity::FState> NewState;

	TWeakObjectPtr<UInteractiveToolManager> ToolManager;
};

bool UMetaHumanCharacterEditorFaceEditingToolBuilder::CanBuildTool(const FToolBuilderState& InSceneState) const
{
	const int32 NumTargets = InSceneState.TargetManager->CountSelectedAndTargetableWithPredicate(InSceneState, GetTargetRequirements(), [](UActorComponent& Component)
		{
			return Component.GetOwner()->Implements<UMetaHumanCharacterEditorActorInterface>();
		});

	// Restrict the tool to a single target
	return NumTargets == 1;
}

UInteractiveTool* UMetaHumanCharacterEditorFaceEditingToolBuilder::BuildTool(const FToolBuilderState& InSceneState) const
{
	UToolTarget* Target = InSceneState.TargetManager->BuildFirstSelectedTargetable(InSceneState, GetTargetRequirements());
	check(Target);

	switch (ToolType)
	{
		case EMetaHumanCharacterFaceEditingTool::Randomize:
		{
			UMetaHumanCharacterEditorRandomizeTool* RandomizeTool = NewObject<UMetaHumanCharacterEditorRandomizeTool>(InSceneState.ToolManager);
			RandomizeTool->SetTarget(Target);

			return RandomizeTool;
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
// RandomizeTool implementation ------------------------
// -----------------------------------------------------

void UMetaHumanCharacterEditorRandomizeToolProperties::RandomizeAction()
{
	GetTypedOuter<UMetaHumanCharacterEditorRandomizeTool>()->Randomize();
}

void UMetaHumanCharacterEditorRandomizeTool::Setup()
{
	Super::Setup();

	SetToolDisplayName(LOCTEXT("RandomizeToolName", "Randomize"));

	RandomizeProperties = NewObject<UMetaHumanCharacterEditorRandomizeToolProperties>(this);
	AddToolPropertySource(RandomizeProperties);

	RandomizeProperties->RestoreProperties(this);

	// This is actually the call to Randomize button.
	UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	check(MetaHumanCharacter);

	// Save the original state to restored in case the tool is cancelled
	const UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	OriginalState = Subsystem->CopyFaceState(MetaHumanCharacter);

	RandomizeProperties->WatchProperty(RandomizeProperties->Magnitude, [this](float)
									   {
											Randomize();
									   });
}

void UMetaHumanCharacterEditorRandomizeTool::Shutdown(EToolShutdownType InShutdownType)
{
	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();

	UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	check(MetaHumanCharacter);

	RandomizeProperties->SaveProperties(this);

	// If BeginRandomizeState is valid it means the user has made some changes so we create a transaction
	// that can be reversed
	if (BeginRandomizeState.IsValid())
	{
		if (InShutdownType == EToolShutdownType::Accept)
		{
			Subsystem->CommitFaceState(MetaHumanCharacter, Subsystem->GetFaceState(MetaHumanCharacter));
		}
		else
		{
			// When canceling no need to create command change, just apply the previous state.
			Subsystem->CommitFaceState(MetaHumanCharacter, OriginalState.ToSharedRef());
		}

		const FText CommandChangeDescription = FText::Format(LOCTEXT("FaceRandomizerCommandChangeUndo", "{0} Randomize Face Tool"),
															 UEnum::GetDisplayValueAsText(InShutdownType));

		TUniquePtr<FMetaHumanCharacterEditorFaceToolCommandChange> CommandChange = MakeUnique<FMetaHumanCharacterEditorFaceToolCommandChange>(BeginRandomizeState.ToSharedRef(), MetaHumanCharacter, GetToolManager());
		GetToolManager()->GetContextTransactionsAPI()->AppendChange(MetaHumanCharacter, MoveTemp(CommandChange), CommandChangeDescription);
	}
}

void UMetaHumanCharacterEditorRandomizeTool::Randomize()
{
	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();

	UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	check(MetaHumanCharacter);

	BeginRandomizeState = Subsystem->CopyFaceState(MetaHumanCharacter);

	Subsystem->RandomizeCharacterFace(MetaHumanCharacter, RandomizeProperties->Magnitude);

	TUniquePtr<FMetaHumanCharacterEditorFaceToolCommandChange> CommandChange = MakeUnique<FMetaHumanCharacterEditorFaceToolCommandChange>(BeginRandomizeState.ToSharedRef(), MetaHumanCharacter, GetToolManager());
	GetToolManager()->GetContextTransactionsAPI()->AppendChange(MetaHumanCharacter, MoveTemp(CommandChange), LOCTEXT("FaceRandomizerCommandChange", "Randomize Face"));
}

// -----------------------------------------------------
// FaceEditingTool base implementation -----------------
// -----------------------------------------------------

bool UMetaHumanCharacterEditorFaceEditingTool::HitTest(const FRay& InRay, FHitResult& OutHit)
{
	const FVector StartPoint = InRay.Origin;
	const FVector EndPoint = InRay.PointAt(HALF_WORLD_MAX);

	SelectedManipulator = INDEX_NONE;

	// Simple loop to test if one of the manipulators was hit by the mouse
	for (int32 ManipulatorIndex = 0; ManipulatorIndex < ManipulatorComponents.Num(); ++ManipulatorIndex)
	{
		UStaticMeshComponent* ManipulatorComponent = ManipulatorComponents[ManipulatorIndex];

		const bool bTraceComplex = false;
		if (ManipulatorComponent->LineTraceComponent(OutHit, StartPoint, EndPoint, FCollisionQueryParams(SCENE_QUERY_STAT(HitTest), bTraceComplex)))
		{
			// Store the index of the manipulator that was hit and the hit distance, which is
			// used to calculate the movement delta of the gizmo translation
			SelectedManipulator = ManipulatorIndex;
			break;
		}
	}

	// Return a hit if a manipulator was selected
	return SelectedManipulator != INDEX_NONE;
}

void UMetaHumanCharacterEditorFaceEditingTool::Setup()
{
	Super::Setup();

	SetToolDisplayName(GetDescription());

	FaceEditingToolProperties = NewObject<UMetaHumanCharacterEditorFaceEditingToolProperties>(this);
	AddToolPropertySource(FaceEditingToolProperties);

	FaceEditingToolProperties->RestoreProperties(this, GetCommandChangeDescription().ToString());

	FaceEditingToolProperties->WatchProperty(FaceEditingToolProperties->Size,
											 [this](float)
											 {
												UpdateManipulatorsScale();
											 });

	// Store the Actor
	MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);

	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	Subsystem->OnFaceStateChanged(MetaHumanCharacter).AddWeakLambda(this, [this]
	{
		const TArray<FVector3f> Positions = GetManipulatorPositions();
		if (ManipulatorComponents.Num() != Positions.Num())
		{
			// This can occur when landmarks are removed and then the user cancels.
			RecreateManipulators(Positions);
		}
		else
		{
			UpdateManipulatorPositions(Positions);
		}
	});

	// Backup the current state so it can be reverted if the tool is cancelled
	OriginalState = Subsystem->CopyFaceState(MetaHumanCharacter);

	// Spawn an actor used as a container for the manipulator components
	ManipulatorsActor = GetTargetWorld()->SpawnActor<AInternalToolFrameworkActor>(FVector::ZeroVector, FRotator::ZeroRotator);

	const TArray<FVector3f> ManipulatorPositions = GetManipulatorPositions();
	for (const FVector3f& ManipulatorPosition : ManipulatorPositions)
	{
		CreateManipulator(ManipulatorPosition);
	}
}

void UMetaHumanCharacterEditorFaceEditingTool::CreateManipulator(const FVector3f& InPosition)
{
	// Load the mesh to be used as the manipulation landmark
	UStaticMesh* ManipulatorMesh  = GetManipulatorMesh();
	check(ManipulatorMesh );

	// Use different material for landmarks
	UMaterialInterface* ManipulatorMaterial = GetManipulatorMaterial();
	check(ManipulatorMaterial);

	const float GizmoScale = GetManipulatorScale();

	UStaticMeshComponent* ManipulatorComponent = NewObject<UStaticMeshComponent>(ManipulatorsActor);
	ManipulatorComponent->SetStaticMesh(ManipulatorMesh );
	ManipulatorComponent->SetWorldScale3D(FVector{ GizmoScale * FaceEditingToolProperties->Size });
	ManipulatorComponent->SetWorldLocation(FVector{ InPosition });
	ManipulatorComponent->SetCastShadow(false);
	ManipulatorComponent->SetupAttachment(ManipulatorsActor->GetRootComponent());
	ManipulatorComponent->CreateAndSetMaterialInstanceDynamicFromMaterial(0, ManipulatorMaterial);
	ManipulatorComponent->RegisterComponent();

	ManipulatorComponents.Add(ManipulatorComponent);
}

void UMetaHumanCharacterEditorFaceEditingTool::RecreateManipulators(const TArray<FVector3f>& InManipulatorPositions)
{
	if (ManipulatorsActor)
	{
		for (UStaticMeshComponent* ManipulatorComponent : ManipulatorComponents)
		{
			if (ManipulatorComponent)
			{
				ManipulatorComponent->UnregisterComponent();
				ManipulatorComponent->DestroyComponent();
			}
		}
		ManipulatorComponents.Empty();

		for (const FVector3f& LandmarkPosition : InManipulatorPositions)
		{
			CreateManipulator(LandmarkPosition);
		}
	}
}

void UMetaHumanCharacterEditorFaceEditingTool::UpdateManipulatorPositions(const TArray<FVector3f>& InPositions)
{
	// Update the UI manipulator positions to reflect the changes in the model
	for (int32 ManipulatorIndex = 0; ManipulatorIndex < InPositions.Num(); ++ManipulatorIndex)
	{
		// Check if the index is valid here. It should always be since the number of regions is fixed
		check(ManipulatorComponents.IsValidIndex(ManipulatorIndex));

		ManipulatorComponents[ManipulatorIndex]->SetWorldLocation(FVector(InPositions[ManipulatorIndex]));
	}
}

void UMetaHumanCharacterEditorFaceEditingTool::UpdateManipulatorsScale()
{
	for (UStaticMeshComponent* Component : ManipulatorComponents)
	{
		Component->SetWorldScale3D(FVector{ GetManipulatorScale() * FaceEditingToolProperties->Size });
	}
}

void UMetaHumanCharacterEditorFaceEditingTool::Shutdown(EToolShutdownType InShutdownType)
{
	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();

	UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	check(Character);

	FaceEditingToolProperties->SaveProperties(this, GetCommandChangeDescription().ToString());

	// If BeginDragState is valid it means the user has made some changes so we create a transaction
	// that can be reversed
	if (BeginDragState.IsValid())
	{
		if (InShutdownType == EToolShutdownType::Accept)
		{
			Subsystem->CommitFaceState(Character, Subsystem->GetFaceState(MetaHumanCharacter));
		}
		else if (InShutdownType == EToolShutdownType::Cancel)
		{
			Subsystem->CommitFaceState(Character, OriginalState.ToSharedRef());
		}

		const FText CommandChangeDescription = FText::Format(LOCTEXT("FaceEditingCommandChangeTransaction", "{0} {1}"),
															 UEnum::GetDisplayValueAsText(InShutdownType),
															 GetCommandChangeDescription());

		// Creates a command change that allows the user to revert back the state
		TUniquePtr<FMetaHumanCharacterEditorFaceToolCommandChange> CommandChange = MakeUnique<FMetaHumanCharacterEditorFaceToolCommandChange>(BeginDragState.ToSharedRef(), MetaHumanCharacter, GetToolManager());
		GetToolManager()->GetContextTransactionsAPI()->AppendChange(Character, MoveTemp(CommandChange), CommandChangeDescription);
	}

	if (ManipulatorsActor != nullptr)
	{
		ManipulatorsActor->Destroy();
		ManipulatorsActor = nullptr;
	}
}

void UMetaHumanCharacterEditorFaceEditingTool::OnTick(float InDeltaTime)
{
	// Update the manipulators hover state
	for (int32 ManipulatorIndex = 0; ManipulatorIndex < ManipulatorComponents.Num(); ++ManipulatorIndex)
	{
		const bool bIsSelected = ManipulatorIndex == SelectedManipulator;
		SetManipulatorHoverState(ManipulatorIndex, bIsSelected);
	}

	if (!PendingMoveDelta.IsZero() && SelectedManipulator != INDEX_NONE)
	{
		BeginDragMoveDelta += PendingMoveDelta;

		// Translate the manipulator and Update the Face Mesh
		const TArray<FVector3f> ManipulatorPositions = TranslateManipulator(SelectedManipulator, PendingMoveDelta);

		UpdateManipulatorPositions(ManipulatorPositions);

		PendingMoveDelta = FVector3f::ZeroVector;
	}
}

void UMetaHumanCharacterEditorFaceEditingTool::OnClickPress(const FInputDeviceRay& InClickPos)
{
	Super::OnClickPress(InClickPos);

	// Store the initial pixel position that the user clicked
	OldPixelPos = InClickPos.ScreenPosition;
}

void UMetaHumanCharacterEditorFaceEditingTool::OnClickDrag(const FInputDeviceRay& InDragPos)
{
	// Store the new pixel position to be used in OnUpdateDrag
	NewPixelPos = InDragPos.ScreenPosition;

	// This will call OnUpdateDrag where the marker movement delta is calculated
	Super::OnClickDrag(InDragPos);

	// Update the pixel position
	OldPixelPos = NewPixelPos;
}

void UMetaHumanCharacterEditorFaceEditingTool::OnBeginDrag(const FRay& InRay)
{
	check(SelectedManipulator != INDEX_NONE);
	SetManipulatorDragState(SelectedManipulator, true);

	// Stores the face state when the drag start to allow it to be undone while the tool is active
	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	BeginDragState = Subsystem->CopyFaceState(MetaHumanCharacter);
	BeginDragMoveDelta = FVector3f::ZeroVector;
	PendingMoveDelta = FVector3f::ZeroVector;

	if (FaceEditingToolProperties->bHideWhileDragging)
	{
		for (int32 ManipulatorIndex = 0; ManipulatorIndex < ManipulatorComponents.Num(); ++ManipulatorIndex)
		{
			const bool bIsSelected = ManipulatorIndex == SelectedManipulator;
			ManipulatorComponents[ManipulatorIndex]->SetVisibility(bIsSelected);
		}
	}
}

void UMetaHumanCharacterEditorFaceEditingTool::OnUpdateDrag(const FRay& InRay)
{
	if (SelectedManipulator != INDEX_NONE && ManipulatorComponents.IsValidIndex(SelectedManipulator))
	{
		UStaticMeshComponent* ManipulatorComponent = ManipulatorComponents[SelectedManipulator];
		const FVector ManipulatorLocation = ManipulatorComponent->GetComponentLocation();
		SetManipulatorDragState(SelectedManipulator, true);

		// FSceneView is the struct that contains all the information about viewport.
		// It allows access the underlying matrices used for projection math. Note
		// that FSceneView objects are destroyed when owner FSceneViewFamilyContext
		// goes out of scope

		WithSceneView([this, &ManipulatorLocation](FSceneView* View)
					  {
						  // Calculates the delta to move a manipulator. The main idea is to calculate the
						  // delta in screen space and then project the delta back to the world in order
						  // to move the manipulator in screen space

						  // Projects the Marker location to screen space and performs the homogeneous division
						  // This divides XYZ by W but keeps W unchanged
						  const FPlane ManipScreenPos = View->Project(ManipulatorLocation);

						  // Converts the pixel locations to screen space and apply the perspective depth W
						  // of the marker location so that when unprojected they will have the same depth
						  FVector4 OldScreenPos = View->PixelToScreen(OldPixelPos.X, OldPixelPos.Y, ManipScreenPos.Z);
						  FVector4 NewScreenPos = View->PixelToScreen(NewPixelPos.X, NewPixelPos.Y, ManipScreenPos.Z);

						  OldScreenPos *= ManipScreenPos.W;
						  NewScreenPos *= ManipScreenPos.W;

						  // Project the screen positions back world
						  const FVector4 ProjectedOldPos = View->ScreenToWorld(OldScreenPos);
						  const FVector4 ProjectedNewPos = View->ScreenToWorld(NewScreenPos);

						  // Calculate the delta movement in world space
						  const FVector WorldDelta = ProjectedNewPos - ProjectedOldPos;

						  // Accumulate the calculated delta since multiple drag updates can happen between ticks
						  PendingMoveDelta += FVector3f(WorldDelta);
					  });
	}
}

void UMetaHumanCharacterEditorFaceEditingTool::OnEndDrag(const FRay& InRay)
{
	if (ManipulatorComponents.IsValidIndex(SelectedManipulator))
	{
		SetManipulatorDragState(SelectedManipulator, false);
		SelectedManipulator = INDEX_NONE;
	}

	// Restore the visibility of all manipulators
	for (int32 ManipulatorIndex = 0; ManipulatorIndex < ManipulatorComponents.Num(); ++ManipulatorIndex)
	{
		ManipulatorComponents[ManipulatorIndex]->SetVisibility(true);
	}

	// Reset the pending move delta to avoid OnTick moving manipulators that were not selected in BeginDrag
	PendingMoveDelta = FVector3f::ZeroVector;

	TUniquePtr<FMetaHumanCharacterEditorFaceToolCommandChange> CommandChange = MakeUnique<FMetaHumanCharacterEditorFaceToolCommandChange>(
		BeginDragState.ToSharedRef(), 
		MetaHumanCharacter, 
		GetToolManager());

	GetToolManager()->GetContextTransactionsAPI()->AppendChange(MetaHumanCharacter, MoveTemp(CommandChange), GetCommandChangeIntermediateDescription());
}

void UMetaHumanCharacterEditorFaceEditingTool::SetManipulatorDragState(int32 InManipulatorIndex, bool bInIsDragging)
{
	check(ManipulatorComponents.IsValidIndex(InManipulatorIndex));
	UMaterialInstanceDynamic* ManipulatorMaterialInstance = CastChecked<UMaterialInstanceDynamic>(ManipulatorComponents[InManipulatorIndex]->GetMaterial(0));
	ManipulatorMaterialInstance->SetScalarParameterValue(TEXT("Drag"), bInIsDragging ? 1.0f : 0.0f);
}

void UMetaHumanCharacterEditorFaceEditingTool::SetManipulatorHoverState(int32 InManipulatorIndex, bool bInIsHovering)
{
	check(ManipulatorComponents.IsValidIndex(InManipulatorIndex));
	UMaterialInstanceDynamic* ManipulatorMaterialInstance = CastChecked<UMaterialInstanceDynamic>(ManipulatorComponents[InManipulatorIndex]->GetMaterial(0));
	ManipulatorMaterialInstance->SetScalarParameterValue(TEXT("Hover"), bInIsHovering ? 1.0f : 0.0f);
}

const FText UMetaHumanCharacterEditorFaceEditingTool::GetDescription() const
{
	return LOCTEXT("BaseFaceEditingTool", "Face Editing");
}

void UMetaHumanCharacterEditorFaceEditingTool::WithSceneView(TFunction<void(FSceneView*)> InCallback) const
{
	FViewport* Viewport = GetToolManager()->GetContextQueriesAPI()->GetFocusedViewport();
	FEditorViewportClient* ViewportClient = static_cast<FEditorViewportClient*>(Viewport->GetClient());

	FSceneViewFamily::ConstructionValues SceneViewFamilyArgs(Viewport,
															 ViewportClient->GetScene(),
															 ViewportClient->EngineShowFlags);
	SceneViewFamilyArgs.SetRealtimeUpdate(ViewportClient->IsRealtime());
	FSceneViewFamilyContext ViewFamily(SceneViewFamilyArgs);

	FSceneView* View = ViewportClient->CalcSceneView(&ViewFamily);
	InCallback(View);
}

// -----------------------------------------------------
// FaceMoveTool implementation -------------------------
// -----------------------------------------------------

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
	return LOCTEXT("FaceSculptToolIntermediateCommandChange", "Move Face Gizmo");
}

UStaticMesh* UMetaHumanCharacterEditorFaceMoveTool::GetManipulatorMesh() const
{
	return LoadObject<UStaticMesh>(nullptr, TEXT("/Script/Engine.StaticMesh'/Engine/BasicShapes/Sphere.Sphere'"));
}

UMaterialInterface* UMetaHumanCharacterEditorFaceMoveTool::GetManipulatorMaterial() const
{
	return LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.Material'/" UE_PLUGIN_NAME "/Tools/M_MoveTool_Gizmo.M_MoveTool_Gizmo'"));
}

float UMetaHumanCharacterEditorFaceMoveTool::GetManipulatorScale() const
{
	const float GizmoScale = 0.008f;
	return GizmoScale;
}

TArray<FVector3f> UMetaHumanCharacterEditorFaceMoveTool::GetManipulatorPositions()
{
	UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterEditorSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	return MetaHumanCharacterEditorSubsystem->GetFaceGizmos(MetaHumanCharacter);
}

TArray<FVector3f> UMetaHumanCharacterEditorFaceMoveTool::TranslateManipulator(int32 InGizmoIndex, const FVector3f& InDelta)
{
	UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterEditorSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	return MetaHumanCharacterEditorSubsystem->TranslateFaceGizmo(MetaHumanCharacter, BeginDragState.ToSharedRef(), SelectedManipulator, BeginDragMoveDelta);
}

// -----------------------------------------------------
// FaceSculptTool implementation -----------------------
// -----------------------------------------------------

void UMetaHumanCharacterEditorFaceSculptTool::Render(IToolsContextRenderAPI* InRenderAPI)
{
	Super::Render(InRenderAPI);

	if (FPrimitiveDrawInterface* PDI = InRenderAPI->GetPrimitiveDrawInterface())
	{
		// See if there is a better way to check if FHitResult is valid
		if (CurrentHitResult.MyItem != IndexConstants::InvalidID)
		{
			// TODO: Extent this to allow the user to set these properties using UInteractiveToolPropertySet's
			const FVector StartPoint = CurrentHitResult.ImpactPoint;
			const FVector EndPoint = StartPoint + CurrentHitResult.Normal * 5.0f;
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
	}
}

void UMetaHumanCharacterEditorFaceSculptTool::OnTick(float InDeltaTime)
{
	if (!GetCtrlToggle())
	{
		CtrlToggledOnBeginDrag = false;
		BaseMesh.Clear();
		Super::OnTick(InDeltaTime);
		return;
	}

	// Update the manipulators hover state to red because it is potentially being deleted.
	for (int32 ManipulatorIndex = 0; ManipulatorIndex < ManipulatorComponents.Num(); ++ManipulatorIndex)
	{
		const bool bIsSelected = ManipulatorIndex == SelectedManipulator;
		// TODO: We are setting drag state on hover because the red color indicates deletion.
		// Some other UI indication for removing landmark would be suitable here.
		SetManipulatorDragState(ManipulatorIndex, bIsSelected);
	}
}

bool UMetaHumanCharacterEditorFaceSculptTool::HitTest(const FRay& InRay, FHitResult& OutHit)
{
	CurrentHitResult.Reset();

	if (Super::HitTest(InRay, OutHit))
	{
		return true;
	}

	// if not hold Ctrl there is no need to check for collisions against the mesh
	if (GetCtrlToggle())
	{
		// Superclass detects if the manipulator is being hit, and updates the SelectedManipulator index.
		if (SelectedManipulator == IndexConstants::InvalidID)
		{
			if (BaseMesh.VertexCount() == 0)
			{
				const double CurrentTime = FPlatformTime::Seconds();
				// initialize from LOD-0 MeshDescription
				FGetMeshParameters GetMeshParams;
				GetMeshParams.bWantMeshTangents = true;
				BaseMesh = UE::ToolTarget::GetDynamicMeshCopy(Target, GetMeshParams);

				// Initialize the octree used for collision detection
				const bool bParallel = true;
				UE::Geometry::FAxisAlignedBox3d Bounds = BaseMesh.GetBounds(bParallel);
				Octree.RootDimension = Bounds.MaxDim() / 2.0;
				Octree.SetMaxTreeDepth(8);
				Octree.Initialize(&BaseMesh);
			}

			const int32 HitTriangleId = Octree.FindNearestHitObject(InRay);
			if (HitTriangleId != IndexConstants::InvalidID)
			{
				UE::Geometry::FTriangle3d Triangle;
				BaseMesh.GetTriVertices(HitTriangleId, Triangle.V[0], Triangle.V[1], Triangle.V[2]);
				UE::Geometry::FIntrRay3Triangle3d Query(InRay, Triangle);
				Query.Find();

				// Find vertex nearest to the impact point.
				const FVector3d ImpactPoint(CurrentHitResult.ImpactPoint);

				const UE::Geometry::FIndex3i& TriangleIndices = BaseMesh.GetTriangleRef(HitTriangleId);

				const int32 ClosestTriangleIndex = FMathd::Min3Index(
					UE::Geometry::DistanceSquared(ImpactPoint, BaseMesh.GetVertex(TriangleIndices[0])),
					UE::Geometry::DistanceSquared(ImpactPoint, BaseMesh.GetVertex(TriangleIndices[1])),
					UE::Geometry::DistanceSquared(ImpactPoint, BaseMesh.GetVertex(TriangleIndices[2])));
				const int32 ClosestVertexIndex = TriangleIndices[ClosestTriangleIndex];

				const FVector ClosestVertexPosition = BaseMesh.GetVertex(ClosestVertexIndex);

				OutHit.FaceIndex = HitTriangleId;
				OutHit.Distance = FVector::Distance(InRay.Origin, ClosestVertexPosition);
				OutHit.Normal = UE::Geometry::FMeshNormals::ComputeVertexNormal(BaseMesh, ClosestVertexIndex);
				OutHit.ImpactPoint = ClosestVertexPosition;
				OutHit.MyItem = ClosestVertexIndex;

				CurrentHitResult = OutHit;

				return true;
			}
		}
	}

	return false;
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
		BeginDragState = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>()->CopyFaceState(MetaHumanCharacter);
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
		else if (CurrentHitResult.MyItem != IndexConstants::InvalidID && CurrentHitResult.FaceIndex != IndexConstants::InvalidID)
		{
			GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>()->AddFaceLandmark(MetaHumanCharacter, CurrentHitResult.MyItem);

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
	CurrentHitResult.Reset();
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
	const float GizmoScale = Settings->SculptManipulatorMesh.IsNull() ? 0.004f : 0.001f;
	return GizmoScale * FaceEditingToolProperties->Size;
}

TArray<FVector3f> UMetaHumanCharacterEditorFaceSculptTool::GetManipulatorPositions()
{
	UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterEditorSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	return MetaHumanCharacterEditorSubsystem->GetFaceLandmarks(MetaHumanCharacter);
}

TArray<FVector3f> UMetaHumanCharacterEditorFaceSculptTool::TranslateManipulator(int32 InGizmoIndex, const FVector3f& InDelta)
{
	UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterEditorSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	return MetaHumanCharacterEditorSubsystem->TranslateFaceLandmark(MetaHumanCharacter, BeginDragState.ToSharedRef(), SelectedManipulator, BeginDragMoveDelta);
}

// -----------------------------------------------------
// FaceBlendTool implementation ------------------------
// -----------------------------------------------------

void UMetaHumanCharacterEditorFaceBlendTool::Setup()
{
	Super::Setup();
	BlendProperties = NewObject<UMetaHumanCharacterEditorFaceBlendToolProperties>(this);
	AddToolPropertySource(BlendProperties);

	BlendProperties->RestoreProperties(this, GetCommandChangeDescription().ToString());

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
	return LOCTEXT("FaceBlendToolIntermediateCommandChange", "Move Face Bled Manipulator");
}

TArray<FVector3f> UMetaHumanCharacterEditorFaceBlendTool::GetManipulatorPositions()
{
	return Super::GetManipulatorPositions();
}

UStaticMesh* UMetaHumanCharacterEditorFaceBlendTool::GetManipulatorMesh() const
{
	return LoadObject<UStaticMesh>(nullptr, TEXT("/Script/Engine.StaticMesh'/" UE_PLUGIN_NAME "/Tools/SM_Blend_Gizmo.SM_Blend_Gizmo'"));
}

float UMetaHumanCharacterEditorFaceBlendTool::GetManipulatorScale() const
{
	return 0.002;
}

UMaterialInterface* UMetaHumanCharacterEditorFaceBlendTool::GetManipulatorMaterial() const
{
	return LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.Material'/" UE_PLUGIN_NAME "/Tools/MI_BlendTool_Gizmo.MI_BlendTool_Gizmo'"));
}

TArray<FVector3f> UMetaHumanCharacterEditorFaceBlendTool::TranslateManipulator(int32 InGizmoIndex, const FVector3f& InDelta)
{
	if (SelectedManipulator != INDEX_NONE && ManipulatorComponents.IsValidIndex(SelectedManipulator))
	{
		UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterEditorSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
		TArray<float> Weights;
		if (CalculateWeights(ManipulatorComponents[SelectedManipulator]->GetComponentLocation(), PresetItemPositions, Weights))
		{
			int32 GizmoIndex = BlendProperties->bBlendAllRegions ? INDEX_NONE : InGizmoIndex;
			// Update materials in preset items based on weight
			return MetaHumanCharacterEditorSubsystem->BlendFaceRegion(MetaHumanCharacter, GizmoIndex, BeginDragState, PresetStates, Weights);
		}
	}
	return {};
}

bool UMetaHumanCharacterEditorFaceBlendTool::CalculateWeights(const FVector& InputPosition, const TArray<FVector>& Targets, TArray<float>& OutResult)
{
	const int32 TargetsCount = Targets.Num();

	// At least 2 targets are needed because we are ignoring the center (origin) point.
	if (TargetsCount <= 1)
	{
		return false;
	}

	// Clear result
	OutResult.Empty();
	OutResult.AddZeroed(TargetsCount - 1);

	// RBF setup
	FRBFParams RBFParams;
	RBFParams.SolverType = ERBFSolverType::Interpolative;
	RBFParams.bAutomaticRadius = true;
	RBFParams.TargetDimensions = 3;
	RBFParams.NormalizeMethod = ERBFNormalizeMethod::AlwaysNormalize;
	RBFParams.DistanceMethod = ERBFDistanceMethod::Euclidean;
	RBFParams.Function = ERBFFunctionType::Gaussian;

	// Setup input point from mouse position in mini rig space.
	FRBFEntry Input;
	Input.AddFromVector(InputPosition);

	// Setup RBF targets from current MiniRig.
	TArray<FRBFTarget> RBFTargets;
	RBFTargets.AddZeroed(TargetsCount);

	for (int32 ItemIndex = 0; ItemIndex < TargetsCount; ItemIndex++)
	{
		FRBFTarget& RBFTarget = RBFTargets[ItemIndex];
		RBFTarget.AddFromVector(Targets[ItemIndex]);
		RBFTarget.DistanceMethod = RBFParams.DistanceMethod;
		RBFTarget.FunctionType = RBFParams.Function;
		RBFTarget.ScaleFactor = 1.0f;
	}

	// Resulting weights of the RBF
	TArray<FRBFOutputWeight> OutputRBFWeights;

	// FRBFSolver uses FMemStack and we are calling from outside the scope of a world's tick, so we need to create a
	// scoped FMemMark to clean up any FMemStack allocations made by the code below.
	FMemMark Mark(FMemStack::Get());

	// Initialise the solver for our targets
	TSharedPtr<const FRBFSolverData> RBFSolverData = FRBFSolver::InitSolver(RBFParams, RBFTargets);
	check(FRBFSolver::IsSolverDataValid(*RBFSolverData, RBFParams, RBFTargets));

	// Solve RBF to get Catalog item weights.
	FRBFSolver::Solve(*RBFSolverData, RBFParams, RBFTargets, Input, OutputRBFWeights);

	// Weight buffer needs to be recalculated
	for (int32 ItemIndex = 1; ItemIndex < TargetsCount; ItemIndex++)
	{
		FRBFOutputWeight Weight = FRBFOutputWeight(ItemIndex, 0.0f);

		for (int32 i = 0; i < OutputRBFWeights.Num(); i++)
		{
			if (OutputRBFWeights[i].TargetIndex == ItemIndex)
			{
				Weight = OutputRBFWeights[i];
				break;
			}
		}

		// Update weight buffer for targets, ignoring center point
		OutResult[ItemIndex - 1] = Weight.TargetWeight;
	}

	return true;
}

float UMetaHumanCharacterEditorFaceBlendTool::GetAncestryCircleRadius() const
{
	return 3.f;
}

UMaterialInterface* UMetaHumanCharacterEditorFaceBlendTool::GetManipulatorDragHandleMaterial() const
{
	return LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.Material'/" UE_PLUGIN_NAME "/Tools/MI_CatalogHandler.MI_CatalogHandler'"));
}

void UMetaHumanCharacterEditorFaceBlendTool::SetWeightOnPresetMaterials()
{
	for(uint16 i = 0 ; i < 4 ; i++)
	{
		// README: This wasn't working well when I used blend weights for some reason, may be something to investigate
		float HandlerToItemDistance = FVector::Dist(ManipulatorComponents[SelectedManipulator]->GetComponentLocation(), PresetItemComponents[i]->GetComponentLocation());
		float NormalizedDistance = FMath::Clamp(HandlerToItemDistance / GetAncestryCircleRadius() , 0.f, 1.f);

		UMaterialInstanceDynamic* ManipulatorMaterialInstance = CastChecked<UMaterialInstanceDynamic>(PresetItemComponents[i]->GetMaterial(0));
		ManipulatorMaterialInstance->SetScalarParameterValue(TEXT("Weight"), 1.f - NormalizedDistance);
	}
}

UStaticMesh* UMetaHumanCharacterEditorFaceBlendTool::GetManipulatorDragHandleMesh() const
{
	return LoadObject<UStaticMesh>(nullptr, TEXT("/Script/Engine.StaticMesh'/" UE_PLUGIN_NAME "/Tools/SM_BlendTool_Handler.SM_BlendTool_Handler'"));
}

void UMetaHumanCharacterEditorFaceBlendTool::OnBeginDrag(const FRay& InRay)
{
	// Spawn preset widget components.
	UStaticMesh* ManipulatorMesh = GetManipulatorMesh();
	check(ManipulatorMesh);
	// Use different material for landmarks
	UMaterialInterface* ManipulatorMaterial = GetManipulatorMaterial();
	check(ManipulatorMaterial);
	UStaticMeshComponent* ManipulatorComponent = ManipulatorComponents[SelectedManipulator];
	const float GizmoScale = GetManipulatorScale();

	const FVector OriginalPosition = ManipulatorComponent->GetComponentLocation();
	UStaticMesh* AncestoryPlaneMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Script/Engine.StaticMesh'/" UE_PLUGIN_NAME "/Tools/SM_BlendTool_AncestryCircle.SM_BlendTool_AncestryCircle'"));
	UStaticMesh* ItemMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Script/Engine.StaticMesh'/" UE_PLUGIN_NAME "/Tools/SM_BlendTool_Item.SM_BlendTool_Item'"));
	UMaterialInterface* ItemMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.Material'/" UE_PLUGIN_NAME "/Tools/MI_CatalogItem.MI_CatalogItem'"));
	check(AncestoryPlaneMesh);
	check(ItemMesh);

	ManipulatorComponents[SelectedManipulator]->SetStaticMesh(GetManipulatorDragHandleMesh());
	ManipulatorComponents[SelectedManipulator]->CreateAndSetMaterialInstanceDynamicFromMaterial(0, GetManipulatorDragHandleMaterial());

	// SelectedManipulatorComponent->SEtStaticMaesh and SetMaterial
	// Create Ancestry circle with central item
	AncestryCircleComponent = NewObject<UStaticMeshComponent>(ManipulatorsActor);
	AncestryCircleComponent->SetStaticMesh(AncestoryPlaneMesh);
	AncestryCircleComponent->SetWorldScale3D(FVector{ GizmoScale * FaceEditingToolProperties->Size } *10);
	AncestryCircleComponent->SetWorldLocation(OriginalPosition);
	AncestryCircleComponent->SetupAttachment(ManipulatorsActor->GetRootComponent());
	AncestryCircleComponent->RegisterComponent();

	CreatePresetItem(ItemMesh, GizmoScale, OriginalPosition, ItemMaterial);

	// Calculate the offsets of meshes on Camera-Facing plane
	FViewport* Viewport = GetToolManager()->GetContextQueriesAPI()->GetFocusedViewport();
	FEditorViewportClient* ViewportClient = static_cast<FEditorViewportClient*>(Viewport->GetClient());

	check(ViewportClient);

	const FRotator CameraRot = ViewportClient->GetViewRotation();

	const FVector CameraForward = CameraRot.Vector();
	const FVector CameraRight = FRotationMatrix(CameraRot).GetUnitAxis(EAxis::Y);
	const FVector CameraUp = FRotationMatrix(CameraRot).GetUnitAxis(EAxis::Z);
	
	// We just use three meshes around the circle here, can be adjusted for multiple
	float StartingAngleDegrees = 90.f;
	for(uint16 i = 0 ; i < 3 ; i++)
	{
		float AngleRad = FMath::DegreesToRadians(StartingAngleDegrees + 120.f * i); // Instead of 120.f it would be 360.f / NumberOfPresetItems if we wanted more that three
		FVector OffsetForMesh = (CameraRight * FMath::Cos(AngleRad) + CameraUp * FMath::Sin(AngleRad)) * GetAncestryCircleRadius();
		
		CreatePresetItem(ItemMesh, GizmoScale, OriginalPosition + OffsetForMesh, ItemMaterial);
	}

	Super::OnBeginDrag(InRay);
}

void UMetaHumanCharacterEditorFaceBlendTool::CreatePresetItem(UStaticMesh* ManipulatorMesh, const float GizmoScale, const FVector WidgetPosition, UMaterialInterface* ManipulatorMaterial)
{
	UStaticMeshComponent* PresetItemComponent = NewObject<UStaticMeshComponent>(ManipulatorsActor);
	PresetItemComponent->SetStaticMesh(ManipulatorMesh);
	PresetItemComponent->SetWorldScale3D(FVector{ GizmoScale * FaceEditingToolProperties->Size } );
	PresetItemComponent->SetWorldLocation(WidgetPosition);
	PresetItemComponent->SetCastShadow(false);
	PresetItemComponent->SetupAttachment(ManipulatorsActor->GetRootComponent());
	PresetItemComponent->RegisterComponent();
	PresetItemComponent->CreateAndSetMaterialInstanceDynamicFromMaterial(0, ManipulatorMaterial);
	PresetItemComponents.Add(PresetItemComponent);
	PresetItemPositions.Add(WidgetPosition);
}

void UMetaHumanCharacterEditorFaceBlendTool::OnEndDrag(const FRay& InRay)
{
	AncestryCircleComponent->UnregisterComponent();
	AncestryCircleComponent->DestroyComponent();

	ManipulatorComponents[SelectedManipulator]->SetStaticMesh(GetManipulatorMesh());
	ManipulatorComponents[SelectedManipulator]->CreateAndSetMaterialInstanceDynamicFromMaterial(0, GetManipulatorMaterial());

	ManipulatorComponents[SelectedManipulator]->SetWorldLocation(PresetItemPositions[0]);
	if (ManipulatorsActor)
	{
		for (UStaticMeshComponent* PresetWidgetComponent : PresetItemComponents)
		{
			if (PresetWidgetComponent)
			{
				PresetWidgetComponent->UnregisterComponent();
				PresetWidgetComponent->DestroyComponent();
			}
		}
		PresetItemComponents.Empty();
		PresetItemPositions.Empty();
	}

	Super::OnEndDrag(InRay);
}

void UMetaHumanCharacterEditorFaceBlendTool::OnTick(float InDeltaTime)
{
	// Update the manipulators hover state
	for (int32 ManipulatorIndex = 0; ManipulatorIndex < ManipulatorComponents.Num(); ++ManipulatorIndex)
	{
		const bool bIsSelected = ManipulatorIndex == SelectedManipulator;
		SetManipulatorHoverState(ManipulatorIndex, bIsSelected);
	}

	if (!PendingMoveDelta.IsZero() && SelectedManipulator != INDEX_NONE)
	{
		BeginDragMoveDelta += PendingMoveDelta;

		// Translate the manipulator and Update the Face Mesh
		TranslateManipulator(SelectedManipulator, PendingMoveDelta);
		FVector MoveLocationBeforeClamping = PresetItemPositions[0] + FVector(BeginDragMoveDelta);

		// Clamping move location to ancestry circle borders
		FViewport* Viewport = GetToolManager()->GetContextQueriesAPI()->GetFocusedViewport();
		FEditorViewportClient* ViewportClient = static_cast<FEditorViewportClient*>(Viewport->GetClient());

		check(ViewportClient);

		const FRotator CameraRot = ViewportClient->GetViewRotation();

		const FVector CameraForward = CameraRot.Vector();
		const FVector CameraRight = FRotationMatrix(CameraRot).GetUnitAxis(EAxis::Y);
		const FVector CameraUp = FRotationMatrix(CameraRot).GetUnitAxis(EAxis::Z);

		// We project the move delta to Camera-Facing plane to calculate the offset in that 2D plane
		float X = FVector::DotProduct(FVector(BeginDragMoveDelta), CameraRight);
		float Y = FVector::DotProduct(FVector(BeginDragMoveDelta), CameraUp);

		FVector2D LocalOffset2D(X,Y);

		// Clamp if needed
		if(LocalOffset2D.Size() > GetAncestryCircleRadius())
		{
			LocalOffset2D = LocalOffset2D.GetSafeNormal() * GetAncestryCircleRadius();
		}

		FVector ClampedWorldOffset = (CameraRight * LocalOffset2D.X) + (CameraUp * LocalOffset2D.Y);

		ManipulatorComponents[SelectedManipulator]->SetWorldLocation(PresetItemPositions[0] + ClampedWorldOffset);

		SetWeightOnPresetMaterials();

		PendingMoveDelta = FVector3f::ZeroVector;
	}
}

void UMetaHumanCharacterEditorFaceBlendTool::AddMetaHumanCharacterPreset(UMetaHumanCharacter* InCharacterPreset)
{
	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	TSharedPtr<FMetaHumanCharacterIdentity::FState> PresetState = Subsystem->CopyFaceState(MetaHumanCharacter);
	PresetState->Deserialize(InCharacterPreset->GetFaceStateData());
	PresetStates.Add(PresetState);
}

#undef LOCTEXT_NAMESPACE
