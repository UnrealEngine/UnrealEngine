// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorMeshImportTool.h"
#include "MetaHumanCharacterEditorToolTargetUtil.h"
#include "MetaHumanCharacterPaletteEditorModule.h"
#include "MetaHumanCharacterEditorSettings.h"
#include "MetaHumanRigEvaluatedState.h"
#include "InteractiveToolManager.h"
#include "InteractiveToolObjects.h"
#include "MeshDescriptionToDynamicMesh.h"
#include "MetaHumanConformTargetParams.h"
#include "StaticMeshAttributes.h"
#include "ToolTargetManager.h"
#include "TargetInterfaces/PrimitiveComponentBackedTarget.h"
#include "Components/DynamicMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/World.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "TransformTypes.h"
#include "DynamicMesh/MeshNormals.h"
#include "Intersection/IntrRay3Triangle3.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditorMeshImportTool"

namespace UE::MetaHuman
{
	static FMeshDescription* GetMeshDescription(UObject* InMesh)
	{
		FMeshDescription* MeshDescription = nullptr;
		
		constexpr int32 LODIndex = 0;	
		if (UStaticMesh* StaticMesh = Cast<UStaticMesh>(InMesh))
		{
			MeshDescription = StaticMesh->GetMeshDescription(LODIndex);
		}
		else if (USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(InMesh))
		{
			MeshDescription = SkeletalMesh->GetMeshDescription(LODIndex);
		}

		if (MeshDescription && MeshDescription->NeedsCompact())
		{
			FElementIDRemappings IDRemappings;
			MeshDescription->Compact(IDRemappings);
		}

		return MeshDescription;
	}
	
	static TArray<FVector3f> GetMeshVertexPositions(FMeshDescription* InMeshDescription)
	{
		TArray<FVector3f> VertexPositions;
		
		TVertexAttributesConstRef<FVector3f> Positions = InMeshDescription->GetVertexPositions();
		VertexPositions.Reserve(InMeshDescription->Vertices().Num());
		for (const FVertexID VertexID : InMeshDescription->Vertices().GetElementIDs())
		{
			VertexPositions.Add(Positions[VertexID]);
		}
		return VertexPositions;
	}
	
	static TArray<int32> GetMeshVertexIndices(FMeshDescription* InMeshDescription)
	{
		TArray<int32> VertexIndices;

		for (const FTriangleID TriangleID : InMeshDescription->Triangles().GetElementIDs())
		{
			TArrayView<const FVertexID> TriVertexIDs = InMeshDescription->GetTriangleVertices(TriangleID);
			const FVertexID V0 = TriVertexIDs[0];
			const FVertexID V1 = TriVertexIDs[1];
			const FVertexID V2 = TriVertexIDs[2];
			
			VertexIndices.Add(V0.GetValue());
			VertexIndices.Add(V1.GetValue());
			VertexIndices.Add(V2.GetValue());
		}
		
		return VertexIndices;
	}
	
	bool HitTestAABBTree(const FDynamicMesh3* InMesh, UE::Geometry::FDynamicMeshAABBTree3* InAABBTree, const FTransform& InMeshTransform, const FRay& InRay, FHitResult& OutHitResult)
	{
		OutHitResult = FHitResult();

		if (!InMesh || InMesh->VertexCount() == 0 || !InAABBTree)
		{
			return false;
		}
		
		UE::Geometry::FTransformSRT3d MeshTransform(InMeshTransform);
		FRay LocalRay = MeshTransform.InverseTransformRay(InRay);
		
		double HitDistance = 0.0;
		int32 HitTriangleID = INDEX_NONE;
		FVector HitBaryCoord;
		UE::Geometry::IMeshSpatial::FQueryOptions Options;
		Options.TriangleFilterF = [&](int32 Tid)
		{
			// Ignore backfaces by checking normal against ray direction
			const FVector3d TriNormal = InMesh->GetTriNormal(Tid);
			return TriNormal.Dot(LocalRay.Direction) < 0;
		};
		
		if (InAABBTree->FindNearestHitTriangle(LocalRay, HitDistance, HitTriangleID, HitBaryCoord, Options))
		{
			UE::Geometry::FTriangle3d TriangleVertices;
			InMesh->GetTriVertices(HitTriangleID, TriangleVertices.V[0], TriangleVertices.V[1], TriangleVertices.V[2]);
			
			UE::Geometry::FIntrRay3Triangle3d IntersectionQuery(LocalRay, TriangleVertices);		
			if (!IntersectionQuery.Find())
			{
				return false;
			}
			
			
			FVector LocalHitPosition = LocalRay.PointAt(IntersectionQuery.RayParameter);
			FVector WorldHitPosition = MeshTransform.TransformPosition(LocalHitPosition);
			FVector LocalNormal = TriangleVertices.Normal();
			FVector WorldNormal = MeshTransform.TransformNormal(LocalNormal);
						
			OutHitResult.bBlockingHit = true;
			OutHitResult.Location     = WorldHitPosition;
			OutHitResult.ImpactPoint  = WorldHitPosition;
			OutHitResult.Normal = WorldNormal;
			OutHitResult.ImpactNormal = WorldNormal;
			OutHitResult.Distance     = FVector::Dist(InRay.Origin, WorldHitPosition);
			OutHitResult.FaceIndex    = HitTriangleID;
			
			return true;
		}

		return false;
	}
}

// -------------------------------------------------------------------------
// UMetaHumanCharacterEditorMeshImportToolBuilder implementation -----------
// -------------------------------------------------------------------------

UInteractiveTool* UMetaHumanCharacterEditorMeshImportToolBuilder::BuildTool(const FToolBuilderState& InSceneState) const
{
	UToolTarget* Target = InSceneState.TargetManager->BuildFirstSelectedTargetable(InSceneState, GetTargetRequirements());
	check(Target);

	UMetaHumanCharacterEditorMeshImportTool* MeshImportTool = NewObject<UMetaHumanCharacterEditorMeshImportTool>(InSceneState.ToolManager);
	MeshImportTool->SetTarget(Target);
	MeshImportTool->SetWorld(InSceneState.World);

	return MeshImportTool;
}

const FToolTargetTypeRequirements& UMetaHumanCharacterEditorMeshImportToolBuilder::GetTargetRequirements() const
{
	static FToolTargetTypeRequirements TypeRequirements(
		TArray<const UClass*>
		{
			UPrimitiveComponentBackedTarget::StaticClass(),
		}
	);

	return TypeRequirements;
}

// -----------------------------------------------------------------------------
// UMetaHumanCharacterEditorMeshImportToolProperties implementation ------------
// -----------------------------------------------------------------------------

void UMetaHumanCharacterEditorMeshImportToolProperties::StartMeshConform()
{
	UMetaHumanCharacterEditorMeshImportTool* OwnerTool = GetTypedOuter<UMetaHumanCharacterEditorMeshImportTool>();
	UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(OwnerTool->GetTarget());
	check(MetaHumanCharacter);
	UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
	
	// Clear errors before starting
	OwnerTool->GetToolManager()->DisplayMessage(FText(), EToolMessageLevel::UserError);
	
	TObjectPtr<UObject> BodyMesh = Mesh.LoadSynchronous();
	
	if (FMeshDescription* MeshDescription = UE::MetaHuman::GetMeshDescription(BodyMesh))
	{
		TArray<FVector3f> TargetVertices = UE::MetaHuman::GetMeshVertexPositions(MeshDescription);
		TArray<int32>TargetVertexIndices = UE::MetaHuman::GetMeshVertexIndices(MeshDescription);
		TArray<FVector3f> TargetJointRotations = {};
		
		constexpr bool bTargetIsInAPose = false;
		constexpr bool bEstimateJointsFromMesh = false;
		
		TMap<int32, FVector3f> KeyPointCorrespondences = GetKeyPointCorrespondencesFromCharacter();
		FConformTargetParams ConformTargetParams{
			.BodyVertices = TargetVertices,
			.BodyVertexIndices = TargetVertexIndices,
			.BodyJointRotations = TargetJointRotations,
			.KeyPointTargets = KeyPointCorrespondences,
			.bTargetIsInAPose = bTargetIsInAPose,
			.bEstimateBodyJointsFromMesh = bEstimateJointsFromMesh
		};

		const bool bConformStarted = Subsystem->ConformBodyTargetMeshAsync(MetaHumanCharacter, ConformTargetParams);
		if (bConformStarted)
		{
			UpdateClothVisibility(MetaHumanCharacter, true);
		}
		else
		{
			DisplayError( LOCTEXT("FailedToStartBodyConform", "Failed to Start Body Conform"));
		}
	}
	else
	{
		DisplayError( LOCTEXT("FailedToStartBodyConformInvalidMesh", "Failed to Start Body Conform. Invalid Mesh."));
	}	
}

bool UMetaHumanCharacterEditorMeshImportToolProperties::CanStartMeshConform() const
{
	UMetaHumanCharacterEditorMeshImportTool* OwnerTool = GetTypedOuter<UMetaHumanCharacterEditorMeshImportTool>();
	UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(OwnerTool->GetTarget());

	bool bMeshIsValid = true;
	if (Mesh.IsNull()) 
	{
		bMeshIsValid = false;
	}
	else if (!Mesh.IsValid())
	{
		bMeshIsValid = Mesh.LoadSynchronous() != nullptr;
	}
	bool bIsProcessing = UMetaHumanCharacterEditorSubsystem::Get()->GetRiggingState(MetaHumanCharacter) == EMetaHumanCharacterRigState::RigPending;
	return bMeshIsValid && !bIsProcessing;
}

void UMetaHumanCharacterEditorMeshImportToolProperties::OnAsyncConformComplete(bool bInSuccess)
{
	UMetaHumanCharacterEditorMeshImportTool* OwnerTool = GetTypedOuter<UMetaHumanCharacterEditorMeshImportTool>();
	UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(OwnerTool->GetTarget());
	
	// Restore cloth visibility once finished
	UpdateClothVisibility(MetaHumanCharacter, false);
	
	if (!bInSuccess)
	{
		DisplayError(LOCTEXT("FailedToConformBodyComplete", "Error Conforming"));
	}
}

TMap<int32, FVector3f> UMetaHumanCharacterEditorMeshImportToolProperties::GetKeyPointCorrespondencesFromCharacter() const
{
	UMetaHumanCharacterEditorMeshImportTool* OwnerTool = GetTypedOuter<UMetaHumanCharacterEditorMeshImportTool>();
	UMetaHumanCharacter* MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(OwnerTool->GetTarget());
	
	TMap<int32, FVector3f> KeyPointCorrespondences;
	
	FMetaHumanCharacterTargetMeshKey TargetMeshKey;
	TargetMeshKey.CombinedMesh = Mesh;
	
	if (FMetaHumanCharacterTargetKeyPoints* KeyPoints = MetaHumanCharacter->TargetMeshKeyPointsCollection.PerMeshTargetKeyPoints.Find(TargetMeshKey))
	{
		for (const TPair<FName, int32>& NameVertexID : KeyPoints->CharacterBodyVertexIndexes)
		{
			if (const FVector3f* TargetPosition = KeyPoints->TargetPositions.Find(NameVertexID.Key))
			{
				KeyPointCorrespondences.Add(NameVertexID.Value, *TargetPosition);
			}
		}
	}
	
	return KeyPointCorrespondences;
}



bool UMetaHumanCharacterEditorMeshImportToolProperties::GetErrorMessageText(EImportErrorCode InErrorCode, FText& OutErrorMessage) const
{
	switch (InErrorCode)
	{
	case EImportErrorCode::InvalidInputData:
		OutErrorMessage = LOCTEXT("FailedToConformInvalidInputData", "Failed to Conform: input mesh is not consistent with MetaHuman topology");
		break;
	case EImportErrorCode::InvalidInputBones:
		OutErrorMessage = LOCTEXT("FailedToConformInvalidInputBones", "Failed to Conform: input mesh bones are not consistent with MetaHuman topology");
		break;
	case EImportErrorCode::InvalidHeadMesh:
		OutErrorMessage = LOCTEXT("FailedToConformInvalidHeadMesh", "Failed to Conform: input mesh is not consistent with MetaHuman topology");
		break;
	default:
		return false;
	}
	
	return true;
}

void UMetaHumanCharacterEditorMeshImportToolProperties::DisplayError(const FText& InErrorMessage) const
{
	UInteractiveTool* OwnerTool = GetTypedOuter<UInteractiveTool>();
	check(OwnerTool);

	OwnerTool->GetToolManager()->DisplayMessage(InErrorMessage, EToolMessageLevel::UserError);
	FMessageLog(UE::MetaHuman::MessageLogName).Error(InErrorMessage);
	FMessageLog(UE::MetaHuman::MessageLogName).Open(EMessageSeverity::Error, false);
}

// -------------------------------------------------------------------
// UMetaHumanCharacterEditorMeshImportTool implementation ------------
// -------------------------------------------------------------------

void UMetaHumanCharacterEditorMeshImportTool::Setup()
{
	Super::Setup();
	SetToolDisplayName(LOCTEXT("MeshImportToolName", "Mesh Import"));

	MeshImportProperties = NewObject<UMetaHumanCharacterEditorMeshImportToolProperties>(this);
	AddToolPropertySource(MeshImportProperties);
	MeshImportProperties->RestoreProperties(this);
	
	MetaHumanCharacter = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	UMetaHumanCharacterEditorSubsystem* MetaHumanSubsystem = UMetaHumanCharacterEditorSubsystem::Get();
	
	ImportMeshMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.Material'/" UE_PLUGIN_NAME "/Materials/M_ImportToolMesh.M_ImportToolMesh'"));
	
	KeyPointsMechanic3D = NewObject<UMeshTarget3DKeyPointMechanic>(this);
	KeyPointsMechanic3D->Setup(this);

	KeyPointsMechanic3D->OnIsManipulatorOccludedDelegate.BindWeakLambda(this,[this](const FVector& InOrigin, const FVector& InPosition)
	{
		FVector Direction = (InPosition - InOrigin).GetSafeNormal();
		FRay ManipulatorRay(InOrigin, Direction);	
			
		constexpr bool bTestTarget = true;
		constexpr bool bTestChar = true;
		FMetaHumanTargetHitResult HitTestResult;
		if (HitTestMesh(ManipulatorRay, bTestTarget, bTestChar, HitTestResult))
		{
			double MeshDistance = HitTestResult.HitResult.Distance;
			double ManipulatorDistance = FVector::Dist(InPosition, InOrigin);
			constexpr double ToleranceDistance = 3;
			if (MeshDistance < ManipulatorDistance - ToleranceDistance)
			{
				return true;
			}
		}
		return false;
	});
	
	OnAsyncConformIterationDelegateHandle = MetaHumanSubsystem->OnAsyncMeshConformIteration(MetaHumanCharacter).AddWeakLambda(this, [this] (const FMetaHumanRigEvaluatedState& InBodyVerticesAndNormals, const FMetaHumanRigEvaluatedState& InFaceVerticesAndNormals)
	{
		RebuildCharacterDynamicMeshes(InBodyVerticesAndNormals.Vertices, InFaceVerticesAndNormals.Vertices);

		KeyPointsMechanic3D->UpdateCharacterManipulatorPositions(InBodyVerticesAndNormals.Vertices, 
			InFaceVerticesAndNormals.Vertices, 
			UMetaHumanCharacterEditorSubsystem::Get()->GetFaceState(MetaHumanCharacter));
	});

	OnAsyncConformCompleteDelegateHandle = MetaHumanSubsystem->OnAsyncMeshConformCompleted(MetaHumanCharacter).AddWeakLambda(this, [this] (bool bSuccess)
	{
		MeshImportProperties->OnAsyncConformComplete(bSuccess);
		OnCharacterStateChanged();		
	});
	
	OnBodyStateChangedDelegateHandle = MetaHumanSubsystem->OnBodyStateChanged(MetaHumanCharacter).AddWeakLambda(this, [this]
	{
		OnCharacterStateChanged();
	});
	
	if (TStrongObjectPtr<UWorld> TargetWorldPtr = TargetWorld.Pin())
	{
		FActorSpawnParameters SpawnInfo;
		PreviewMeshActor = TargetWorldPtr->SpawnActor<AInternalToolFrameworkActor>(FVector::ZeroVector, FRotator::ZeroRotator, SpawnInfo);
		DynamicMeshComponent = NewObject<UDynamicMeshComponent>(PreviewMeshActor);

		DynamicMeshComponent->SetShadowsEnabled(false);
		DynamicMeshComponent->SetupAttachment(PreviewMeshActor->GetRootComponent());
		DynamicMeshComponent->RegisterComponent();
	}
	
	CharacterBodyDynamicMesh = MakeUnique<UE::Geometry::FDynamicMesh3>();
	CharacterFaceDynamicMesh = MakeUnique<UE::Geometry::FDynamicMesh3>();
	
	TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> BodyState = UMetaHumanCharacterEditorSubsystem::Get()->GetBodyState(MetaHumanCharacter);
	TSharedRef<const FMetaHumanCharacterIdentity::FState> FaceState = UMetaHumanCharacterEditorSubsystem::Get()->GetFaceState(MetaHumanCharacter);
	RebuildCharacterDynamicMeshes(BodyState->GetVerticesAndVertexNormals().Vertices, FaceState->Evaluate().Vertices);
	
	OnTargetMeshChange();
}

void UMetaHumanCharacterEditorMeshImportTool::Shutdown(EToolShutdownType InShutdownType)
{
	KeyPointsMechanic3D->Shutdown();
	
	if (PreviewMeshActor != nullptr)
	{
		PreviewMeshActor->Destroy();
		PreviewMeshActor = nullptr;
	}
	
	if (OnAsyncConformIterationDelegateHandle.IsValid())
	{
		UMetaHumanCharacterEditorSubsystem::Get()->OnAsyncMeshConformIteration(MetaHumanCharacter).Remove(OnAsyncConformIterationDelegateHandle);
	}

	if (OnAsyncConformCompleteDelegateHandle.IsValid())
	{
		UMetaHumanCharacterEditorSubsystem::Get()->OnAsyncMeshConformCompleted(MetaHumanCharacter).Remove(OnAsyncConformCompleteDelegateHandle);
	}
	
	if (OnBodyStateChangedDelegateHandle.IsValid())
	{
		UMetaHumanCharacterEditorSubsystem::Get()->OnBodyStateChanged(MetaHumanCharacter).Remove(OnBodyStateChangedDelegateHandle);
	}

	MeshImportProperties->SaveProperties(this);
	
	GetToolManager()->DisplayMessage(FText(), EToolMessageLevel::UserError);
	
	Super::Shutdown(InShutdownType);
}

void UMetaHumanCharacterEditorMeshImportTool::UpdateMeshLocationFromOffset() const
{
	if (DynamicMeshComponent)
	{
		DynamicMeshComponent->SetWorldLocation(MeshImportProperties->MeshOffset);		
		KeyPointsMechanic3D->UpdateComponentTransform(DynamicMeshComponent->GetComponentTransform());
	}
}

void UMetaHumanCharacterEditorMeshImportTool::OnCharacterStateChanged()
{
	TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> BodyState = UMetaHumanCharacterEditorSubsystem::Get()->GetBodyState(MetaHumanCharacter);
	TSharedRef<const FMetaHumanCharacterIdentity::FState> FaceState = UMetaHumanCharacterEditorSubsystem::Get()->GetFaceState(MetaHumanCharacter);
	
	RebuildCharacterDynamicMeshes(BodyState->GetVerticesAndVertexNormals().Vertices, FaceState->Evaluate().Vertices);
	Initialize3DKeyPoints();
}

void UMetaHumanCharacterEditorMeshImportTool::Initialize3DKeyPoints()
{
	FMetaHumanCharacterTargetMeshKey TargetMeshKey;
	TargetMeshKey.CombinedMesh = MeshImportProperties->Mesh;

	KeyPointsMechanic3D->Initialize(MetaHumanCharacter,
		TargetMeshKey,
		DynamicMeshComponent->GetComponentTransform(), 
		UMetaHumanCharacterEditorSubsystem::Get()->GetBodyState(MetaHumanCharacter),
		UMetaHumanCharacterEditorSubsystem::Get()->GetFaceState(MetaHumanCharacter));
}

bool UMetaHumanCharacterEditorMeshImportTool::HitTest(const FRay& InRay, FHitResult& OutHit)
{
	LastHitResult.HitResult = FHitResult();
	LastHitResult.HitMeshType = EHitMeshType::None;
	LastHitResult.HitVertexID = INDEX_NONE;
	
	if (KeyPointsMechanic3D->HitTest(InRay, OutHit))
	{
		return true;
	}

	constexpr bool bTestTarget = true;
	constexpr bool bTestChar = true;
	FMetaHumanTargetHitResult HitResult;
	if (HitTestMesh(InRay, bTestTarget, bTestChar, HitResult))
	{
		LastHitResult = HitResult;
		OutHit = LastHitResult.HitResult;	
		return true;
	}
	
	return false;
}

bool UMetaHumanCharacterEditorMeshImportTool::HitTestMesh(const FRay& InRay, bool bInTestTarget, bool bInTestCharacter, FMetaHumanTargetHitResult& OutHitResult)
{
	bool bIntersectionFound = false;
	FHitResult TargetHitResult;
	FHitResult CharacterBodyHitResult;
	FHitResult CharacterFaceHitResult;
	
	float TargetDistance = TNumericLimits<float>::Max();
	float CharacterBodyDistance = TNumericLimits<float>::Max();
	float CharacterFaceDistance = TNumericLimits<float>::Max();
		
	if (bInTestTarget && DynamicMeshComponent && UE::MetaHuman::HitTestAABBTree(DynamicMeshComponent->GetMesh(), TargetMeshAABBTree.Get(), DynamicMeshComponent->GetComponentTransform(), InRay, TargetHitResult))
	{
		bIntersectionFound = true;
		TargetDistance = TargetHitResult.Distance;
	}
	
	if (bInTestCharacter && UE::MetaHuman::HitTestAABBTree(CharacterBodyDynamicMesh.Get(), CharacterBodyAABBTree.Get(), FTransform(), InRay, CharacterBodyHitResult))
	{
		bIntersectionFound = true;
		CharacterBodyDistance = CharacterBodyHitResult.Distance;
	}
	
	if (bInTestCharacter && UE::MetaHuman::HitTestAABBTree(CharacterFaceDynamicMesh.Get(), CharacterFaceAABBTree.Get(), FTransform(), InRay, CharacterFaceHitResult))
	{
		bIntersectionFound = true;
		CharacterFaceDistance = CharacterFaceHitResult.Distance;
	}
	
	if (bIntersectionFound)
	{
		if (TargetDistance < CharacterBodyDistance && TargetDistance < CharacterFaceDistance)
		{
			OutHitResult.HitMeshType = EHitMeshType::TargetMesh;
			OutHitResult.HitResult = TargetHitResult;
			OutHitResult.HitVertexID = INDEX_NONE;
		}
		else if (CharacterBodyDistance < CharacterFaceDistance)
		{
			OutHitResult.HitMeshType = EHitMeshType::CharacterBody;
			OutHitResult.HitResult = CharacterBodyHitResult;

			FVector HitVertex;
			FVector HitNormal;
			OutHitResult.HitVertexID = UMetaHumanCharacterEditorSubsystem::Get()->SelectBodyVertex(MetaHumanCharacter, LastWorldRay, HitVertex, HitNormal);
			
			if (OutHitResult.HitVertexID != INDEX_NONE)
			{
				OutHitResult.HitResult.Location = HitVertex;
				OutHitResult.HitResult.Normal = HitNormal;
			}
		}
		else
		{
			OutHitResult.HitMeshType = EHitMeshType::CharacterHead;
			OutHitResult.HitResult = CharacterFaceHitResult;

			FVector HitVertex;
			FVector HitNormal;
			OutHitResult.HitVertexID = UMetaHumanCharacterEditorSubsystem::Get()->SelectFaceVertex(MetaHumanCharacter, LastWorldRay, HitVertex, HitNormal);
		
			if (OutHitResult.HitVertexID != INDEX_NONE)
			{
				OutHitResult.HitResult.Location = HitVertex;
				OutHitResult.HitResult.Normal = HitNormal;
			}
		}
		return true;
	}

	return false;
}

void UMetaHumanCharacterEditorMeshImportTool::OnBeginDrag(const FRay& InRay)
{
	KeyPointsMechanic3D->OnBeginDrag(GetCtrlToggle());
}

void UMetaHumanCharacterEditorMeshImportTool::OnUpdateDrag(const FRay& InRay)
{
}

void UMetaHumanCharacterEditorMeshImportTool::OnEndDrag(const FRay& InRay)
{
	if (KeyPointsMechanic3D->OnEndDrag(LastHitResult))
	{
		return;
	}
}

void UMetaHumanCharacterEditorMeshImportTool::OnPropertyModified(UObject* InPropertySet, FProperty* InProperty)
{
	if (InPropertySet != MeshImportProperties || !InProperty)
	{
		return;
	}

	if (InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, Mesh))
	{
		OnTargetMeshChange();
	}

	if(InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshImportToolProperties, MeshTranslucency))
	{
		OnTargetMeshTranslucencyChanged();
	}

	UpdateMeshLocationFromOffset();
}

void UMetaHumanCharacterEditorMeshImportTool::OnTick(float InDeltaTime)
{
	if (KeyPointsMechanic3D->IsDraggingManipulator())
	{
		bool bHitTestTarget = KeyPointsMechanic3D->GetDraggingManipulatorHitMeshType() == EHitMeshType::TargetMesh;
		bool bHitTestChar = !bHitTestTarget;
		FMetaHumanTargetHitResult HitResult;
		if (HitTestMesh(LastWorldRay, bHitTestTarget, bHitTestChar, HitResult))
		{
			LastHitResult = HitResult;
			KeyPointsMechanic3D->UpdateDraggingManipulatorPosition(LastHitResult);
		}
	}
}

void UMetaHumanCharacterEditorMeshImportTool::Render(IToolsContextRenderAPI* InRenderAPI)
{
	Super::Render(InRenderAPI);
	
	KeyPointsMechanic3D->Render(InRenderAPI);

	if (FPrimitiveDrawInterface* PDI = InRenderAPI->GetPrimitiveDrawInterface())
	{
		// See if there is a better way to check if FHitResult is valid
		if (GetCtrlToggle() && LastHitResult.HitResult.IsValidBlockingHit())
		{
			const FVector StartPoint = LastHitResult.HitResult.Location;
			const FVector EndPoint = LastHitResult.HitResult.Location + LastHitResult.HitResult.Normal * 5.0;
			const FLinearColor Color = (LastHitResult.HitMeshType == EHitMeshType::TargetMesh) ? FLinearColor::Blue : FLinearColor::Red;
			constexpr uint8 DepthPriorityGroup = 0;
			constexpr float DepthBias = 0.0f;
			constexpr float Thickness = 0.0f;
			constexpr bool bScreenSpace = false;
			PDI->DrawLine(StartPoint,
				EndPoint,
				Color,
				DepthPriorityGroup,
				Thickness,
				DepthBias,
				bScreenSpace);
		}
	}
}

void UMetaHumanCharacterEditorMeshImportTool::DrawHUD(FCanvas* InCanvas, IToolsContextRenderAPI* InRenderAPI)
{
	Super::DrawHUD(InCanvas, InRenderAPI);
	KeyPointsMechanic3D->DrawHUD(InCanvas, InRenderAPI);
}

void UMetaHumanCharacterEditorMeshImportTool::OnTargetMeshChange()
{
	if (!DynamicMeshComponent)
	{
		return;
	}
	
	UObject* Mesh = MeshImportProperties->Mesh.LoadSynchronous();
	
	FMeshDescription* MeshDescription = nullptr;
	constexpr int32 LODIndex = 0;
	
	if (UStaticMesh* StaticMesh = Cast<UStaticMesh>(Mesh))
	{
		MeshDescription = StaticMesh->GetMeshDescription(LODIndex);
	}
	else if (USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(Mesh))
	{
		MeshDescription = SkeletalMesh->GetMeshDescription(LODIndex);
	}

	FDynamicMesh3 DynamicMesh;
	if (MeshDescription)
	{
		FMeshDescriptionToDynamicMesh Converter;
		Converter.Convert(MeshDescription, DynamicMesh);
	}
	
	if (DynamicMesh.VertexCount() == 0)
	{
		DynamicMeshComponent->GetDynamicMesh()->Reset();
		KeyPointsMechanic3D->Clear();
		return;
	}

	DynamicMeshComponent->SetMesh(MoveTemp(DynamicMesh));
	DynamicMeshComponent->SetWorldLocation(MeshImportProperties->MeshOffset);
	
	TargetMeshAABBTree = MakeUnique<UE::Geometry::FDynamicMeshAABBTree3>(DynamicMeshComponent->GetMesh());
		
	UMaterialInstanceDynamic* MID = UMaterialInstanceDynamic::Create(ImportMeshMaterial, DynamicMeshComponent);
	DynamicMeshComponent->SetMaterial(0, MID);
	
	Initialize3DKeyPoints();
}

void UMetaHumanCharacterEditorMeshImportTool::OnTargetMeshTranslucencyChanged()
{
	if (!DynamicMeshComponent) 
	{
		return;
	}

	for (int32 Slot = 0; Slot < DynamicMeshComponent->GetMaterials().Num(); ++Slot)
	{
		if (UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(DynamicMeshComponent->GetMaterial(Slot)))
		{
			MID->SetScalarParameterValue(TEXT("Opacity"), MeshImportProperties->MeshTranslucency);
		}
	}
}

void UMetaHumanCharacterEditorMeshImportTool::RebuildCharacterDynamicMeshes(const TArray<FVector3f>& InBodyVertices, const TArray<FVector3f>& InFaceVertices)
{
	{
		CharacterBodyDynamicMesh->Clear();
		
		for (int32 VertexIndex = 0; VertexIndex < InBodyVertices.Num(); ++VertexIndex)
		{
			FVector Position(InBodyVertices[VertexIndex][0], InBodyVertices[VertexIndex][2], InBodyVertices[VertexIndex][1]);
			CharacterBodyDynamicMesh->AppendVertex(Position);
		}
		
		TArray<int32> TriangleIndices = UMetaHumanCharacterEditorSubsystem::Get()->GetBodyState(MetaHumanCharacter)->GetTrianglesIndices();
		for (int32 TriangleIndex = 0; TriangleIndex < TriangleIndices.Num(); TriangleIndex += 3)
		{
			CharacterBodyDynamicMesh->AppendTriangle(TriangleIndices[TriangleIndex], TriangleIndices[TriangleIndex + 1], TriangleIndices[TriangleIndex + 2]);
		}
		
		if (!CharacterBodyDynamicMesh->HasAttributes())
		{
			CharacterBodyDynamicMesh->EnableAttributes();
		}

		UE::Geometry::FMeshNormals MeshNormals(CharacterBodyDynamicMesh.Get());
		MeshNormals.RecomputeOverlayNormals(CharacterBodyDynamicMesh->Attributes()->PrimaryNormals());
		MeshNormals.CopyToOverlay(CharacterBodyDynamicMesh->Attributes()->PrimaryNormals());
		
		CharacterBodyAABBTree = MakeUnique<UE::Geometry::FDynamicMeshAABBTree3>(CharacterBodyDynamicMesh.Get());
	}
	
	{
		CharacterFaceDynamicMesh->Clear();
		
		for (int32 VertexIndex = 0; VertexIndex < InFaceVertices.Num(); ++VertexIndex)
		{
			FVector Position(InFaceVertices[VertexIndex][0], InFaceVertices[VertexIndex][2], InFaceVertices[VertexIndex][1]);
			CharacterFaceDynamicMesh->AppendVertex(Position);
		}
		
		TArray<int32> TriangleIndices;
		UMetaHumanCharacterEditorSubsystem::Get()->GetFaceState(MetaHumanCharacter)->GetTrianglesIndices(TriangleIndices);
		for (int32 TriangleIndex = 0; TriangleIndex < TriangleIndices.Num(); TriangleIndex += 3)
		{
			CharacterFaceDynamicMesh->AppendTriangle(TriangleIndices[TriangleIndex], TriangleIndices[TriangleIndex + 1], TriangleIndices[TriangleIndex + 2]);
		}
		
		if (!CharacterFaceDynamicMesh->HasAttributes())
		{
			CharacterFaceDynamicMesh->EnableAttributes();
		}

		UE::Geometry::FMeshNormals MeshNormals(CharacterFaceDynamicMesh.Get());
		MeshNormals.RecomputeOverlayNormals(CharacterFaceDynamicMesh->Attributes()->PrimaryNormals());
		MeshNormals.CopyToOverlay(CharacterFaceDynamicMesh->Attributes()->PrimaryNormals());
		
		CharacterFaceAABBTree = MakeUnique<UE::Geometry::FDynamicMeshAABBTree3>(CharacterFaceDynamicMesh.Get());
	}
}

#undef LOCTEXT_NAMESPACE