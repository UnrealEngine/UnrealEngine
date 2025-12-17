// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "InteractionMechanic.h"
#include "BaseBehaviors/BehaviorTargetInterfaces.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "Tools/MetaHumanCharacterEditorMeshTargetHitResult.h"

#include "MetaHumanCharacterEditorMeshTarget3DKeyPointMechanic.generated.h"

USTRUCT()
struct FKeyPointData
{
	GENERATED_BODY()
	
	UPROPERTY()
	FMetaHumanCharacterTargetKeyPoints TargetKeyPoints;
		
	UPROPERTY()
	TArray<FName> ManipulatorIDToKeyPointName;
	
	UPROPERTY()
	TArray<EHitMeshType> ManipulatorIDHitType;
	
	UPROPERTY()
	TArray<FVector> ManipulatorPositions;
	
	void Initialize(const FMetaHumanCharacterTargetKeyPoints& InCharacterTargetKeyPoints);
		
	bool KeyPointIndexExists(const FName& InName) const;
	bool KeyPointTargetExists(const FName& InName) const;
	int32 GetCharacterManipulatorIndex(const FName& InName) const;
	int32 GetTargetManipulatorIndex(const FName& InName) const;
	int32 GetCorrespondingManipulatorIndex(int32 InManipulatorIndex) const;
	
	void AddTargetKeyPoint(const FName& InName, const FVector& InTargetWorldPosition, const FTransform& InWorldToLocalTransform);
	void AddCharacterKeyPoint(const FName& InName, int32 InCharacterVertexID, bool bInIsHead, const FVector& InCharacterPointPosition);
	void RemoveKeyPoint(int32 InManipulatorIndex);
	
	void CopyToKeyPointCorrespondences(TMap<int32, FVector3f>& OutKeyPointCorrespondences) const;	
	bool GetKeyPointNameForManipulatorIndex(int32 InManipulatorIndex, FName& OutKeyPointName) const;
	TArray<FVector> RebuildManipulatorPositions(const FTransform& InComponentTransform,
		TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> InBodyState,
		TSharedRef<const FMetaHumanCharacterIdentity::FState> InFaceState);
	
	void UpdateCharacterManipulatorPositions(const TArray<FVector3f>& InBodyVertices, 
		const TArray<FVector3f>& InFaceVertices,
		TSharedRef<const FMetaHumanCharacterIdentity::FState> InFaceState);
};

UCLASS(MinimalAPI)
class UMeshTarget3DKeyPointMechanic : public UInteractionMechanic
{
	GENERATED_BODY()
public:
	DECLARE_DELEGATE_RetVal_TwoParams(bool, FOnIsManipulatorOccluded, const FVector& /*Origin*/, const FVector& /*ManipulatorPosition*/);
	FOnIsManipulatorOccluded OnIsManipulatorOccludedDelegate;
	
public:
	virtual void Setup(UInteractiveTool* InParentTool) override;
	virtual void Shutdown() override;
	
	void Initialize(TObjectPtr<UMetaHumanCharacter> InMetaHumanCharacter,
		const FMetaHumanCharacterTargetMeshKey& InTargetMeshKey,
		const FTransform& InComponentTransform,
		TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> InBodyState, 
 		TSharedRef<const FMetaHumanCharacterIdentity::FState> InFaceState);
	
	void RebuildKeyPointData(TSharedRef<const FMetaHumanCharacterBodyIdentity::FState> InBodyState, 
	 TSharedRef<const FMetaHumanCharacterIdentity::FState> InFaceState);
	
	void RecreateManipulators();
	
	void Clear();
		
	void DrawHUD(FCanvas* InCanvas, IToolsContextRenderAPI* InRenderAPI);
	virtual void Render(IToolsContextRenderAPI* InRenderAPI) override;
	
	virtual bool HitTest(const FRay& InRay, FHitResult& OutHit);	
	virtual void OnBeginDrag(bool bCtrlModifier);
	virtual bool OnEndDrag(const FMetaHumanTargetHitResult& InHitResult);
	
	bool IsDraggingManipulator() const;
	EHitMeshType GetDraggingManipulatorHitMeshType() const;
	void UpdateDraggingManipulatorPosition(const FMetaHumanTargetHitResult& InHitResult);

	void UpdateComponentTransform(const FTransform& InTransform);
	void UpdateCharacterManipulatorPositions(const TArray<FVector3f>& InBodyVertices, 
		const TArray<FVector3f>& InFaceVertices,
		TSharedRef<const FMetaHumanCharacterIdentity::FState> InFaceState);

protected:
	virtual void CreateManipulator(const FVector& InPosition, bool bInIsCharacter);
	virtual UStaticMesh* GetManipulatorMesh(bool bInIsCharacterMesh) const;
	virtual UMaterialInterface* GetManipulatorMaterial(bool bInIsCharacterMaterial) const;
	virtual float GetManipulatorScale() const;
	
	bool IsManipulatorVisible(const FSceneView* InSceneView, int32 InManipulatorIndex) const;
	void SelectManipulator(int32 InManipulatorIndex);
	void SetHoveredManipulator(int32 InManipulatorIndex);
	void SetDraggingManipulator(int32 InManipulatorIndex);
	
	void UpdateManipulatorPosition(const FMetaHumanTargetHitResult& InHitResult, int32 InManipulatorIndex);
	
protected:
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacter> MetaHumanCharacter = nullptr;
		
	UPROPERTY()
	FMetaHumanCharacterTargetMeshKey TargetMeshKey;
	
	UPROPERTY()
	FKeyPointData KeyPointData;
	
	UPROPERTY()
	TObjectPtr<class AInternalToolFrameworkActor> ManipulatorsActor = nullptr;
	
	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> ManipulatorComponents;
	
	UPROPERTY()
	TObjectPtr<UWorld> TargetWorld = nullptr;

	UPROPERTY()
	FTransform ComponentTransform;
	
	// Mesh editing property set 
	UPROPERTY()
	TObjectPtr<class UMetaHumanCharacterEditorMeshEditingToolProperties> MeshEditingToolProperties;
	
	bool bCtrlToggledOnBeginDrag = false;
	FMetaHumanCharacterTargetKeyPoints BeginDragTargetKeyPoints;

	// Index of the manipulator hovering
	int32 HoveredManipulator = INDEX_NONE;
	
	// Index of currently dragging manipulator
	int32 DraggingManipulator = INDEX_NONE;
	
	// Index of currently selected manipulator
	int32 SelectedManipulator = INDEX_NONE;
 };