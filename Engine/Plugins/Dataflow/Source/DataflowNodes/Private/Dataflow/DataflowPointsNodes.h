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
 * Currently supported attribute types: float, int32, bool
 *
 */
USTRUCT(meta = (DataflowGeometryCollection))
struct FFilterPointsByAttributeDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FFilterPointsByAttributeDataflowNode, "FilterPointsByAttribute", "Points|Filter", "")

private:
	/** Points to filter */
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Points", DataflowIntrinsic))
	FDataflowPoints Points;

	/** Operation */
	UPROPERTY(EditAnywhere, Category = "Filter")
	EFilterByAttributeOperation Operation = EFilterByAttributeOperation::Equal;

	/** Attribute */
	UPROPERTY(EditAnywhere, Category = "Filter")
	FName Attribute = FName("Attr");

	/** Attribute value for the operation */
	UPROPERTY(EditAnywhere, Category = "Filter")
	float Value = 0.f;

	/** VertexSelection storing the filtered points */
	UPROPERTY(meta = (DataflowOutput))
	FDataflowVertexSelection PointSelection;

	/** Points after filtering with the operation */
	UPROPERTY(meta = (DataflowOutput))
	FDataflowPoints FilteredPoints;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

public:
	FFilterPointsByAttributeDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());
};

/**
 * Adds access to the collection of the DataflowPoints
 */
USTRUCT(meta = (DataflowGeometryCollection))
struct FPointsInfoDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FPointsInfoDataflowNode, "PointsInfo", "Points|Utilities", "")

private:
	/** FDataflowPoints  for the information */
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Points", DataflowIntrinsic))
	FDataflowPoints Points;

	/** Formatted string containing the groups and attributes */
	UPROPERTY(meta = (DataflowOutput))
	FManagedArrayCollection Collection;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

public:
	FPointsInfoDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());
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
	UPROPERTY(EditAnywhere, Category = "Attribute")
	FString AttributeName = FString("Attr");

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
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

	/** Copy attributes from vertices to points */
	UPROPERTY(EditAnywhere, Category = "Attributes")
	bool bCopyAttributes = true;

	/** If connected, only the selected vertices will be part of the output */
	UPROPERTY(meta = (DataflowInput))
	FDataflowVertexSelection Selection;

	/**  */
	UPROPERTY(EditAnywhere, Category = "Extra Points")
	bool bScatterExtraPoints = false;

	UPROPERTY(EditAnywhere, Category = "Extra Points")
	bool bDeterministic = true;

	UPROPERTY(EditAnywhere, Category = "Extra Points")
	int32 RandomSeed = 0;

	/**  */
	UPROPERTY(EditAnywhere, Category = "Extra Points", meta = (UIMin = 0.1f, ClampMin = 0.1f))
	float PointDensity = 0.1f;

	/** Output points */
	UPROPERTY(meta = (DataflowOutput))
	FDataflowPoints Points;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};

namespace UE::Dataflow
{
	void DataflowPointsNodes();
}

