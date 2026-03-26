// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorMeshTarget3DKeyPointMechanic.h"

#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "MetaHumanCharacterEditorMeshTargetHitResult.h"
#include "InteractiveToolManager.h"
#include "InteractiveToolObjects.h"
#include "MetaHumanCharacterBodyIdentity.h"
#include "MetaHumanCharacterEditorMeshEditingTools.h"
#include "MetaHumanCharacterEditorMeshImportTool.h"
#include "MetaHumanCharacterIdentity.h"
#include "MetaHumanRigEvaluatedState.h"
#include "MetaHumanCharacterEditorSettings.h"
#include "MetaHumanCharacterTargetKeyPoints.h"
#include "PrimitiveDrawInterface.h"
#include "SceneView.h"
#include "Chaos/Convex.h"
#include "Components/DynamicMeshComponent.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterMeshTarget3DKeyPointMechanic"

namespace UE::MetaHuman
{
	FMetaHumanCharacterTargetKeyPoints GetCharacterTargetKeyPoints(UMetaHumanCharacter* MetaHumanCharacter, FMetaHumanCharacterTargetMeshKey TargetMeshKey)
	{
		FMetaHumanCharacterTargetKeyPoints TargetKeyPoints;
		if (FMetaHumanCharacterTargetKeyPoints* KeyPoints = MetaHumanCharacter->TargetMeshKeyPointsCollection.PerMeshTargetKeyPoints.Find(TargetMeshKey))
		{
			TargetKeyPoints = *KeyPoints;
		}
		return TargetKeyPoints;
	}
}

// ---------------------------------------------------------------
// FMetaHumanCharacterEditorChangeTargetKeyPointCommandChange ------
// ---------------------------------------------------------------

class FMetaHumanCharacterEditorChangeTargetKeyPointCommandChange : public FToolCommandChange
{
public:
	FMetaHumanCharacterEditorChangeTargetKeyPointCommandChange(
		const FMetaHumanCharacterTargetMeshKey& InTargetMeshKey,
		const FName& InKeyPointName,
		FMetaHumanCharacterTargetKeyPoints InOldTargetKeyPoints,
		FMetaHumanCharacterTargetKeyPoints InNewTargetKeyPoints,
		TNotNull<UInteractiveToolManager*> InToolManager)
		: TargetMeshKey(InTargetMeshKey)
		, KeyPointName(InKeyPointName)
		, OldTargetKeyPoints(InOldTargetKeyPoints)
		, NewTargetKeyPoints(InNewTargetKeyPoints)
		, ToolManager(InToolManager)
	{
	}

	virtual void Apply(UObject* InObject) override
	{
		ApplyChange(InObject, NewTargetKeyPoints);
	}

	virtual void Revert(UObject* InObject) override
	{
		ApplyChange(InObject, OldTargetKeyPoints);
	}

	virtual bool HasExpired(UObject* InObject) const override
	{
		// If the ToolManager is not valid anymore it means the asset editor was closed so mark the transaction as expired
		return !ToolManager.IsValid();
	}
	
protected:
	virtual void ApplyChange(UObject* InObject, const FMetaHumanCharacterTargetKeyPoints& InTargetKeyPoints)
	{
		if (UMetaHumanCharacter* Character = CastChecked<UMetaHumanCharacter>(InObject))
		{
			UMetaHumanCharacterEditorSubsystem::Get()->CommitTargetMeshKeypoints(Character, TargetMeshKey, InTargetKeyPoints);
		}
	}

private:
	FMetaHumanCharacterTargetMeshKey TargetMeshKey;
	FName KeyPointName;
	FMetaHumanCharacterTargetKeyPoints OldTargetKeyPoints;
	FMetaHumanCharacterTargetKeyPoints NewTargetKeyPoints;

	TWeakObjectPtr<UInteractiveToolManager> ToolManager;
};

// -----------------------------------------------------
// FKeyPointData implementation ------------------------
// -----------------------------------------------------

void FKeyPointData::Initialize(const FMetaHumanCharacterTargetKeyPoints& InCharacterTargetKeyPoints)
{
	TargetKeyPoints = InCharacterTargetKeyPoints;
	ManipulatorIDToKeyPointName.Empty();
	ManipulatorIDHitType.Empty();
	ManipulatorPositions.Empty();
}

bool FKeyPointData::KeyPointIndexExists(const FName& InName) const
{
	 if (const int32* VertexIndex = TargetKeyPoints.CharacterBodyVertexIndexes.Find(InName))
	 {
	 	return *VertexIndex != INDEX_NONE;
	 }
	
	 if (const int32* VertexIndex = TargetKeyPoints.CharacterHeadVertexIndexes.Find(InName))
	 {
	 	return *VertexIndex != INDEX_NONE;
	 }
 	return false;
 }

 bool FKeyPointData::KeyPointTargetExists(const FName& InName) const
 {
 	return TargetKeyPoints.TargetBodyPositions.Contains(InName) || TargetKeyPoints.TargetHeadPositions.Contains(InName);
 }

int32 FKeyPointData::GetCharacterManipulatorIndex(const FName& InName) const
{
	int32 CharacterManipulatorIndex = INDEX_NONE;
	for (int32 Index = 0; Index < ManipulatorIDToKeyPointName.Num(); Index++)
	{
		if (ManipulatorIDToKeyPointName[Index] == InName)
		{
			if (ManipulatorIDHitType[Index] == EHitMeshType::CharacterBody || ManipulatorIDHitType[Index] == EHitMeshType::CharacterHead)
			{
				CharacterManipulatorIndex = Index;
				break;
			}
		}
	}
	return CharacterManipulatorIndex;
}

int32 FKeyPointData::GetTargetManipulatorIndex(const FName& InName) const
{
	int32 TargetManipulatorIndex = INDEX_NONE;
	for (int32 Index = 0; Index < ManipulatorIDToKeyPointName.Num(); Index++)
	{
		if (ManipulatorIDToKeyPointName[Index] == InName)
		{
			if (ManipulatorIDHitType[Index] == EHitMeshType::TargetBody || ManipulatorIDHitType[Index] == EHitMeshType::TargetHead)
			{
				TargetManipulatorIndex = Index;
				break;
			}
		}
	}
	return TargetManipulatorIndex;
}

int32 FKeyPointData::GetCorrespondingManipulatorIndex(int32 InManipulatorIndex) const
{
	if (InManipulatorIndex == INDEX_NONE)
	{
		return INDEX_NONE;
	}
	
	int32 CorrespondingManipulatorIndex = INDEX_NONE;

	const FName ManipulatorName = ManipulatorIDToKeyPointName[InManipulatorIndex];
	for (int32 Index = 0; Index < ManipulatorIDToKeyPointName.Num(); Index++)
	{
		if (Index == InManipulatorIndex)
		{
			continue;
		}
		
		if (ManipulatorIDToKeyPointName[Index] == ManipulatorName)
		{
			CorrespondingManipulatorIndex = Index;
			break;
		}
	}
	return CorrespondingManipulatorIndex;
}

void FKeyPointData::AddTargetKeyPoint(const FName& InName, bool bInIsHead, const FVector& InTargetWorldPosition, const FTransform& InWorldToLocalTransform)
{	
	FVector3f LocalTargetPosition = FVector3f(InWorldToLocalTransform.TransformPosition(InTargetWorldPosition));
	if (bInIsHead)
	{
		TargetKeyPoints.TargetHeadPositions.Add(InName, LocalTargetPosition);
		ManipulatorIDHitType.Add(EHitMeshType::TargetHead);
	}
	else
	{
		TargetKeyPoints.TargetBodyPositions.Add(InName, LocalTargetPosition);
		ManipulatorIDHitType.Add(EHitMeshType::TargetBody);
	}

	ManipulatorIDToKeyPointName.Add(InName);
	ManipulatorPositions.Add(InTargetWorldPosition);
}

void FKeyPointData::AddCharacterKeyPoint(const FName& InName, int32 InCharacterVertexID, bool bInIsHead, const FVector& InCharacterPointPosition)
{
	if (bInIsHead)
	{
		TargetKeyPoints.CharacterHeadVertexIndexes.Add(InName, InCharacterVertexID);
		ManipulatorIDHitType.Add(EHitMeshType::CharacterHead);
	}
	else
	{
		TargetKeyPoints.CharacterBodyVertexIndexes.Add(InName, InCharacterVertexID);	
		ManipulatorIDHitType.Add(EHitMeshType::CharacterBody);
	}
	
	ManipulatorIDToKeyPointName.Add(InName);
	ManipulatorPositions.Add(InCharacterPointPosition);
}

void FKeyPointData::RemoveKeyPoint(int32 InManipulatorIndex)
{
	const FName KeyPointName = ManipulatorIDToKeyPointName[InManipulatorIndex];
	if (ManipulatorIDHitType[InManipulatorIndex] == EHitMeshType::TargetBody)
	{
		TargetKeyPoints.TargetBodyPositions.Remove(KeyPointName);
	}
	else if (ManipulatorIDHitType[InManipulatorIndex] == EHitMeshType::TargetHead)
	{
		TargetKeyPoints.TargetHeadPositions.Remove(KeyPointName);
	}
	else if (ManipulatorIDHitType[InManipulatorIndex] == EHitMeshType::CharacterBody)
	{
		TargetKeyPoints.CharacterBodyVertexIndexes.Remove(KeyPointName);		
	}
	else if (ManipulatorIDHitType[InManipulatorIndex] == EHitMeshType::CharacterHead)
	{
		TargetKeyPoints.CharacterHeadVertexIndexes.Remove(KeyPointName);		
	}
	
	ManipulatorIDToKeyPointName.RemoveAt(InManipulatorIndex);
	ManipulatorIDHitType.RemoveAt(InManipulatorIndex);
	ManipulatorPositions.RemoveAt(InManipulatorIndex);
}

void FKeyPointData::CopyToKeyPointCorrespondences(TMap<int32, FVector3f>& OutKeyPointCorrespondences) const
{
	OutKeyPointCorrespondences.Empty();
	for (const TPair<FName, int32>& NameVertexID : TargetKeyPoints.CharacterBodyVertexIndexes)
	{
		if (const FVector3f* TargetBodyPosition = TargetKeyPoints.TargetBodyPositions.Find(NameVertexID.Key))
		{
			OutKeyPointCorrespondences.Add(NameVertexID.Value, *TargetBodyPosition);
		}
		else if (const FVector3f* TargetHeadPosition = TargetKeyPoints.TargetHeadPositions.Find(NameVertexID.Key))
		{
			OutKeyPointCorrespondences.Add(NameVertexID.Value, *TargetHeadPosition);
		}
	}
}

bool FKeyPointData::GetKeyPointNameForManipulatorIndex(int32 InManipulatorIndex, FName& OutKeyPointName) const
{
	if (ManipulatorIDToKeyPointName.IsValidIndex(InManipulatorIndex))
	{
		OutKeyPointName = ManipulatorIDToKeyPointName[InManipulatorIndex];
		return true;
	}
	return false;
}

TArray<FVector> FKeyPointData::RebuildManipulatorPositions(const FTransform& InBodyComponentTransform,
	const FTransform& InHeadComponentTransform,
	TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> BodyState, 
	TSharedRef<const FMetaHumanCharacterIdentity::FState> FaceState)
{
	ManipulatorPositions.Empty();
	ManipulatorIDToKeyPointName.Empty();
	ManipulatorIDHitType.Empty();
	
	int32 NumManipulators = TargetKeyPoints.CharacterBodyVertexIndexes.Num() + TargetKeyPoints.CharacterHeadVertexIndexes.Num() + TargetKeyPoints.TargetBodyPositions.Num() + TargetKeyPoints.TargetHeadPositions.Num();
	ManipulatorPositions.Reserve(NumManipulators);
		
	TArray<FVector3f> BodyVertices = BodyState->GetVerticesAndVertexNormals().Vertices;
	TArray<FVector3f> FaceVertices = FaceState->Evaluate().Vertices;
	
	for (const TPair<FName, int32>& NameCharVertexIndexPair : TargetKeyPoints.CharacterBodyVertexIndexes)
	{
		if (const int32 VertexIndex = NameCharVertexIndexPair.Value; VertexIndex < BodyVertices.Num())
		{
			FVector BodyVertexPos = FVector(BodyVertices[VertexIndex][0], BodyVertices[VertexIndex][2], BodyVertices[VertexIndex][1]);
			ManipulatorPositions.Add(BodyVertexPos);
			ManipulatorIDToKeyPointName.Add(NameCharVertexIndexPair.Key);
			ManipulatorIDHitType.Add(EHitMeshType::CharacterBody);
		}
	}
	
	for (const TPair<FName, int32>& NameCharVertexIndexPair : TargetKeyPoints.CharacterHeadVertexIndexes)
	{
		if (const int32 VertexIndex = NameCharVertexIndexPair.Value; VertexIndex < FaceVertices.Num())
		{
			constexpr int32 LodIndex = 0;
			FVector3f HeadVertexPos = FaceState->GetVertex(FaceVertices, LodIndex, VertexIndex);
			ManipulatorPositions.Add(FVector(HeadVertexPos));
			ManipulatorIDToKeyPointName.Add(NameCharVertexIndexPair.Key);
			ManipulatorIDHitType.Add(EHitMeshType::CharacterHead);
		}
	}
	
	for (const TPair<FName, FVector3f>& NameTargetPosPair : TargetKeyPoints.TargetBodyPositions)
	{
		FVector TargetPos = InBodyComponentTransform.TransformPosition(FVector(NameTargetPosPair.Value));
		ManipulatorPositions.Add(TargetPos);
		ManipulatorIDToKeyPointName.Add(NameTargetPosPair.Key);
		ManipulatorIDHitType.Add(EHitMeshType::TargetBody);
	}
	
	for (const TPair<FName, FVector3f>& NameTargetPosPair : TargetKeyPoints.TargetHeadPositions)
	{
		FVector TargetPos = InHeadComponentTransform.TransformPosition(FVector(NameTargetPosPair.Value));
		ManipulatorPositions.Add(TargetPos);
		ManipulatorIDToKeyPointName.Add(NameTargetPosPair.Key);
		ManipulatorIDHitType.Add(EHitMeshType::TargetHead);
	}
	
	return ManipulatorPositions;
}

void FKeyPointData::UpdateCharacterManipulatorPositions(const TArray<FVector3f>& InBodyVertices, 
	const TArray<FVector3f>& InFaceVertices,
	TSharedRef<const FMetaHumanCharacterIdentity::FState> InFaceState)
{
	for (int32 ManipulatorIndex = 0; ManipulatorIndex < ManipulatorIDToKeyPointName.Num(); ManipulatorIndex++)
	{
		if (ManipulatorIDHitType[ManipulatorIndex] == EHitMeshType::CharacterBody || ManipulatorIDHitType[ManipulatorIndex] == EHitMeshType::CharacterHead)
		{
			const FName& ManipulatorName = ManipulatorIDToKeyPointName[ManipulatorIndex];		
			for (const TPair<FName, int32>& NameCharVertexIndexPair : TargetKeyPoints.CharacterBodyVertexIndexes)
			{
				if (NameCharVertexIndexPair.Key == ManipulatorName)
				{
					const int32 BodyVertexIndex = NameCharVertexIndexPair.Value;
					if (BodyVertexIndex < InBodyVertices.Num())
					{
						FVector BodyVertexPos = FVector(InBodyVertices[BodyVertexIndex][0], InBodyVertices[BodyVertexIndex][2], InBodyVertices[BodyVertexIndex][1]);
						ManipulatorPositions[ManipulatorIndex] = BodyVertexPos;
					}
					break;
				}
			}
		
			for (const TPair<FName, int32>& NameCharVertexIndexPair : TargetKeyPoints.CharacterHeadVertexIndexes)
			{
				if (NameCharVertexIndexPair.Key == ManipulatorName)
				{
					const int32 FaceVertexIndex = NameCharVertexIndexPair.Value;
					if (FaceVertexIndex < InFaceVertices.Num())
					{
						constexpr int32 LodIndex = 0;
						FVector FaceVertexPos =  FVector(InFaceState->GetVertex(InFaceVertices, LodIndex, FaceVertexIndex));
						ManipulatorPositions[ManipulatorIndex] = FaceVertexPos;
					}
					break;
				}
			}
		}
		
	}
}

// ---------------------------------------------------------------
// UMeshTarget3DKeyPointMechanic implementation ------------------
// ---------------------------------------------------------------

void UMeshTarget3DKeyPointMechanic::Setup(UInteractiveTool* InParentTool)
{
	Super::Setup(InParentTool);
	
	if (UInteractiveToolManager* ToolManager = ParentTool->GetToolManager())
	{
		if (IToolsContextQueriesAPI* QueriesAPI = ToolManager->GetContextQueriesAPI())
		{
			TargetWorld = QueriesAPI->GetCurrentEditingWorld();
		}
	}

	if (TargetWorld)
	{
		// Spawn an actor used as a container for the manipulator components
		ManipulatorsActor = TargetWorld->SpawnActor<AInternalToolFrameworkActor>(FVector::ZeroVector, FRotator::ZeroRotator);
	}
	
	MeshEditingToolProperties = NewObject<UMetaHumanCharacterEditorMeshEditingToolProperties>(this);
}

void UMeshTarget3DKeyPointMechanic::Shutdown()
{
	Super::Shutdown();
	Clear();
	
	if (ManipulatorsActor != nullptr)
	{
		ManipulatorsActor->Destroy();
		ManipulatorsActor = nullptr;
	}
}

void UMeshTarget3DKeyPointMechanic::Initialize(TObjectPtr<UMetaHumanCharacter> InMetaHumanCharacter,
	const FMetaHumanCharacterTargetMeshKey& InTargetMeshKey,
	TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> InBodyState, 
	TSharedRef<const FMetaHumanCharacterIdentity::FState> InFaceState,
	TObjectPtr<UMetaHumanCharacterEditorMeshImportTargetScene> InMeshTargetScene)
{
	MetaHumanCharacter = InMetaHumanCharacter;
	TargetMeshKey = InTargetMeshKey;
	MeshTargetScene = InMeshTargetScene;
	if (MeshTargetScene)
	{
		TargetBodyComponentTransform = MeshTargetScene->GetBodyComponentTransform();	
		TargetHeadComponentTransform = MeshTargetScene->GetHeadComponentTransform();	
	}	
	RebuildKeyPointData(InBodyState, InFaceState);
	bIsInitialized = true;
}

void UMeshTarget3DKeyPointMechanic::RebuildKeyPointData(TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> InBodyState, 
                                                        TSharedRef<const FMetaHumanCharacterIdentity::FState> InFaceState)
{
	FName SelectedName;
	EHitMeshType SelectedMeshType = EHitMeshType::None; 
	if (SelectedManipulator != INDEX_NONE)
	{
		// Keep existing selected manipulator
		SelectedName = KeyPointData.ManipulatorIDToKeyPointName[SelectedManipulator];
		SelectedMeshType = KeyPointData.ManipulatorIDHitType[SelectedManipulator];
	}
		
	SetHoveredManipulator(INDEX_NONE);
	SetDraggingManipulator(INDEX_NONE);
	SelectedManipulator = INDEX_NONE;	
	KeyPointData.Initialize(UE::MetaHuman::GetCharacterTargetKeyPoints(MetaHumanCharacter, TargetMeshKey));
	KeyPointData.RebuildManipulatorPositions(TargetBodyComponentTransform, TargetHeadComponentTransform, InBodyState, InFaceState);
	RecreateManipulators();

	if (SelectedMeshType != EHitMeshType::None)
	{
		const int32 NewSelectedIndex = (SelectedMeshType == EHitMeshType::TargetBody || SelectedMeshType == EHitMeshType::TargetHead) ? KeyPointData.GetTargetManipulatorIndex(SelectedName) : KeyPointData.GetCharacterManipulatorIndex(SelectedName);
		SelectManipulator(NewSelectedIndex);
	}
}

void UMeshTarget3DKeyPointMechanic::RecreateManipulators()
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
		SelectManipulator(INDEX_NONE);

		for (int32 ManipulatorIndex = 0; ManipulatorIndex < KeyPointData.ManipulatorPositions.Num(); ++ManipulatorIndex)
		{
			const FVector& ManipulatorPosition = KeyPointData.ManipulatorPositions[ManipulatorIndex];
			bool bIsCharacter = KeyPointData.ManipulatorIDHitType[ManipulatorIndex] == EHitMeshType::CharacterHead || KeyPointData.ManipulatorIDHitType[ManipulatorIndex] == EHitMeshType::CharacterBody;
			CreateManipulator(ManipulatorPosition, bIsCharacter);
		}
	}
}

void UMeshTarget3DKeyPointMechanic::Clear()
{
	FMetaHumanCharacterTargetKeyPoints EmptyKeyPoints;
	KeyPointData.Initialize(EmptyKeyPoints);
	HoveredManipulator = INDEX_NONE;
	DraggingManipulator = INDEX_NONE;
	SelectedManipulator = INDEX_NONE;
	RecreateManipulators(); // Clear Manipulators
	bIsInitialized = false;
}

void UMeshTarget3DKeyPointMechanic::RemoveAllKeyPoints()
{
	KeyPointData.TargetKeyPoints = FMetaHumanCharacterTargetKeyPoints();
	KeyPointData.ManipulatorIDToKeyPointName.Reset();
	KeyPointData.ManipulatorIDHitType.Reset();
	KeyPointData.ManipulatorPositions.Reset();

	HoveredManipulator = INDEX_NONE;
	DraggingManipulator = INDEX_NONE;
	SelectedManipulator = INDEX_NONE;

	RecreateManipulators();
}

void UMeshTarget3DKeyPointMechanic::DrawHUD(FCanvas* InCanvas, IToolsContextRenderAPI* InRenderAPI)
{
	if (!InCanvas || !InRenderAPI)
	{
		return;
	}

	const FSceneView* SceneView = InRenderAPI->GetSceneView();
	if (!SceneView)
	{
		return;
	}

	// Choose a font and color
	UFont* Font = GEngine ? GEngine->GetSmallFont() : nullptr;
	const FLinearColor TextColor = FLinearColor::White;
	const float DPIScale = InCanvas->GetDPIScale();

	for (int32 ManipulatorIndex = 0; ManipulatorIndex < KeyPointData.ManipulatorPositions.Num(); ++ManipulatorIndex)
	{
		if (!IsManipulatorVisible(SceneView, ManipulatorIndex))
		{
			continue;
		}
		
		FVector ManipulatorPosition = KeyPointData.ManipulatorPositions[ManipulatorIndex];		
		FVector2D Manipulator2DPixelLocation;
		if (SceneView->WorldToPixel(ManipulatorPosition, Manipulator2DPixelLocation))
		{
			const FVector2D ScreenOffset(12.0f, -12.0f);
			FVector2D Text2DLocation = (Manipulator2DPixelLocation / DPIScale) + ScreenOffset;
			const FString Label = KeyPointData.ManipulatorIDToKeyPointName[ManipulatorIndex].ToString();
			
			InCanvas->DrawShadowedString(Text2DLocation.X, Text2DLocation.Y, *Label, Font, TextColor);
		}
	}
}

void UMeshTarget3DKeyPointMechanic::Render(IToolsContextRenderAPI* InRenderAPI)
{
	const UMetaHumanCharacterEditorMeshImportTool* OwnerTool = Cast<UMetaHumanCharacterEditorMeshImportTool>(ParentTool.Get());
	const UMetaHumanCharacterEditorMeshImportToolProperties* ToolProperties = OwnerTool ? OwnerTool->GetMeshImportProperties() : nullptr;
	if (!ToolProperties || !ToolProperties->bShowConnectionLines || SelectedManipulator == INDEX_NONE)
	{
		return;
	}

	if (int32 CorrespondingManipulator = KeyPointData.GetCorrespondingManipulatorIndex(SelectedManipulator); CorrespondingManipulator != INDEX_NONE)
	{
		if (FPrimitiveDrawInterface* PDI = InRenderAPI->GetPrimitiveDrawInterface())
		{
			FVector Start = KeyPointData.ManipulatorPositions[SelectedManipulator];
			FVector End = KeyPointData.ManipulatorPositions[CorrespondingManipulator];
			PDI->DrawLine(Start, End, FLinearColor(1.0, 0.2, 0.2), SDPG_MAX, 0.0f);
		}
	}
}

void UMeshTarget3DKeyPointMechanic::SetCharacterManipulatorsVisibility(bool bVisible)
{
	bCharacterManipulatorsVisible = bVisible;
	
	for (int32 ManipulatorIndex = 0; ManipulatorIndex < ManipulatorComponents.Num(); ++ManipulatorIndex)
	{
		EHitMeshType HitType = KeyPointData.ManipulatorIDHitType[ManipulatorIndex];
		if (HitType == EHitMeshType::CharacterBody || HitType == EHitMeshType::CharacterHead)
		{
			UStaticMeshComponent* ManipulatorComponent = ManipulatorComponents[ManipulatorIndex];
			ManipulatorComponent->SetVisibility(bVisible);
		}
	}
}

void UMeshTarget3DKeyPointMechanic::SetTargetManipulatorsVisibility(bool bVisible)
{
	bTargetManipulatorsVisible = bVisible;
	
	for (int32 ManipulatorIndex = 0; ManipulatorIndex < ManipulatorComponents.Num(); ++ManipulatorIndex)
	{
		EHitMeshType HitType = KeyPointData.ManipulatorIDHitType[ManipulatorIndex];
		if (HitType == EHitMeshType::TargetBody || HitType == EHitMeshType::TargetHead)
		{
			UStaticMeshComponent* ManipulatorComponent = ManipulatorComponents[ManipulatorIndex];
			ManipulatorComponent->SetVisibility(bVisible);
		}
	}
}

void UMeshTarget3DKeyPointMechanic::SetCharacterManipulatorsColor(FLinearColor InColor)
{
	for (int32 ManipulatorIndex = 0; ManipulatorIndex < ManipulatorComponents.Num(); ++ManipulatorIndex)
	{
		EHitMeshType HitType = KeyPointData.ManipulatorIDHitType[ManipulatorIndex];
		if (HitType == EHitMeshType::CharacterBody || HitType == EHitMeshType::CharacterHead)
		{
			UStaticMeshComponent* ManipulatorComponent = ManipulatorComponents[ManipulatorIndex];
			UMaterialInstanceDynamic* ManipulatorMaterialInstance = CastChecked<UMaterialInstanceDynamic>(ManipulatorComponent->GetMaterial(0));
			ManipulatorMaterialInstance->SetVectorParameterValue(TEXT("Color"), InColor);
		}
	}
}

void UMeshTarget3DKeyPointMechanic::SetTargetManipulatorsColor(FLinearColor InColor)
{
	for (int32 ManipulatorIndex = 0; ManipulatorIndex < ManipulatorComponents.Num(); ++ManipulatorIndex)
	{
		EHitMeshType HitType = KeyPointData.ManipulatorIDHitType[ManipulatorIndex];
		if (HitType == EHitMeshType::TargetBody || HitType == EHitMeshType::TargetHead)
		{
			UStaticMeshComponent* ManipulatorComponent = ManipulatorComponents[ManipulatorIndex];
			UMaterialInstanceDynamic* ManipulatorMaterialInstance = CastChecked<UMaterialInstanceDynamic>(ManipulatorComponent->GetMaterial(0));
			ManipulatorMaterialInstance->SetVectorParameterValue(TEXT("Color"), InColor);
		}
	}
}

void UMeshTarget3DKeyPointMechanic::SetManipulatorsScale(float Scale)
{
	for (int32 ManipulatorIndex = 0; ManipulatorIndex < ManipulatorComponents.Num(); ++ManipulatorIndex)
	{
		const float GizmoScale = GetManipulatorScale();
		UStaticMeshComponent* ManipulatorComponent = ManipulatorComponents[ManipulatorIndex];
		ManipulatorComponent->SetWorldScale3D(FVector{ GizmoScale * Scale });
	}
}

bool UMeshTarget3DKeyPointMechanic::HitTest(const FRay& InRay, FHitResult& OutHit)
{	
	const FVector StartPoint = InRay.Origin;
	const FVector EndPoint = InRay.PointAt(HALF_WORLD_MAX);
	
	int32 NewHoveredManipulatorIndex = INDEX_NONE;
	float Distance = -1;
	
	for (int32 ManipulatorIndex = 0; ManipulatorIndex < ManipulatorComponents.Num(); ++ManipulatorIndex)
	{
		UStaticMeshComponent* ManipulatorComponent = ManipulatorComponents[ManipulatorIndex];

		const bool bTraceComplex = false;
		if (ManipulatorComponent->LineTraceComponent(OutHit, StartPoint, EndPoint, FCollisionQueryParams(SCENE_QUERY_STAT(HitTest), bTraceComplex)))
		{
			// Store the index of the manipulator that was hit and the hit distance, which is
			// used to calculate the movement delta of the gizmo translation
			if(Distance == -1 || OutHit.Distance < Distance)
			{
				NewHoveredManipulatorIndex = ManipulatorIndex;
				Distance = OutHit.Distance;
			}
		}
	}
	
	SetHoveredManipulator(NewHoveredManipulatorIndex);	
	return NewHoveredManipulatorIndex != INDEX_NONE;
}

void UMeshTarget3DKeyPointMechanic::OnBeginDrag(bool bCtrlModifier)
{
	if (!bIsInitialized)
	{
		return;
	}
	
	bCtrlToggledOnBeginDrag = bCtrlModifier;
	SetDraggingManipulator(HoveredManipulator);
	BeginDragTargetKeyPoints = KeyPointData.TargetKeyPoints;

	if (!bCtrlToggledOnBeginDrag)
	{
		SelectManipulator(HoveredManipulator);
	}
}

bool UMeshTarget3DKeyPointMechanic::OnEndDrag(const FMetaHumanTargetHitResult& InHitResult)
{
	if (!bIsInitialized)
	{
		return false;
	}
	
	bool bCommitCommandChange = false;
	FText CommandChangeDescription;
	FName KeyPointName;
	
	if (bCtrlToggledOnBeginDrag)
	{
		if (DraggingManipulator != INDEX_NONE)
		{
			KeyPointName = KeyPointData.ManipulatorIDToKeyPointName[DraggingManipulator];
			if (KeyPointData.ManipulatorIDHitType[DraggingManipulator] == EHitMeshType::TargetBody)
			{
				KeyPointData.TargetKeyPoints.TargetBodyPositions.Remove(KeyPointName);
			}
			else if (KeyPointData.ManipulatorIDHitType[DraggingManipulator] == EHitMeshType::TargetHead)
			{
				KeyPointData.TargetKeyPoints.TargetHeadPositions.Remove(KeyPointName);
			}
			else if (KeyPointData.ManipulatorIDHitType[DraggingManipulator] == EHitMeshType::CharacterBody)
			{
				KeyPointData.TargetKeyPoints.CharacterBodyVertexIndexes.Remove(KeyPointName);		
			}
			else if (KeyPointData.ManipulatorIDHitType[DraggingManipulator] == EHitMeshType::CharacterHead)
			{
				KeyPointData.TargetKeyPoints.CharacterHeadVertexIndexes.Remove(KeyPointName);		
			}
			
			KeyPointData.ManipulatorIDToKeyPointName.RemoveAt(DraggingManipulator);
			KeyPointData.ManipulatorIDHitType.RemoveAt(DraggingManipulator);
			KeyPointData.ManipulatorPositions.RemoveAt(DraggingManipulator);
			
			RecreateManipulators();
			
			//Remove key point command change
			CommandChangeDescription = LOCTEXT("RemoveTargetKeyPointCommandChange", "Remove Key Point");
			bCommitCommandChange = true;
		}
		else
		{
			if (SelectedManipulator != INDEX_NONE)
			{
				bool SelectedIsCharacter = KeyPointData.ManipulatorIDHitType[SelectedManipulator] == EHitMeshType::CharacterBody || KeyPointData.ManipulatorIDHitType[SelectedManipulator] == EHitMeshType::CharacterHead;
				bool HitMeshIsCharacter = InHitResult.HitMeshType == EHitMeshType::CharacterBody || InHitResult.HitMeshType == EHitMeshType::CharacterHead;
				if (SelectedIsCharacter != HitMeshIsCharacter)
				{
					KeyPointName = KeyPointData.ManipulatorIDToKeyPointName[SelectedManipulator];	
				}
			}
			if (KeyPointName.IsNone())
			{
				int32 MaxNumber = 0;
				for (const FName& OtherName : KeyPointData.ManipulatorIDToKeyPointName)
				{
					int32 OtherNum = FCString::Atoi(*OtherName.ToString());
					MaxNumber = FMath::Max(MaxNumber, OtherNum);
				}
				KeyPointName = FName(FString::FromInt(MaxNumber + 1));
			}
			
			if (InHitResult.HitMeshType == EHitMeshType::TargetBody || InHitResult.HitMeshType == EHitMeshType::TargetHead)
			{
				if (int32 ManipulatorIndex = KeyPointData.GetTargetManipulatorIndex(KeyPointName); ManipulatorIndex != INDEX_NONE)
				{
					UpdateManipulatorPosition(InHitResult, ManipulatorIndex);
				}
				else
				{
					const bool bIsTargetHead = InHitResult.HitMeshType == EHitMeshType::TargetHead;
					FTransform WorldToLocalTransform = bIsTargetHead ? TargetHeadComponentTransform.Inverse() : TargetBodyComponentTransform.Inverse();
					KeyPointData.AddTargetKeyPoint(KeyPointName, bIsTargetHead, InHitResult.HitResult.Location, WorldToLocalTransform);
					
					CreateManipulator(InHitResult.HitResult.Location, false);
					int32 AddedIndex = ManipulatorComponents.Num() - 1;
					SelectManipulator(AddedIndex);
				}
			}
			else if (InHitResult.HitMeshType == EHitMeshType::CharacterBody || InHitResult.HitMeshType == EHitMeshType::CharacterHead)
			{
				if (int32 ManipulatorIndex = KeyPointData.GetCharacterManipulatorIndex(KeyPointName); ManipulatorIndex != INDEX_NONE)
				{
					UpdateManipulatorPosition(InHitResult, ManipulatorIndex);
				}
				else
				{
					const bool bIsCharacterHead = InHitResult.HitMeshType == EHitMeshType::CharacterHead;
					KeyPointData.AddCharacterKeyPoint(KeyPointName, InHitResult.HitVertexID, bIsCharacterHead, InHitResult.HitResult.Location);
	
					CreateManipulator(InHitResult.HitResult.Location, true);
					int32 AddedIndex = ManipulatorComponents.Num() - 1;
					SelectManipulator(AddedIndex);
				}
			}
			
			//Add key point command change
			CommandChangeDescription = LOCTEXT("AddTargetKeyPointCommandChange", "Add Key Point");
			bCommitCommandChange = true;
		}
	}
	else if (DraggingManipulator != INDEX_NONE)
	{
		if (BeginDragTargetKeyPoints != KeyPointData.TargetKeyPoints)
		{
			//Move key point command change
			CommandChangeDescription = LOCTEXT("MoveTargetKeyPointCommandChange", "Move Key Point");
			KeyPointName = KeyPointData.ManipulatorIDToKeyPointName[DraggingManipulator];
			bCommitCommandChange = true;
		}
	}

	if (bCommitCommandChange)
	{
		UMetaHumanCharacterEditorSubsystem::Get()->CommitTargetMeshKeypoints(MetaHumanCharacter, TargetMeshKey, KeyPointData.TargetKeyPoints);
		
		UInteractiveToolManager* ToolManager = GetParentTool()->GetToolManager();
		TUniquePtr<FMetaHumanCharacterEditorChangeTargetKeyPointCommandChange> CommandChange = MakeUnique<FMetaHumanCharacterEditorChangeTargetKeyPointCommandChange>(TargetMeshKey, 
			KeyPointName, 
			BeginDragTargetKeyPoints,
			KeyPointData.TargetKeyPoints,
			ToolManager);
		ToolManager->GetContextTransactionsAPI()->AppendChange(MetaHumanCharacter, MoveTemp(CommandChange), CommandChangeDescription);
	}
	
	SetDraggingManipulator(INDEX_NONE);
	return true;
}

bool UMeshTarget3DKeyPointMechanic::IsDraggingManipulator() const
{
	return DraggingManipulator != INDEX_NONE;
}

EHitMeshType UMeshTarget3DKeyPointMechanic::GetDraggingManipulatorHitMeshType() const
{
	EHitMeshType HitMeshType = EHitMeshType::None;
	if (DraggingManipulator != INDEX_NONE && DraggingManipulator < KeyPointData.ManipulatorIDHitType.Num())
	{
		HitMeshType =  KeyPointData.ManipulatorIDHitType[DraggingManipulator];
	}
	return HitMeshType;
}

void UMeshTarget3DKeyPointMechanic::UpdateDraggingManipulatorPosition(const FMetaHumanTargetHitResult& InHitResult)
{
	if (DraggingManipulator != INDEX_NONE)
	{
		UpdateManipulatorPosition(InHitResult, DraggingManipulator);
	}
}

void UMeshTarget3DKeyPointMechanic::UpdateManipulatorPosition(const FMetaHumanTargetHitResult& InHitResult, int32 InManipulatorIndex)
{
	FName ManipulatorName = KeyPointData.ManipulatorIDToKeyPointName[InManipulatorIndex];
		
		if (KeyPointData.ManipulatorIDHitType[InManipulatorIndex] != InHitResult.HitMeshType)
		{
			// Deal with change from face to body hit or vice versa
			KeyPointData.ManipulatorIDHitType[InManipulatorIndex] = InHitResult.HitMeshType;
			if (InHitResult.HitMeshType == EHitMeshType::TargetBody)
			{
				if (int32 Removed = KeyPointData.TargetKeyPoints.TargetHeadPositions.Remove(ManipulatorName); Removed > 0)
				{
					FTransform WorldToLocalTransform = TargetBodyComponentTransform.Inverse();
					FVector3f LocalTargetPosition = FVector3f(WorldToLocalTransform.TransformPosition(InHitResult.HitResult.Location));
					KeyPointData.TargetKeyPoints.TargetBodyPositions.Add(ManipulatorName, LocalTargetPosition);
				}
			}
			else if (InHitResult.HitMeshType == EHitMeshType::TargetHead)
			{
				if (int32 Removed = KeyPointData.TargetKeyPoints.TargetBodyPositions.Remove(ManipulatorName); Removed > 0)
				{
					FTransform WorldToLocalTransform = TargetHeadComponentTransform.Inverse();
					FVector3f LocalTargetPosition = FVector3f(WorldToLocalTransform.TransformPosition(InHitResult.HitResult.Location));
					KeyPointData.TargetKeyPoints.TargetHeadPositions.Add(ManipulatorName, LocalTargetPosition);
				}
			}
			else if (InHitResult.HitMeshType == EHitMeshType::CharacterBody)
			{
				if (int32 Removed = KeyPointData.TargetKeyPoints.CharacterHeadVertexIndexes.Remove(ManipulatorName); Removed > 0)
				{
					KeyPointData.TargetKeyPoints.CharacterBodyVertexIndexes.Add(ManipulatorName, InHitResult.HitVertexID);
				}
			}
			else if (InHitResult.HitMeshType == EHitMeshType::CharacterHead)
			{
				if (int32 Removed = KeyPointData.TargetKeyPoints.CharacterBodyVertexIndexes.Remove(ManipulatorName); Removed > 0)
				{
					KeyPointData.TargetKeyPoints.CharacterHeadVertexIndexes.Add(ManipulatorName, InHitResult.HitVertexID);
				}
			}
		}
		
		if (InHitResult.HitMeshType == EHitMeshType::TargetBody)
		{
			if (FVector3f* TargetPos = KeyPointData.TargetKeyPoints.TargetBodyPositions.Find(ManipulatorName))
			{
				FTransform WorldToLocalTransform = TargetBodyComponentTransform.Inverse();
				FVector3f LocalTargetPosition = FVector3f(WorldToLocalTransform.TransformPosition(InHitResult.HitResult.Location));
				*TargetPos = LocalTargetPosition;
			}
		}
		else if (InHitResult.HitMeshType == EHitMeshType::TargetHead)
		{
			if (FVector3f* TargetPos = KeyPointData.TargetKeyPoints.TargetHeadPositions.Find(ManipulatorName))
			{
				FTransform WorldToLocalTransform = TargetHeadComponentTransform.Inverse();
				FVector3f LocalTargetPosition = FVector3f(WorldToLocalTransform.TransformPosition(InHitResult.HitResult.Location));
				*TargetPos = LocalTargetPosition;
			}
		}
		else if (InHitResult.HitMeshType == EHitMeshType::CharacterBody)
		{
			if (int32* VertexIndex = KeyPointData.TargetKeyPoints.CharacterBodyVertexIndexes.Find(ManipulatorName))
			{
				*VertexIndex = InHitResult.HitVertexID;
			}
		}
		else if (InHitResult.HitMeshType == EHitMeshType::CharacterHead)
		{
			if (int32* VertexIndex = KeyPointData.TargetKeyPoints.CharacterHeadVertexIndexes.Find(ManipulatorName))
			{
				*VertexIndex = InHitResult.HitVertexID;
			}
		}
		
		KeyPointData.ManipulatorPositions[InManipulatorIndex] = InHitResult.HitResult.Location;
		ManipulatorComponents[InManipulatorIndex]->SetWorldLocation(InHitResult.HitResult.Location);
}

void UMeshTarget3DKeyPointMechanic::UpdateComponentTransform()
{
	if (!bIsInitialized)
	{
		return;
	}
	
	if (MeshTargetScene)
	{
		TargetBodyComponentTransform = MeshTargetScene->GetBodyComponentTransform();	
		TargetHeadComponentTransform = MeshTargetScene->GetHeadComponentTransform();	
	}

	for (int32 ManipulatorIndex = 0; ManipulatorIndex < ManipulatorComponents.Num(); ++ManipulatorIndex)
	{
		FName KeyPointName;
		if (KeyPointData.GetKeyPointNameForManipulatorIndex(ManipulatorIndex, KeyPointName))
		{
		
			EHitMeshType HitType = KeyPointData.ManipulatorIDHitType[ManipulatorIndex];
			if (HitType == EHitMeshType::TargetBody)
			{
				if (FVector3f* LocalPos = KeyPointData.TargetKeyPoints.TargetBodyPositions.Find(KeyPointName))
				{
					FVector WorldPos = TargetBodyComponentTransform.TransformPosition(FVector(*LocalPos));
					ManipulatorComponents[ManipulatorIndex]->SetWorldLocation(WorldPos);
					KeyPointData.ManipulatorPositions[ManipulatorIndex] = WorldPos;
				}
			}
			else if (HitType == EHitMeshType::TargetHead)
			{
				if (FVector3f* LocalPos = KeyPointData.TargetKeyPoints.TargetHeadPositions.Find(KeyPointName))
				{
					FVector WorldPos = TargetHeadComponentTransform.TransformPosition(FVector(*LocalPos));
					ManipulatorComponents[ManipulatorIndex]->SetWorldLocation(WorldPos);
					KeyPointData.ManipulatorPositions[ManipulatorIndex] = WorldPos;
				}
			}
		}
	}
}

void UMeshTarget3DKeyPointMechanic::UpdateCharacterManipulatorPositions(const TArray<FVector3f>& InBodyVertices, 
	const TArray<FVector3f>& InFaceVertices,
	TSharedRef<const FMetaHumanCharacterIdentity::FState> InFaceState)
{
	KeyPointData.UpdateCharacterManipulatorPositions(InBodyVertices, InFaceVertices, InFaceState);
	for (int32 ManipulatorIndex = 0; ManipulatorIndex < ManipulatorComponents.Num(); ++ManipulatorIndex)
	{
		ManipulatorComponents[ManipulatorIndex]->SetWorldLocation(KeyPointData.ManipulatorPositions[ManipulatorIndex]);
	}
}

void UMeshTarget3DKeyPointMechanic::CreateManipulator(const FVector& InPosition, bool bInIsCharacter)
{
	const UMetaHumanCharacterEditorMeshImportTool* OwnerTool = Cast<UMetaHumanCharacterEditorMeshImportTool>(ParentTool.Get());
	const UMetaHumanCharacterEditorMeshImportToolProperties* ToolProperties = OwnerTool ? OwnerTool->GetMeshImportProperties() : nullptr;
	if (!ManipulatorsActor || !ToolProperties)
	{
		return;
	}
	
	UStaticMesh* ManipulatorMesh  = GetManipulatorMesh(bInIsCharacter);
	check(ManipulatorMesh );

	// Use different material for landmarks
	UMaterialInterface* ManipulatorMaterial = GetManipulatorMaterial(bInIsCharacter);
	check(ManipulatorMaterial);

	const float GizmoScale = GetManipulatorScale();

	UStaticMeshComponent* ManipulatorComponent = NewObject<UStaticMeshComponent>(ManipulatorsActor);
	ManipulatorComponent->SetStaticMesh(ManipulatorMesh );
	ManipulatorComponent->SetWorldScale3D(FVector{ GizmoScale * MeshEditingToolProperties->Size});
	ManipulatorComponent->SetWorldLocation(InPosition);
	ManipulatorComponent->SetWorldLocation(InPosition);
	ManipulatorComponent->SetCastShadow(false);
	ManipulatorComponent->SetupAttachment(ManipulatorsActor->GetRootComponent());
	UMaterialInstanceDynamic* MaterialInstance = ManipulatorComponent->CreateAndSetMaterialInstanceDynamicFromMaterial(0, ManipulatorMaterial);
	if(MaterialInstance)
	{
		const FLinearColor ManipulatorColor = bInIsCharacter ? ToolProperties->MHKeyPointsColor : ToolProperties->CustomKeyPointsColor;
		MaterialInstance->SetVectorParameterValue(TEXT("Color"), ManipulatorColor);
	}
	ManipulatorComponent->RegisterComponent();

	bool bIsVisible = bInIsCharacter ? bCharacterManipulatorsVisible : bTargetManipulatorsVisible;
	ManipulatorComponent->SetVisibility(bIsVisible);

	ManipulatorComponents.Add(ManipulatorComponent);
}

UStaticMesh* UMeshTarget3DKeyPointMechanic::GetManipulatorMesh(bool bInIsCharacterMesh) const
{
	UStaticMesh* KeyPointManipulatorMesh = nullptr;

	const UMetaHumanCharacterEditorSettings* Settings = GetDefault<UMetaHumanCharacterEditorSettings>();
	if (bInIsCharacterMesh && !Settings->KeyPointCharacterManipulatorMesh.IsNull())
	{
		KeyPointManipulatorMesh = Settings->KeyPointCharacterManipulatorMesh.LoadSynchronous();
	}
	else if (!Settings->KeyPointTargetManipulatorMesh.IsNull())
	{
		KeyPointManipulatorMesh = Settings->KeyPointTargetManipulatorMesh.LoadSynchronous();
	}
	else
	{
		// Fallback to a simple sphere
		KeyPointManipulatorMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Script/Engine.StaticMesh'/Engine/BasicShapes/Sphere.Sphere'"));
	}

	check(KeyPointManipulatorMesh);
	return KeyPointManipulatorMesh;
}

UMaterialInterface* UMeshTarget3DKeyPointMechanic::GetManipulatorMaterial(bool bInIsCharacterMaterial) const
{
	UMaterialInterface* KeyPointManipulatorMaterial = nullptr;

	const UMetaHumanCharacterEditorSettings* Settings = GetDefault<UMetaHumanCharacterEditorSettings>();
	if (bInIsCharacterMaterial && !Settings->KeyPointCharacterManipulatorMesh.IsNull())
	{
		KeyPointManipulatorMaterial = Settings->KeyPointCharacterManipulatorMesh->GetMaterial(0);
	}
	else if (!Settings->KeyPointTargetManipulatorMesh.IsNull())
	{
		KeyPointManipulatorMaterial = Settings->KeyPointTargetManipulatorMesh->GetMaterial(0);
	}
	else
	{
		// Fallback to a simple material
		KeyPointManipulatorMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.Material'/" UE_PLUGIN_NAME "/Tools/M_MoveTool_Gizmo.M_MoveTool_Gizmo'"));
	}

	check(KeyPointManipulatorMaterial);
	return KeyPointManipulatorMaterial;
}

float UMeshTarget3DKeyPointMechanic::GetManipulatorScale() const
{
	return 0.004f;
}

bool UMeshTarget3DKeyPointMechanic::IsManipulatorVisible(const FSceneView* InSceneView, int32 InManipulatorIndex) const
{
	if (InSceneView && InManipulatorIndex < ManipulatorComponents.Num())
	{
		UStaticMeshComponent* Manipulator = ManipulatorComponents[InManipulatorIndex];
		if (!Manipulator || !Manipulator->IsVisible())
		{
			return false;
		}

		FVector ManipulatorPosition = KeyPointData.ManipulatorPositions[InManipulatorIndex];
		if (!InSceneView->ViewFrustum.IntersectPoint(ManipulatorPosition))
		{
			return false;
		}
		
		if (MeshTargetScene)
		{
			FVector Origin = InSceneView->ViewMatrices.GetViewOrigin();
			FVector Direction = (ManipulatorPosition - Origin).GetSafeNormal();
			FRay ManipulatorRay(Origin, Direction);	
			
			constexpr bool bTestTarget = true;
			constexpr bool bTestChar = true;
			constexpr bool bSelectVertexId = false;
			FMetaHumanTargetHitResult HitTestResult;
			if (MeshTargetScene->HitTestMesh(ManipulatorRay, bTestTarget, bTestChar, bSelectVertexId, HitTestResult))
			{
				double MeshDistance = HitTestResult.HitResult.Distance;
				double ManipulatorDistance = FVector::Dist(ManipulatorPosition, Origin);
				constexpr double ToleranceDistance = 3;
				if (MeshDistance < ManipulatorDistance - ToleranceDistance)
				{
					return false;
				}
			}
		}

		return true;
	}
	
	return false;
}

void UMeshTarget3DKeyPointMechanic::SelectManipulator(int32 InManipulatorIndex)
{
	SelectedManipulator = InManipulatorIndex;
	FName KeyPointName;
	if (SelectedManipulator != INDEX_NONE)
	{
		KeyPointName = KeyPointData.ManipulatorIDToKeyPointName[SelectedManipulator];
	}

	for (int32 Index = 0; Index < ManipulatorComponents.Num(); ++Index)
	{
		float MarkedValue = 0.0f;
		if (Index == SelectedManipulator)
		{
			MarkedValue = 1.0f;
		}
		else if (KeyPointData.ManipulatorIDToKeyPointName[Index] == KeyPointName)
		{
			MarkedValue = 0.5f;
		}

		UMaterialInstanceDynamic* ManipulatorMaterialInstance = CastChecked<UMaterialInstanceDynamic>(ManipulatorComponents[Index]->GetMaterial(0));
		ManipulatorMaterialInstance->SetScalarParameterValue(TEXT("Marked"), MarkedValue);
	}
}

void UMeshTarget3DKeyPointMechanic::SetHoveredManipulator(int32 InManipulatorIndex)
{
	HoveredManipulator = InManipulatorIndex;
	for (int32 Index = 0; Index < ManipulatorComponents.Num(); ++Index)
	{
		float HoveredValue = (Index == HoveredManipulator) ? 1.0f : 0.0f;		
		UMaterialInstanceDynamic* ManipulatorMaterialInstance = CastChecked<UMaterialInstanceDynamic>(ManipulatorComponents[Index]->GetMaterial(0));
		ManipulatorMaterialInstance->SetScalarParameterValue(TEXT("Hover"), HoveredValue);
	}
}

void UMeshTarget3DKeyPointMechanic::SetDraggingManipulator(int32 InManipulatorIndex)
{
	DraggingManipulator = InManipulatorIndex;
	for (int32 Index = 0; Index < ManipulatorComponents.Num(); ++Index)
	{
		float DraggedValue = (Index == DraggingManipulator) ? 1.0f : 0.0f;		
		UMaterialInstanceDynamic* ManipulatorMaterialInstance = CastChecked<UMaterialInstanceDynamic>(ManipulatorComponents[Index]->GetMaterial(0));
		ManipulatorMaterialInstance->SetScalarParameterValue(TEXT("Drag"), DraggedValue);
	}
}


#undef LOCTEXT_NAMESPACE