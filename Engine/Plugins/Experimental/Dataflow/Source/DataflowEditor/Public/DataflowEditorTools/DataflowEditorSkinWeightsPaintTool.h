// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "HAL/Platform.h"
#include "DataflowEditorTools/DataflowEditorToolBuilder.h"
#include "SkeletalMesh/SkinWeightsPaintTool.h"

#include "DataflowEditorSkinWeightsPaintTool.generated.h"

#define UE_API DATAFLOWEDITOR_API

class UDataflowContextObject;
class UDataflowEditorMode;
struct FDataflowCollectionEditSkinWeightsNode;

/**
 * Dataflow skin weights tool builder
 */
UCLASS(MinimalAPI)
class UDataflowEditorSkinWeightsPaintToolBuilder : public USkinWeightsPaintToolBuilder, public IDataflowEditorToolBuilder
{
	GENERATED_BODY()

private:
	//~ Begin IDataflowEditorToolBuilder interface
	UE_API virtual void GetSupportedConstructionViewModes(const UDataflowContextObject& ContextObject, TArray<const UE::Dataflow::IDataflowConstructionViewMode*>& Modes) const override;
	virtual bool CanSetConstructionViewWireframeActive() const override { return false; }
	//~ End IDataflowEditorToolBuilder interface

	//~ Begin USkinWeightsPaintToolBuilder interface
	UE_API virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	UE_API virtual UMeshSurfacePointTool* CreateNewTool(const FToolBuilderState& SceneState) const override;
	//~ End USkinWeightsPaintToolBuilder interface

protected:
	UE_API virtual const FToolTargetTypeRequirements& GetTargetRequirements() const override;
};


/**
 * Dataflow skin weights painting tool
 */
UCLASS(MinimalAPI)
class UDataflowEditorSkinWeightsPaintTool : public USkinWeightsPaintTool
{
	GENERATED_BODY()

public:
	void SetSkinWeightNode(FDataflowCollectionEditSkinWeightsNode* Node);

	/** Set the dataflow context object */
	void SetDataflowEditorContextObject(TObjectPtr<UDataflowContextObject> InDataflowEditorContextObject);

private:
	//~ Begin USkinWeightsPaintTool interface
	virtual FEditorViewportClient* GetViewportClient() const override {return nullptr;}
	UE_API virtual void Setup() override;
	UE_API virtual void OnShutdown(EToolShutdownType ShutdownType) override;
	//~ End USkinWeightsPaintTool interface

	void HandleOnBoneSelectionChanged(const TArray<FName>& BoneNames);

	/** Extract the skin weights from the node */
	UE_API bool ExtractSkinWeights(TArray<TArray<int32>>& CurrentIndices, TArray<TArray<float>>& CurrentWeights);
	
	/** Get the skeletal mesh vertex offset in the node collection */
	UE_API int32 GetVertexOffset() const;

	/** Get the LOD description given a  LOD index */
	UE_API FMeshDescription* GetCurrentDescription(const int32 LODIndex) const;
	
	/** Skin weight node associated with that tool */
	FDataflowCollectionEditSkinWeightsNode* SkinWeightNode = nullptr;

	/** Setup weights used to store the initial values */
	TArray<TArray<float>> SetupWeights;

	/** Setup indices used to store the initial values */
	TArray<TArray<int32>> SetupIndices;

	/** Dataflow context object to be used to retrieve the node context data*/
	TObjectPtr<UDataflowContextObject> DataflowEditorContextObject;

	FDelegateHandle OnBoneSelectionChangedDelgateHandle;
};


#undef UE_API
