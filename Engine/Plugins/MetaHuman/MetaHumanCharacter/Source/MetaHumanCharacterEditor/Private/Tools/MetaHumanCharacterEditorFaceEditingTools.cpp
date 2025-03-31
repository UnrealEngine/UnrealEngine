// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorFaceEditingTools.h"
#include "MetaHumanCharacterEditorToolTargetUtil.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "MetaHumanCharacterEditorActor.h"
#include "MetaHumanCharacterEditorSettings.h"
#include "MetaHumanCharacterEditorLog.h"
#include "MetaHumanCharacter.h"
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
}

TSharedRef<FMetaHumanCharacterIdentity::FState> UFaceStateChangeTransactor::GetBeginDragState() const
{
	return BeginDragState.ToSharedRef();
}

// -----------------------------------------------------
// FaceMoveTool implementation -------------------------
// -----------------------------------------------------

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
	TSharedRef<FMetaHumanCharacterIdentity::FState> BeginDragState = Cast<UFaceStateChangeTransactor>(MeshStateChangeTransactor.GetObject())->GetBeginDragState();
	return MetaHumanCharacterEditorSubsystem->TranslateFaceGizmo(MetaHumanCharacter, BeginDragState, SelectedManipulator, BeginDragMoveDelta);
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
	return MetaHumanCharacterEditorSubsystem->TranslateFaceLandmark(MetaHumanCharacter, BeginDragState, SelectedManipulator, BeginDragMoveDelta);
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
	const int GizmoIndex = BlendProperties->bBlendAllRegions ? INDEX_NONE : InManipulatorIndex;
	TSharedRef<const FMetaHumanCharacterIdentity::FState> BeginDragState = Cast<UFaceStateChangeTransactor>(MeshStateChangeTransactor.GetObject())->GetBeginDragState();	
	const UMetaHumanCharacterEditorFaceBlendToolProperties* FaceBlendProperties = Cast<UMetaHumanCharacterEditorFaceBlendToolProperties>(BlendProperties);
	return MetaHumanCharacterEditorSubsystem->BlendFaceRegion(MetaHumanCharacter, GizmoIndex, BeginDragState, PresetStates, Weights, FaceBlendProperties->BlendOptions, FaceBlendProperties->bBlendSymmetrically);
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
