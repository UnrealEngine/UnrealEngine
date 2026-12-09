// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MeshPartitionChannel.h" // MeshPartition::FChannelName
#include "MeshPartitionModifierComponent.h"
#include "Modifiers/MeshPartitionPCGVertexModifierBPInterface.h"
#include "BoxTypes.h"

#include "MeshPartitionPCGVertexModifier.generated.h"

class UPCGGraphInstance;

namespace UE::MeshPartition
{
class UPCGModifierExecutionSource;

UENUM(BlueprintType, Meta = (DisplayName = "Mesh Partition PCG Vertex Modifier Bounds Type"))
enum class EPCGVertexModifierBoundsType : uint8
{
	Box,
	Cylinder,

	// Could have this, but seems not worth it particularly due to ambiguity in clamping
	//Sphere,
};


/**
* A modifier that uses a PCG graph to transform the points. Does not support topology changes, only position, weight, or
*  source UV changes.
*/
UCLASS(MinimalAPI, meta=(BlueprintSpawnableComponent, DisplayName = "Mesh Partition PCG Vertex Modifier", MegaMeshClassVersion = "1"))
class UPCGVertexModifier : public MeshPartition::UModifierComponent,
	public MeshPartition::IPCGVertexModifierBPInterface
{
	GENERATED_BODY()
	
public:
	UPCGVertexModifier();

	// UObject
	void Serialize(FArchive& Ar) override;
	virtual void PreSave(FObjectPreSaveContext SaveContext) override;

	UFUNCTION(BlueprintCallable, Category = "PCGVertexModifier")
	UPCGGraphInstance* GetPCGGraphInstance() override;

	/** Changes the bounds type to a box and sets the dimensions. */
	UFUNCTION(BlueprintCallable, Category = "PCGVertexModifier")
	void SetBoundsBox(const FVector& BoxDimensions) override;

	/** Changes the bounds type to a cylinder and sets the dimensions. */
	UFUNCTION(BlueprintCallable, Category = "PCGVertexModifier")
	void SetBoundsCylinder(double Radius, double Height) override;

	void SetSeed(const int32 InSeed) { Seed = InSeed; }
	void SetWeightChannelNames(const TArray<MeshPartition::FChannelName>& InWeightChannelNames) { WeightChannelNames = InWeightChannelNames; }

	int32 GetSeed() const { return Seed; }

	// MeshPartition::UModifierComponent
	virtual TArray<FBox> ComputeBounds() const override;
	virtual bool IsContiguous() const override { return bIsContiguous; }
	virtual TSharedPtr<const UE::MeshPartition::IModifierBackgroundOp> CreateBackgroundOp(const MeshPartition::EBuildType InBuildType) const override;
	virtual void DrawVisualization(const FSceneView* View, FPrimitiveDrawInterface* PDI) const override;
	virtual FGuid GetCodeVersionKey() const override;

protected:
	virtual void GatherDependencies(MeshPartition::IDependencyInterface& InDependencyContext) const override;

private:
	Geometry::FAxisAlignedBox3d GetWorldBounds() const;

	TArray<MeshPartition::FChannelName> GetUsedWeightChannelNames() const;
	TArray<int32> GetUsedUVChannelIndices() const;

	UPROPERTY(VisibleAnywhere, Instanced, Category = PCG)
	TObjectPtr<UPCGGraphInstance> GraphInstance;

	UPROPERTY(EditAnywhere, Category = PCG)
	int32 Seed = 42;

	/** Execution source used for all executions of the graph. */
	UPROPERTY(Transient, Instanced)
	TObjectPtr<UPCGModifierExecutionSource> ExecutionSource;

	UPROPERTY(EditAnywhere, Category = Settings, meta = (GetOptions = "GetMegaMeshDefinitionChannels"))
	TArray<MeshPartition::FChannelName> WeightChannelNames;

	/* Source UV channel indices. Each channel is provided on the input points as an FVector2D attribute named UV<Index> (e.g. UV0). */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (UIMin = "0", UIMax = "6", ClampMin = "0", ClampMax = "6"))
	TArray<int32> UVChannelIndices;

	/**
	* When true, smooth vertex normals are precomputed for the input vertices before running the graph.
	* The normal is used as the up axis of the input point rotations, and it is also provided (in world space) as an FVector attribute named Normal.
	*/
	UPROPERTY(EditAnywhere, Category = Settings)
	bool bPrecomputeVertexNormals = false;

	UPROPERTY(EditAnywhere, Category = Settings)
	MeshPartition::EPCGVertexModifierBoundsType BoundsType = MeshPartition::EPCGVertexModifierBoundsType::Cylinder;

	UPROPERTY(EditAnywhere, Category= Settings, meta = (UIMin = "0", ClampMin = "0",
		EditCondition = "BoundsType == EPCGVertexModifierBoundsType::Cylinder", EditConditionHides))
	double Radius = 1000.f;

	UPROPERTY(EditAnywhere, Category = Settings, meta = (UIMin = "0", ClampMin = "0",
		EditCondition = "BoundsType == EPCGVertexModifierBoundsType::Cylinder", EditConditionHides))
	double CylinderHeight = 20000;

	UPROPERTY(EditAnywhere, Category = Settings, meta = (UIMin = "0", ClampMin = "0",
		EditCondition = "BoundsType == EPCGVertexModifierBoundsType::Box", EditConditionHides))
	FVector3d BoxDimensions = FVector3d(2000, 2000, 20000);

	/**
	* When true, shows the affected region in editor.
	*/
	UPROPERTY(EditAnywhere, Category = Settings, AdvancedDisplay)
	bool bDrawAffectedRegion = true;

	UPROPERTY(EditAnywhere, Category = "MegaMesh")
	bool bIsContiguous = false;
	
	/**
	 * #hack [roey]: Hack. Regenerated whenever the PCG editor requests a regeneration (e.g. selecting this source for inspection/force build),
	 *  and mixed into the cache key so the next build can't hit a cached result to ensure the graph is actually re-executed.
	 *  We clear it in PreSave so it never affects the serialized cache key. Would probably be better if the OnChanged payload could indicate
	 *  disabling the caches somehow...
	 */
	FGuid InspectorHack;
};
}