// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MeshAttributePaintTool.h"
#include "MeshPartitionChannel.h" // MeshPartition::FChannelName
#include "Modifiers/MeshPartitionProjectSculptLayersModifier.h" // FSculptLayerModifierWeightAttributeEntry

#include "MeshPartitionAttributePaintTool.generated.h"


namespace UE::MeshPartition
{
class UAttributePaintTool;

UCLASS(MinimalAPI)
class UAttributePaintToolAddChannelProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()
public:
	void Initialize(MeshPartition::UAttributePaintTool* ParentTool);

	/** The target channel to paint. */
	UPROPERTY(EditAnywhere, Category = "Mesh Partition Channels", Meta = (GetOptions = "GetChannelOptions", ModelingQuickSettings=400, DisplayName = "Channel"))
	MeshPartition::FChannelName WeightChannelName;

private:
	UFUNCTION()
	TArray<FName> GetChannelOptions() const;

	TWeakObjectPtr<MeshPartition::UAttributePaintTool> ParentTool;
};

UCLASS(MinimalAPI)
class UAttributePaintTool : public UMeshAttributePaintTool
{
	GENERATED_BODY()
public:
	virtual void Setup() override;
	virtual void OnTick(float DeltaTime) override;

	// UDynamicMeshBrushTool
	virtual void OnShutdown(EToolShutdownType ShutdownType) override;

protected:
	virtual void ExternalUpdateValues(int32 AttribIndex, const TArray<int32>& VertexIndices, const TArray<float>& NewValues) override;
	virtual void ApplyStamp(const FBrushStampData& Stamp) override;
	
	virtual FString GetPropertyCacheIdentifier() const override;
	
	virtual void InitializeAttributes() override;

private:
	UPROPERTY()
	TObjectPtr<MeshPartition::UAttributePaintToolAddChannelProperties> AddChannelProperties = nullptr;

	// Used by MeshPartition::UAttributePaintToolAddChannelProperties
	void AddChannel(FName NewChannel, const bool bInUserRequested);
	TArray<FName> GetChannelOptions();

	void RecordEditedChannel(const int32 InAttributeIndex);

	TValueWatcher<FName> WeightChannelNameWatcher;
	bool bFilteredAttributeSourceInitialized = false;

	// Channels the user showed intent for this session: added through the dropdown, or painted into.
	TSet<FName> UserRequestedChannels;

	// The subset of the above that a stroke actually wrote, so has data for the commit to attribute per modifier.
	TSet<FName> PaintedChannels;

	friend class UAttributePaintToolAddChannelProperties;
};

UCLASS(MinimalAPI)
class UAttributePaintToolBuilder : public UMeshAttributePaintToolBuilder
{
	GENERATED_BODY()

public:
	virtual UMeshSurfacePointTool* CreateNewTool(const FToolBuilderState& SceneState) const override;
};
} // namespace UE::MeshPartition