// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Nodes/InterchangeFactoryBaseNode.h"

#include "InterchangeMeshFactoryNode.generated.h"


namespace UE::Interchange
{
	struct INTERCHANGEFACTORYNODES_API FMeshFactoryNodeStaticData : public FBaseNodeStaticData
	{
		static const FAttributeKey& GetLodDependenciesBaseKey();
		static const FAttributeKey& GetSlotMaterialDependencyBaseKey();
	};
} // namespace Interchange


UCLASS(BlueprintType, Abstract)
class INTERCHANGEFACTORYNODES_API UInterchangeMeshFactoryNode : public UInterchangeFactoryBaseNode
{
	GENERATED_BODY()

public:
	UInterchangeMeshFactoryNode();

	/**
	 * Override Serialize() to restore SlotMaterialDependencies on load.
	 */
	virtual void Serialize(FArchive& Ar) override
	{
		Super::Serialize(Ar);

		if (Ar.IsLoading() && bIsInitialized)
		{
			SlotMaterialDependencies.RebuildCache();
#if WITH_ENGINE
			// Make sure the class is properly set when we compile with engine, this will set the bIsNodeClassInitialized to true.
			SetNodeClassFromClassAttribute();
#endif
		}
	}

#if WITH_EDITOR
	virtual FString GetKeyDisplayName(const UE::Interchange::FAttributeKey& NodeAttributeKey) const override;
	virtual FString GetAttributeCategory(const UE::Interchange::FAttributeKey& NodeAttributeKey) const override;
	virtual bool ShouldHideAttribute(const UE::Interchange::FAttributeKey& NodeAttributeKey) const override;
#endif //WITH_EDITOR

public:

	static const FString& GetMeshSocketPrefix();

	/** Return the number of LODs this static mesh has.*/
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	int32 GetLodDataCount() const;

	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	void GetLodDataUniqueIds(TArray<FString>& OutLodDataUniqueIds) const;

	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool AddLodDataUniqueId(const FString& LodDataUniqueId);

	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool RemoveLodDataUniqueId(const FString& LodDataUniqueId);

	/** Query whether the static mesh factory should replace the vertex color. Return false if the attribute was not set. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool GetCustomVertexColorReplace(bool& AttributeValue) const;

	/** Set whether the static mesh factory should replace the vertex color. Return false if the attribute could not be set. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool SetCustomVertexColorReplace(const bool& AttributeValue);

	/** Query whether the static mesh factory should ignore the vertex color. Return false if the attribute was not set. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool GetCustomVertexColorIgnore(bool& AttributeValue) const;

	/** Set whether the static mesh factory should ignore the vertex color. Return false if the attribute could not be set. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool SetCustomVertexColorIgnore(const bool& AttributeValue);

	/** Query whether the static mesh factory should override the vertex color. Return false if the attribute was not set. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool GetCustomVertexColorOverride(FColor& AttributeValue) const;

	/** Set whether the static mesh factory should override the vertex color. Return false if the attribute could not be set. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool SetCustomVertexColorOverride(const FColor& AttributeValue);

	/** Query whether sections with matching materials are kept separate and will not get combined. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool GetCustomKeepSectionsSeparate(bool& AttributeValue) const;

	/** Set whether sections with matching materials are kept separate and will not get combined. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool SetCustomKeepSectionsSeparate(const bool& AttributeValue);

	/** Query whether the mesh factory should create sockets.*/
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Mesh")
	bool GetCustomImportSockets(bool& AttributeValue) const;

	/** Set whether the mesh factory should create sockets.*/
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Mesh")
	bool SetCustomImportSockets(const bool& AttributeValue);

	/** Retrieve the correspondence table between slot names and assigned materials for this object. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	void GetSlotMaterialDependencies(TMap<FString, FString>& OutMaterialDependencies) const;

	/** Retrieve the Material dependency for the specified slot of this object. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool GetSlotMaterialDependencyUid(const FString& SlotName, FString& OutMaterialDependency) const;

	/** Add a Material dependency to the specified slot of this object. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool SetSlotMaterialDependencyUid(const FString& SlotName, const FString& MaterialDependencyUid);

	/** Remove the Material dependency associated with the specfied slot name of this object. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool RemoveSlotMaterialDependencyUid(const FString& SlotName);

	/** Reset all the material dependencies. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool ResetSlotMaterialDependencies();

	/** Query whether a custom LOD group is set for the mesh. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool GetCustomLODGroup(FName& AttributeValue) const;

	/** Set a custom LOD group for the mesh. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool SetCustomLODGroup(const FName& AttributeValue, bool bAddApplyDelegate = true);

	/** Query whether normals in the imported mesh are ignored and recomputed. When normals are recomputed, the tangents are also recomputed. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool GetCustomRecomputeNormals(bool& AttributeValue) const;

	/** Set whether normals in the imported mesh are ignored and recomputed. When normals are recomputed, the tangents are also recomputed. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool SetCustomRecomputeNormals(const bool& AttributeValue, bool bAddApplyDelegate = true);
	
	/** Query whether tangents in the imported mesh are ignored and recomputed. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool GetCustomRecomputeTangents(bool& AttributeValue) const;

	/** Set whether tangents in the imported mesh are ignored and recomputed. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool SetCustomRecomputeTangents(const bool& AttributeValue, bool bAddApplyDelegate = true);

	/** Query whether tangents are recomputed using MikkTSpace when they need to be recomputed. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool GetCustomUseMikkTSpace(bool& AttributeValue) const;

	/** Set whether tangents are recomputed using MikkTSpace when they need to be recomputed. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool SetCustomUseMikkTSpace(const bool& AttributeValue, bool bAddApplyDelegate = true);

	/** Query whether normals are recomputed by weighting the surface area and the corner angle of the triangle as a ratio. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool GetCustomComputeWeightedNormals(bool& AttributeValue) const;

	/** Set whether normals are recomputed by weighting the surface area and the corner angle of the triangle as a ratio. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool SetCustomComputeWeightedNormals(const bool& AttributeValue, bool bAddApplyDelegate = true);

	/** Query whether tangents are stored at 16-bit precision instead of the default 8-bit precision. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool GetCustomUseHighPrecisionTangentBasis(bool& AttributeValue) const;

	/** Set whether tangents are stored at 16-bit precision instead of the default 8-bit precision. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool SetCustomUseHighPrecisionTangentBasis(const bool& AttributeValue, bool bAddApplyDelegate = true);

	/** Query whether UVs are stored at full floating point precision. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool GetCustomUseFullPrecisionUVs(bool& AttributeValue) const;

	/** Set whether UVs are stored at full floating point precision. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool SetCustomUseFullPrecisionUVs(const bool& AttributeValue, bool bAddApplyDelegate = true);

	/** Query whether UVs are converted to 16-bit by a legacy truncation process instead of the default rounding process. This may avoid differences when reimporting older content. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool GetCustomUseBackwardsCompatibleF16TruncUVs(bool& AttributeValue) const;

	/** Set whether UVs are converted to 16-bit by a legacy truncation process instead of the default rounding process. This may avoid differences when reimporting older content. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool SetCustomUseBackwardsCompatibleF16TruncUVs(const bool& AttributeValue, bool bAddApplyDelegate = true);

	/** Query whether degenerate triangles are removed. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool GetCustomRemoveDegenerates(bool& AttributeValue) const;

	/** Set whether degenerate triangles are removed. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | FactoryNode | Mesh")
	bool SetCustomRemoveDegenerates(const bool& AttributeValue, bool bAddApplyDelegate = true);

	virtual void CopyWithObject(const UInterchangeFactoryBaseNode* SourceNode, UObject* Object) override;

	/** Get a payload key string attribute from this node. Returns false if the attribute does not exist. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Mesh")
	bool GetPayloadKeyStringAttribute(const FString& PayloadAttributeKey, FString& Value);

	/** Add a string attribute for the payload. Returns false if the attribute does not exist or if it cannot be added. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Mesh")
	bool AddPayloadKeyStringAttribute(const FString& PayloadAttributeKey, const FString& Value);

	/** Get a payload key float attribute from this node. Returns false if the attribute does not exist. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Mesh")
	bool GetPayloadKeyFloatAttribute(const FString& PayloadAttributeKey, float& Value);

	/** Add a float attribute for the payload. Returns false if the attribute does not exist or if it cannot be added. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Mesh")
	bool AddPayloadKeyFloatAttribute(const FString& PayloadAttributeKey, float Value);
	
	/** Get a payload key int32 attribute from this node. Returns false if the attribute does not exist. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Mesh")
	bool GetPayloadKeyInt32Attribute(const FString& PayloadAttributeKey, int32& Value);

	/** Add an int attribute for the payload. Returns false if the attribute does not exist or if it cannot be added. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Mesh")
	bool AddPayloadKeyInt32Attribute(const FString& PayloadAttributeKey, int32 Value);
	
	/** Get a payload key boolean attribute from this node. Returns false if the attribute does not exist. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Mesh")
	bool GetPayloadKeyBooleanAttribute(const FString& PayloadAttributeKey, bool& Value);

	/** Add a boolean attribute for the payload. Returns false if the attribute does not exist or if it cannot be added. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Mesh")
	bool AddPayloadKeyBooleanAttribute(const FString& PayloadAttributeKey, bool Value);

	/** Get a payload key double attribute from this node. Returns false if the attribute does not exist. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Mesh")
	bool GetPayloadKeyDoubleAttribute(const FString& PayloadAttributeKey, double& Value);

	/** Add a double attribute for the payload. Returns false if the attribute does not exist or if it cannot be added. */
	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Mesh")
	bool AddPayloadKeyDoubleAttribute(const FString& PayloadAttributeKey, double Value);

	static void CopyPayloadKeyStorageAttributes(const UInterchangeBaseNode* SourceNode, UE::Interchange::FAttributeStorage& DestinationStorage);

private:

	IMPLEMENT_NODE_ATTRIBUTE_KEY(VertexColorReplace)
	IMPLEMENT_NODE_ATTRIBUTE_KEY(VertexColorIgnore)
	IMPLEMENT_NODE_ATTRIBUTE_KEY(VertexColorOverride)
	IMPLEMENT_NODE_ATTRIBUTE_KEY(KeepSectionsSeparate)
	IMPLEMENT_NODE_ATTRIBUTE_KEY(LODGroup)
	IMPLEMENT_NODE_ATTRIBUTE_KEY(RecomputeNormals)
	IMPLEMENT_NODE_ATTRIBUTE_KEY(RecomputeTangents)
	IMPLEMENT_NODE_ATTRIBUTE_KEY(UseMikkTSpace)
	IMPLEMENT_NODE_ATTRIBUTE_KEY(ComputeWeightedNormals)
	IMPLEMENT_NODE_ATTRIBUTE_KEY(UseHighPrecisionTangentBasis)
	IMPLEMENT_NODE_ATTRIBUTE_KEY(UseFullPrecisionUVs)
	IMPLEMENT_NODE_ATTRIBUTE_KEY(UseBackwardsCompatibleF16TruncUVs)
	IMPLEMENT_NODE_ATTRIBUTE_KEY(RemoveDegenerates)
	IMPLEMENT_NODE_ATTRIBUTE_KEY(ImportSockets)

	UE::Interchange::TArrayAttributeHelper<FString> LodDependencies;
	UE::Interchange::TMapAttributeHelper<FString, FString> SlotMaterialDependencies;

protected:
	virtual void FillAssetClassFromAttribute() PURE_VIRTUAL("FillAssetClassFromAttribute");
	virtual bool SetNodeClassFromClassAttribute() PURE_VIRTUAL("SetNodeClassFromClassAttribute", return false;);

	const UE::Interchange::FAttributeKey ClassNameAttributeKey = UE::Interchange::FBaseNodeStaticData::ClassTypeAttributeKey();

	bool ApplyCustomRecomputeNormalsToAsset(UObject * Asset) const;
	bool FillCustomRecomputeNormalsFromAsset(UObject * Asset);
	bool ApplyCustomRecomputeTangentsToAsset(UObject * Asset) const;
	bool FillCustomRecomputeTangentsFromAsset(UObject * Asset);
	bool ApplyCustomUseMikkTSpaceToAsset(UObject * Asset) const;
	bool FillCustomUseMikkTSpaceFromAsset(UObject * Asset);
	bool ApplyCustomComputeWeightedNormalsToAsset(UObject * Asset) const;
	bool FillCustomComputeWeightedNormalsFromAsset(UObject * Asset);
	bool ApplyCustomUseHighPrecisionTangentBasisToAsset(UObject * Asset) const;
	bool FillCustomUseHighPrecisionTangentBasisFromAsset(UObject * Asset);
	bool ApplyCustomUseFullPrecisionUVsToAsset(UObject * Asset) const;
	bool FillCustomUseFullPrecisionUVsFromAsset(UObject * Asset);
	bool ApplyCustomUseBackwardsCompatibleF16TruncUVsToAsset(UObject * Asset) const;
	bool FillCustomUseBackwardsCompatibleF16TruncUVsFromAsset(UObject * Asset);
	bool ApplyCustomRemoveDegeneratesToAsset(UObject * Asset) const;
	bool FillCustomRemoveDegeneratesFromAsset(UObject * Asset);

	bool bIsNodeClassInitialized = false;
};
