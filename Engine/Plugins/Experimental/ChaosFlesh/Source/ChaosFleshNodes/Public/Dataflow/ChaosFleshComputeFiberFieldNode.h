// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once 

#include "CoreMinimal.h"
#include "Dataflow/DataflowCore.h"
#include "Dataflow/DataflowEngine.h"
#include "Field/FieldSystemTypes.h"
#include "Field/FieldCollection.h"

#include "ChaosFleshComputeFiberFieldNode.generated.h"



/**
* Computes a muscle fiber direction per tetrahedron from a GeometryCollection containing tetrahedra, 
* vertices, and origin & insertion vertex fields.  Fiber directions should smoothly follow the geometry
* oriented from the origin vertices pointing to the insertion vertices.
*/
USTRUCT(meta = (DataflowFlesh))
struct FComputeFiberFieldNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FComputeFiberFieldNode, "ComputeFiberField", "Flesh", "")

public:
	//typedef FManagedArrayCollection DataType;

	UPROPERTY(meta = (DataflowInput, DataflowOutput, DisplayName = "Collection", DataflowPassthrough  = "Collection"))
	FManagedArrayCollection Collection;

	UPROPERTY(meta = (DataflowInput, DisplayName = "OriginVertexIndices"))
	TArray<int32> OriginIndices;

	UPROPERTY(meta = (DataflowInput, DisplayName = "InsertionVertexIndices"))
	TArray<int32> InsertionIndices;

	UPROPERTY(EditAnywhere, Category = "Dataflow")
	FString OriginInsertionGroupName = FString();

	UPROPERTY(EditAnywhere, Category = "Dataflow")
	FString OriginVertexFieldName = FString("Origin");

	UPROPERTY(EditAnywhere, Category = "Dataflow")
	FString InsertionVertexFieldName = FString("Insertion");

	UPROPERTY(EditAnywhere, Category = "Dataflow")
	int32 MaxIterations = 100;

	UPROPERTY(EditAnywhere, Category = "Dataflow")
	float Tolerance = 1.0e-7f;

	//If muscles are colored by the flow from origins (blue) to insertions (red). This becomes optional in 5.6
	UPROPERTY(EditAnywhere, Category = "Dataflow")
	bool bShowMuscleColor = true;

	/** Also write each tetrahedron's centroid (TetCentroid on the Tetrahedral group), so the fiber field can be inspected or exported per tetrahedron. */
	UPROPERTY(EditAnywhere, Category = "Dataflow")
	bool bWriteTetCentroids = false;

	FComputeFiberFieldNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid())
		: FDataflowNode(InParam, InGuid)
	{
		RegisterInputConnection(&Collection);
		RegisterInputConnection(&OriginIndices);
		RegisterInputConnection(&InsertionIndices);
		RegisterOutputConnection(&Collection, &Collection);
	}

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

	TArray<int32> GetNonZeroIndices(const TArray<uint8>& Map) const;

	void ComputeFiberField(
		const TManagedArray<FIntVector4>& Elements,
		const TManagedArray<FVector3f>& Vertex,
		const TManagedArray<TArray<int32>>& IncidentElements,
		const TManagedArray<TArray<int32>>& IncidentElementsLocalIndex,
		const TArray<int32>& Origin,
		const TArray<int32>& Insertion,
		TArray<FVector3f>& Directions,
		TArray<float>& ScalarField) const;
};

/**
* Computes fiber streamlines (line segments) flowing from muscle origins to insertions in the muscle fiber field.
*/
USTRUCT(meta = (DataflowFlesh))
struct FComputeFiberStreamlineNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FComputeFiberStreamlineNode, "ComputeFiberStreamline", "Flesh", "")

public:
	//typedef FManagedArrayCollection DataType;

	UPROPERTY(meta = (DataflowInput, DataflowOutput, DisplayName = "Collection", DataflowPassthrough = "Collection"))
	FManagedArrayCollection Collection;

	UPROPERTY(meta = (DataflowInput, DisplayName = "OriginVertexIndices"))
	TArray<int32> OriginIndices;

	UPROPERTY(meta = (DataflowInput, DisplayName = "InsertionVertexIndices"))
	TArray<int32> InsertionIndices;

	UPROPERTY(EditAnywhere, Category = "Dataflow")
	FString OriginInsertionGroupName = FString();

	UPROPERTY(EditAnywhere, Category = "Dataflow")
	FString OriginVertexFieldName = FString("Origin");

	UPROPERTY(EditAnywhere, Category = "Dataflow")
	FString InsertionVertexFieldName = FString("Insertion");

	UPROPERTY(EditAnywhere, Category = "Dataflow")
	int32 MaxStreamlineIterations = 500;

	UPROPERTY(EditAnywhere, Category = "Dataflow")
	int32 MaxPointsPerLine = 20;

	UPROPERTY(EditAnywhere, Category = "Dataflow")
	int32 NumLinesMultiplier = 1;

	/** Use only the surface vertices of the origin and insertion sets, so streamlines start and end on the muscle surface. */
	UPROPERTY(EditAnywhere, Category = "Dataflow")
	bool bSurfaceOriginInsertionOnly = false;

	/** Also seed streamlines at the insertion and trace them to both surfaces, so thin insertions are reached by streamlines too. */
	UPROPERTY(EditAnywhere, Category = "Dataflow")
	bool bSeedFromInsertion = false;

	/** Extend both ends along the fiber field until they reach the muscle surface; an extension is kept only when it exits within Max End Gap of an origin/insertion vertex. */
	UPROPERTY(EditAnywhere, Category = "Dataflow")
	bool bExtendEndsToSurface = false;

	/** Streamline points kept after tracing (at least 4: both ends and their neighbors, the rest spread evenly for the length). 0 keeps every traced point. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (ClampMin = "0"))
	int32 NumPointsPerLine = 0;

	/** Drop streamlines shorter than this fraction of their muscle's median streamline length (e.g. lines ending on a stray insertion next to the origin). 0 keeps all. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (ClampMin = "0", ClampMax = "1"))
	float MinStreamlineLengthRatio = 0.f;

	/**
	 * Reduce each muscle's streamlines: drop streamlines that do not reach from an origin to an insertion vertex, then keep one streamline per
	 * group of streamlines with matching end points, end directions and rest length (never across separate origin or insertion patches).
	 * Kept streamlines store how many streamlines they stand for, which inverse muscle activation uses to split the muscle tension.
	 */
	UPROPERTY(EditAnywhere, Category = "Reduction")
	bool bReduceStreamlines = false;

	/** Streamlines whose ends are farther than this from an origin or insertion vertex are dropped by the reduction; also the end gap test of Extend Ends To Surface. */
	UPROPERTY(EditAnywhere, Category = "Reduction", meta = (ClampMin = "0", Units = "cm"))
	float MaxEndGap = 1.f;

	/** Maximum end point distance between merged streamlines. */
	UPROPERTY(EditAnywhere, Category = "Reduction", meta = (EditCondition = "bReduceStreamlines", ClampMin = "0", Units = "cm"))
	float EndPointTolerance = 1.f;

	/** Maximum end direction angle between merged streamlines. */
	UPROPERTY(EditAnywhere, Category = "Reduction", meta = (EditCondition = "bReduceStreamlines", ClampMin = "0", ClampMax = "180", Units = "deg"))
	float EndDirectionTolerance = 15.f;

	/** Maximum relative rest length difference between merged streamlines. */
	UPROPERTY(EditAnywhere, Category = "Reduction", meta = (EditCondition = "bReduceStreamlines", ClampMin = "0"))
	float RestLengthTolerance = 0.1f;

	/** At most this many streamlines per muscle (0 = no cap): the tolerances widen for muscles above it, so simple muscles keep fewer. */
	UPROPERTY(EditAnywhere, Category = "Reduction", meta = (EditCondition = "bReduceStreamlines", ClampMin = "0"))
	int32 MaxStreamlinesPerMuscle = 0;

	UPROPERTY(meta = (DataflowOutput, DisplayName = "VectorField"))
	FFieldCollection VectorField;

	FComputeFiberStreamlineNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid())
		: FDataflowNode(InParam, InGuid)
	{
		RegisterInputConnection(&Collection);
		RegisterInputConnection(&OriginIndices);
		RegisterInputConnection(&InsertionIndices);
		RegisterOutputConnection(&Collection, &Collection);
		RegisterOutputConnection(&VectorField);
	}

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

private:
	// Resolves origin/insertion vertex index arrays from the node inputs or named collection attributes; returns false (after reporting) when unavailable.
	bool ResolveOriginInsertionIndices(UE::Dataflow::FContext& Context, const FDataflowOutput* Out,
		const FManagedArrayCollection& InCollection, TArray<int32>& OutOrigin, TArray<int32>& OutInsertion) const;
};