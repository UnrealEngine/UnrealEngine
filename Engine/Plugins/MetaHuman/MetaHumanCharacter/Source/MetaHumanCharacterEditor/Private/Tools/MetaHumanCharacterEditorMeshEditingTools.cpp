// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorMeshEditingTools.h"
#include "MetaHumanCharacterEditorToolTargetUtil.h"
#include "InteractiveToolManager.h"
#include "InteractiveToolObjects.h"
#include "TargetInterfaces/MeshTargetInterfaceTypes.h"
#include "DynamicMesh/MeshNormals.h"
#include "Editor/EditorEngine.h"
#include "EditorViewportClient.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/StaticMesh.h"
#include "SceneView.h"
#include "RBF/RBFSolver.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditor"

extern UNREALED_API UEditorEngine* GEditor;

bool UMetaHumanCharacterEditorMeshEditingTool::HitTest(const FRay& InRay, FHitResult& OutHit)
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

void UMetaHumanCharacterEditorMeshEditingTool::Setup()
{
	Super::Setup();

	SetToolDisplayName(GetDescription());

	MeshEditingToolProperties = NewObject<UMetaHumanCharacterEditorMeshEditingToolProperties>(this);
	AddToolPropertySource(MeshEditingToolProperties);
	MeshEditingToolProperties->RestoreProperties(this, GetCommandChangeDescription().ToString());
	MeshEditingToolProperties->WatchProperty(MeshEditingToolProperties->Size,
											 [this](float)
											 {
												UpdateManipulatorsScale();
											 });

	// Store the Actor
	MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);

	// Initialize state change transactor
	InitStateChangeTransactor();

	MeshStateChangeTransactor->GetStateChangedDelegate(MetaHumanCharacter).AddWeakLambda(this, [this]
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
	MeshStateChangeTransactor->StoreSetupState(MetaHumanCharacter);
	
	// Spawn an actor used as a container for the manipulator components
	ManipulatorsActor = GetTargetWorld()->SpawnActor<AInternalToolFrameworkActor>(FVector::ZeroVector, FRotator::ZeroRotator);

	const TArray<FVector3f> ManipulatorPositions = GetManipulatorPositions();
	for (const FVector3f& ManipulatorPosition : ManipulatorPositions)
	{
		CreateManipulator(ManipulatorPosition);
	}
}

void UMetaHumanCharacterEditorMeshEditingTool::CreateManipulator(const FVector3f& InPosition)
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
	ManipulatorComponent->SetWorldScale3D(FVector{ GizmoScale * MeshEditingToolProperties->Size});
	ManipulatorComponent->SetWorldLocation(FVector{ InPosition });
	ManipulatorComponent->SetCastShadow(false);
	ManipulatorComponent->SetupAttachment(ManipulatorsActor->GetRootComponent());
	ManipulatorComponent->CreateAndSetMaterialInstanceDynamicFromMaterial(0, ManipulatorMaterial);
	ManipulatorComponent->RegisterComponent();

	ManipulatorComponents.Add(ManipulatorComponent);
}

void UMetaHumanCharacterEditorMeshEditingTool::RecreateManipulators(const TArray<FVector3f>& InManipulatorPositions)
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

void UMetaHumanCharacterEditorMeshEditingTool::UpdateManipulatorPositions(const TArray<FVector3f>& InPositions)
{
	// Update the UI manipulator positions to reflect the changes in the model
	for (int32 ManipulatorIndex = 0; ManipulatorIndex < InPositions.Num(); ++ManipulatorIndex)
	{
		// Check if the index is valid here. It should always be since the number of regions is fixed
		check(ManipulatorComponents.IsValidIndex(ManipulatorIndex));

		ManipulatorComponents[ManipulatorIndex]->SetWorldLocation(FVector(InPositions[ManipulatorIndex]));
	}
}

void UMetaHumanCharacterEditorMeshEditingTool::Shutdown(EToolShutdownType InShutdownType)
{
	MeshStateChangeTransactor->CommitShutdownState(GetToolManager(), MetaHumanCharacter, InShutdownType, GetCommandChangeDescription());

	MeshEditingToolProperties->SaveProperties(this, GetCommandChangeDescription().ToString());

	if (ManipulatorsActor != nullptr)
	{
		ManipulatorsActor->Destroy();
		ManipulatorsActor = nullptr;
	}
}

void UMetaHumanCharacterEditorMeshEditingTool::OnTick(float InDeltaTime)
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

void UMetaHumanCharacterEditorMeshEditingTool::OnClickPress(const FInputDeviceRay& InClickPos)
{
	Super::OnClickPress(InClickPos);

	// Store the initial pixel position that the user clicked
	OldPixelPos = InClickPos.ScreenPosition;
}

void UMetaHumanCharacterEditorMeshEditingTool::OnClickDrag(const FInputDeviceRay& InDragPos)
{
	// Store the new pixel position to be used in OnUpdateDrag
	NewPixelPos = InDragPos.ScreenPosition;

	// This will call OnUpdateDrag where the marker movement delta is calculated
	Super::OnClickDrag(InDragPos);

	// Update the pixel position
	OldPixelPos = NewPixelPos;
}

void UMetaHumanCharacterEditorMeshEditingTool::OnBeginDrag(const FRay& InRay)
{
	check(SelectedManipulator != INDEX_NONE);
	SetManipulatorDragState(SelectedManipulator, true);

	MeshStateChangeTransactor->StoreBeginDragState(MetaHumanCharacter);

	BeginDragMoveDelta = FVector3f::ZeroVector;
	PendingMoveDelta = FVector3f::ZeroVector;

	if (MeshEditingToolProperties->bHideWhileDragging)
	{
		for (int32 ManipulatorIndex = 0; ManipulatorIndex < ManipulatorComponents.Num(); ++ManipulatorIndex)
		{
			const bool bIsSelected = ManipulatorIndex == SelectedManipulator;
			ManipulatorComponents[ManipulatorIndex]->SetVisibility(bIsSelected);
		}
	}
}

void UMetaHumanCharacterEditorMeshEditingTool::OnUpdateDrag(const FRay& InRay)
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

void UMetaHumanCharacterEditorMeshEditingTool::OnEndDrag(const FRay& InRay)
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

	// Reset the pending move delta to avoid OnTick moving manipulators that were not selected in BeginDragTranslateManipulator
	PendingMoveDelta = FVector3f::ZeroVector;

	MeshStateChangeTransactor->CommitEndDragState(GetToolManager(), MetaHumanCharacter, GetCommandChangeIntermediateDescription());
}

void UMetaHumanCharacterEditorMeshEditingTool::SetManipulatorDragState(int32 InManipulatorIndex, bool bInIsDragging)
{
	check(ManipulatorComponents.IsValidIndex(InManipulatorIndex));
	UMaterialInstanceDynamic* ManipulatorMaterialInstance = CastChecked<UMaterialInstanceDynamic>(ManipulatorComponents[InManipulatorIndex]->GetMaterial(0));
	ManipulatorMaterialInstance->SetScalarParameterValue(TEXT("Drag"), bInIsDragging ? 1.0f : 0.0f);
}

void UMetaHumanCharacterEditorMeshEditingTool::SetManipulatorHoverState(int32 InManipulatorIndex, bool bInIsHovering)
{
	check(ManipulatorComponents.IsValidIndex(InManipulatorIndex));
	UMaterialInstanceDynamic* ManipulatorMaterialInstance = CastChecked<UMaterialInstanceDynamic>(ManipulatorComponents[InManipulatorIndex]->GetMaterial(0));
	ManipulatorMaterialInstance->SetScalarParameterValue(TEXT("Hover"), bInIsHovering ? 1.0f : 0.0f);
}

void UMetaHumanCharacterEditorMeshEditingTool::UpdateManipulatorsScale()
{
	for (UStaticMeshComponent* Component : ManipulatorComponents)
	{
		Component->SetWorldScale3D(FVector{ GetManipulatorScale() * MeshEditingToolProperties->Size });
	}
}

const FText UMetaHumanCharacterEditorMeshEditingTool::GetDescription() const
{
	return LOCTEXT("BaseMeshEditingTool", "Mesh Editing");
}

void UMetaHumanCharacterEditorMeshEditingTool::WithSceneView(TFunction<void(FSceneView*)> InCallback) const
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
// Mesh blend tool implementation ----------------------
// -----------------------------------------------------

void UMetaHumanCharacterEditorMeshBlendTool::Setup()
{
	Super::Setup();
	BlendProperties = NewObject<UMetaHumanCharacterEditorMeshBlendToolProperties>(this);
	AddToolPropertySource(BlendProperties);

	BlendProperties->RestoreProperties(this, GetCommandChangeDescription().ToString());
}

void UMetaHumanCharacterEditorMeshBlendTool::OnBeginDrag(const FRay& InRay)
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
	AncestryCircleComponent->SetWorldScale3D(FVector{ GizmoScale * MeshEditingToolProperties->Size } * 10);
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

void UMetaHumanCharacterEditorMeshBlendTool::OnEndDrag(const FRay& InRay)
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

void UMetaHumanCharacterEditorMeshBlendTool::OnTick(float InDeltaTime)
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
 
		// Translate the manipulator and update the Mesh
		const TArray<FVector3f> ManipulatorPositions = TranslateManipulator(SelectedManipulator, PendingMoveDelta);
		UpdateManipulatorPositions(ManipulatorPositions);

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

UStaticMesh* UMetaHumanCharacterEditorMeshBlendTool::GetManipulatorMesh() const
{
	return LoadObject<UStaticMesh>(nullptr, TEXT("/Script/Engine.StaticMesh'/" UE_PLUGIN_NAME "/Tools/SM_Blend_Gizmo.SM_Blend_Gizmo'"));
}

UMaterialInterface* UMetaHumanCharacterEditorMeshBlendTool::GetManipulatorMaterial() const
{
	return LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.Material'/" UE_PLUGIN_NAME "/Tools/MI_BlendTool_Gizmo.MI_BlendTool_Gizmo'"));
}

float UMetaHumanCharacterEditorMeshBlendTool::GetManipulatorScale() const
{
	return 0.002;
}

TArray<FVector3f> UMetaHumanCharacterEditorMeshBlendTool::TranslateManipulator(int32 InGizmoIndex, const FVector3f& InDelta)
{
	if (SelectedManipulator != INDEX_NONE && ManipulatorComponents.IsValidIndex(SelectedManipulator))
	{
		TArray<float> Weights;
		if (CalculateWeights(ManipulatorComponents[SelectedManipulator]->GetComponentLocation(), PresetItemPositions, Weights))
		{
			int GizmoIndex = BlendProperties->bBlendAllRegions ? INDEX_NONE : InGizmoIndex;
			// Update materials in preset items based on weight
			return BlendPresets(GizmoIndex, Weights);
		}
	}
	return {};
}


void UMetaHumanCharacterEditorMeshBlendTool::CreatePresetItem(UStaticMesh* ManipulatorMesh, const float GizmoScale, const FVector WidgetPosition, UMaterialInterface* ManipulatorMaterial)
{
	UStaticMeshComponent* PresetItemComponent = NewObject<UStaticMeshComponent>(ManipulatorsActor);
	PresetItemComponent->SetStaticMesh(ManipulatorMesh);
	PresetItemComponent->SetWorldScale3D(FVector{ GizmoScale * MeshEditingToolProperties->Size } );
	PresetItemComponent->SetWorldLocation(WidgetPosition);
	PresetItemComponent->SetCastShadow(false);
	PresetItemComponent->SetupAttachment(ManipulatorsActor->GetRootComponent());
	PresetItemComponent->RegisterComponent();
	PresetItemComponent->CreateAndSetMaterialInstanceDynamicFromMaterial(0, ManipulatorMaterial);
	PresetItemComponents.Add(PresetItemComponent);
	PresetItemPositions.Add(WidgetPosition);
}

bool UMetaHumanCharacterEditorMeshBlendTool::CalculateWeights(const FVector& InputPosition, const TArray<FVector>& Targets, TArray<float>& OutResult)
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

float UMetaHumanCharacterEditorMeshBlendTool::GetAncestryCircleRadius() const
{
	return 3.f;
}

UMaterialInterface* UMetaHumanCharacterEditorMeshBlendTool::GetManipulatorDragHandleMaterial() const
{
	return LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.Material'/" UE_PLUGIN_NAME "/Tools/MI_CatalogHandler.MI_CatalogHandler'"));
}
void UMetaHumanCharacterEditorMeshBlendTool::SetWeightOnPresetMaterials()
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
UStaticMesh* UMetaHumanCharacterEditorMeshBlendTool::GetManipulatorDragHandleMesh() const
{
	return LoadObject<UStaticMesh>(nullptr, TEXT("/Script/Engine.StaticMesh'/" UE_PLUGIN_NAME "/Tools/SM_BlendTool_Handler.SM_BlendTool_Handler'"));
}

#undef LOCTEXT_NAMESPACE