// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "CoreMinimal.h"
#include "Dataflow/DataflowPoints.h"
#include "GeometryCollection/Facades/PointsFacade.h"
#include "Dataflow/SamplerNodes/DataflowSamplerTypes.h"
#include "Dataflow/DataflowNode.h"

#include "DataflowPointsNodes.generated.h"

/**
 *
 * Selects specified points from an incoming point set by an attribute value
 * Currently supported attribute types: float, Vector3
 *
 */
USTRUCT(meta = (DataflowGeometryCollection))
struct FFilterPointsByAttributeDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FFilterPointsByAttributeDataflowNode, "FilterPointsByAttribute", "Points|Filter", "")

private:
	/** Points to filter */
	UPROPERTY(meta = (DataflowInput, DataflowIntrinsic))
	FDataflowPoints Points;

	/** Operation */
	UPROPERTY(EditAnywhere, Category = "Filter")
	EFilterByAttributeOperation Operation = EFilterByAttributeOperation::Equal;

	/** Attribute used for the filtering operation */
	UPROPERTY(EditAnywhere, Category = "Filter", meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Attribute"))
	FString Attribute = FString("Dummy");

	/** Attribute value for the operation */
	UPROPERTY(EditAnywhere, Category = "Filter", meta = (DataflowInput))
	float Value = 0.f;

	/** Attribute value for the operation */
	UPROPERTY(EditAnywhere, Category = "Filter", meta = (DataflowInput, EditCondition = "Operation == EFilterByAttributeOperation::InRangeInclusive || Operation == EFilterByAttributeOperation::InRangeExclusive"))
	float Value2 = 0.f;

	/** Points after filtering with the operation */
	UPROPERTY(meta = (DataflowOutput))
	FDataflowPoints FilteredPoints;

	/** VertexSelection storing the filtered points */
	UPROPERTY(meta = (DataflowOutput))
	FDataflowVertexSelection PointSelection;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	virtual FAttributeKey GetVertexAttributeToVisualize(UE::Dataflow::FContext& Context, const FName OutputName, const FName RenderGroup) const override;

public:
	FFilterPointsByAttributeDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());
};

/**
 * Adds access to the collection of the DataflowPoints
 */
USTRUCT(meta = (DataflowGeometryCollection))
struct FGetPointsCollectionDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FGetPointsCollectionDataflowNode, "GetPointsCollection", "Points | Utilities", "")

private:
	/** FDataflowPoints  for the information */
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Points", DataflowIntrinsic))
	FDataflowPoints Points;

	/** Formatted string containing the groups and attributes */
	UPROPERTY(meta = (DataflowOutput))
	FManagedArrayCollection Collection;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

public:
	FGetPointsCollectionDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());
};

/**
* Use a sampler to generate an attribute on points
*/
USTRUCT(meta = (Icon = "Icons.EyeDropper"))
struct FDataflowSamplerToPointsNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FDataflowSamplerToPointsNode, "SamplerToPoints", "Samplers", "Transfer Generate")

public:
	FDataflowSamplerToPointsNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	/**  */
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Points", DataflowIntrinsic))
	FDataflowPoints Points;

	/** Sampler to use to set the value of the attribute */
	UPROPERTY(EditAnywhere, Category = "Source", meta = (DataflowInput))
	FDataflowSamplerTypes Sampler;

	/** Name of the attribute to set the value on */
	UPROPERTY(EditAnywhere, Category = "Attribute", meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Attribute"))
	FString Attribute = FString("Dummy");

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	virtual FAttributeKey GetVertexAttributeToVisualize(UE::Dataflow::FContext& Context, const FName OutputName, const FName RenderGroup) const override;
};

/**
* Create points from vertices in a collection
*/
USTRUCT()
struct FDataflowCollectionVerticesToPointsNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FDataflowCollectionVerticesToPointsNode, "CollectionVerticesToPoints", "Points", "")

public:
	FDataflowCollectionVerticesToPointsNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	/** GeometryCollection for the vertices */
	UPROPERTY(meta = (DataflowInput, DataflowIntrinsic))
	FManagedArrayCollection Collection;

	/** 
	* Copy attributes from vertices to points
	* Attributes will be copied as is from points that created from vertices and interpolated from points generated on faces
	* Supported attribute types are int32, float, bool and FVector3f, others will be ignored
	*/
	UPROPERTY(EditAnywhere, Category = "Attributes")
	bool bCopyAttributes = true;

	/** 
	* If connected, vertices and faces corresponding to this selection will be considered as a source for point generation 
	* If disconnected, then all vertices and faces will be considered by default
	*/
	UPROPERTY(meta = (DataflowInput))
	FDataflowVertexSelection Selection;

	/** use original vertices as points */
	UPROPERTY(EditAnywhere, Category = "Generation")
	bool bUseOriginalVertices = true;

	/** Add points on faces */
	UPROPERTY(EditAnywhere, Category = "Generation", meta = (DisplayName = "Use faces"))
	bool bScatterExtraPoints = false;

	/** Use deterministic noise for points generated on faces */
	UPROPERTY(EditAnywhere, Category = "Generation", meta = (EditCondition = bScatterExtraPoints))
	bool bDeterministic = true;

	/** Seed for the noise for points generated on faces */
	UPROPERTY(EditAnywhere, Category = "Generation", meta = (EditCondition = bScatterExtraPoints))
	int32 RandomSeed = 0;

	/** Density for points generated on faces */
	UPROPERTY(EditAnywhere, Category = "Generation", meta = (UIMin = 0.001f, ClampMin = 0.001f, EditCondition = bScatterExtraPoints))
	float PointDensity = 0.1f;

	/** Output points */
	UPROPERTY(meta = (DataflowOutput))
	FDataflowPoints Points;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};

/**
 * Converts points (TArray<FVector>) to DataflowPoints
 */
USTRUCT(meta = (DataflowGeometryCollection))
struct FPointsToDataflowPointsDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FPointsToDataflowPointsDataflowNode, "PointsToDataflowPoints", "Points|Utilities", "")

private:
	/** Points to convert */
	UPROPERTY(meta = (DataflowInput, DataflowIntrinsic))
	TArray<FVector> Points;

	/** DataflowPoints output */
	UPROPERTY(meta = (DataflowOutput))
	FDataflowPoints OutPoints;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

public:
	FPointsToDataflowPointsDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());
};

/**
 * Converts DataflowPoints to points (TArray<FVector>)
 */
USTRUCT(meta = (DataflowGeometryCollection))
struct FDataflowPointsToPointsDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FDataflowPointsToPointsDataflowNode, "DataflowPointsToPoints", "Points|Utilities", "")

private:
	/** DataflowPoints to convert */
	UPROPERTY(meta = (DataflowInput, DataflowIntrinsic))
	FDataflowPoints Points;

	/** Points output */
	UPROPERTY(meta = (DataflowOutput))
	TArray<FVector> OutPoints;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

public:
	FDataflowPointsToPointsDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());
};

/**
* Get the bounds of the points
*/
USTRUCT()
struct FDataflowGetPointsBoundsNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FDataflowGetPointsBoundsNode, "PointsBounds", "Points|Utilities", "BoundingBox Size Limits")

public:
	FDataflowGetPointsBoundsNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	/** Collection to compute the bounds from */
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DataflowPassthrough = Points))
	FDataflowPoints Points;

	/** Selection input. To set the selection type rt mouse click on the Selection output */
	UPROPERTY(meta = (DataflowInput))
	FDataflowVertexSelection Selection;

	/** resulting bounding box of the collection */
	UPROPERTY(EditAnywhere, Category = Target, meta = (DisplayName = "Box", DataflowOutput))
	FBox Bounds = FBox(EForceInit::ForceInit);

	/** resulting bounding sphere of the collection */
	UPROPERTY(EditAnywhere, Category = Target, meta = (DataflowOutput))
	FSphere Sphere = FSphere(EForceInit::ForceInit);

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};
namespace UE::Dataflow
{
	void DataflowPointsNodes();
}

