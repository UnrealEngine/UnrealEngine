// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Dataflow/DataflowPointsNodes.h"
#include "Dataflow/DataflowCore.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/GeometryCollectionAlgo.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#include "GeometryCollection/Facades/PointsFacade.h"
#include "GeometryCollection/Facades/CollectionMeshFacade.h"
#include "GeometryCollection/Facades/CollectionTransformSelectionFacade.h"
#include "Async/ParallelFor.h"
#include "Containers/Array.h"
#include "Dataflow/DataflowAnyTypeRegistry.h"
#include "Sampling/MeshSurfacePointSampling.h"
#include "Spatial/SparseDynamicPointOctree3.h"
#include "VectorUtil.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DataflowPointsNodes)

#define LOCTEXT_NAMESPACE "DataflowPointsNodes"

namespace UE::Dataflow
{
	void DataflowPointsNodes()
	{
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FFilterPointsByAttributeDataflowNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FGetPointsCollectionDataflowNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowSamplerToPointsNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowCollectionVerticesToPointsNode_v2);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FPointsToDataflowPointsDataflowNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowPointsToPointsDataflowNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowGetPointsBoundsNode);

		// deprecated
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowCollectionVerticesToPointsNode);

		// AutoConvert
		UE_DATAFLOW_REGISTER_AUTOCONVERT(TArray<FVector>, FDataflowPoints, FPointsToDataflowPointsDataflowNode);
		UE_DATAFLOW_REGISTER_AUTOCONVERT(FDataflowPoints, TArray<FVector>, FDataflowPointsToPointsDataflowNode);
	}
}

/* ----------------------------------------------------------------------------------------------------------------------- */

FFilterPointsByAttributeDataflowNode::FFilterPointsByAttributeDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Points);
	RegisterInputConnection(&Attribute);
	RegisterInputConnection(&Value);
	RegisterInputConnection(&Value2);

	RegisterOutputConnection(&FilteredPoints);
	RegisterOutputConnection(&PointSelection);
	RegisterOutputConnection(&Attribute, &Attribute);
}

FDataflowNode::FAttributeKey FFilterPointsByAttributeDataflowNode::GetVertexAttributeToVisualize(UE::Dataflow::FContext& Context, const FName OutputName, const FName RenderGroup) const
{
	FName GroupName = TEXT("Points");

	return FAttributeKey
	{
		.AttributeName = FName(GetValue(Context, &Attribute)),
		.GroupName = GroupName
	};
}

void FFilterPointsByAttributeDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&FilteredPoints))
	{
		FDataflowVertexSelection OutPointSelection;
		FDataflowPoints OutPoints;

		if (IsConnected(&Points))
		{
			const FDataflowPoints& InPoints = GetValue(Context, &Points);
			const FString InAttribute = GetValue(Context, &Attribute);
			const FName InAttributeName = FName(*InAttribute);
			const float InValue = GetValue(Context, &Value);
			const float InValue2 = GetValue(Context, &Value2);

			GeometryCollection::Facades::FPointsFacade PointFacadeInPoints = InPoints.GetPointsFacade();

			const int32 NumPoints = PointFacadeInPoints.GetNumPoints();

			if (NumPoints)
			{
				if (PointFacadeInPoints.HasAttribute(InAttributeName))
				{
					FManagedArrayCollection OutCollection = FManagedArrayCollection();
					TArray<int32> Indices;

					if (PointFacadeInPoints.GetAttributeType(InAttributeName) == EManagedArrayType::FFloatType)
					{
						PointFacadeInPoints.FilterByFloatAttributeToCollection(InAttributeName, Operation, InValue, InValue2, OutCollection);
						PointFacadeInPoints.FilterByFloatAttributeToSelection(InAttributeName, Operation, InValue, InValue2, Indices);
					}
					else if (PointFacadeInPoints.GetAttributeType(InAttributeName) == EManagedArrayType::FVectorType)
					{
						PointFacadeInPoints.FilterByVector3AttributeToCollection(InAttributeName, Operation, InValue, InValue2, OutCollection);				
						PointFacadeInPoints.FilterByVector3AttributeToSelection(InAttributeName, Operation, InValue, InValue2, Indices);
					}

					OutPoints.Set(OutCollection);

					OutPointSelection.Initialize(NumPoints, false);
					OutPointSelection.SetFromArray(Indices);
				}
			}
		}

		SetValue(Context, MoveTemp(OutPointSelection), &PointSelection);
		SetValue(Context, MoveTemp(OutPoints), &FilteredPoints);
	}
	else if (Out->IsA(&Attribute))
	{
		SafeForwardInput(Context, &Attribute, &Attribute);
	}
}

/* ----------------------------------------------------------------------------------------------------------------------- */

FGetPointsCollectionDataflowNode::FGetPointsCollectionDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Points);
	RegisterOutputConnection(&Points, &Points);
	RegisterOutputConnection(&Collection);
}

void FGetPointsCollectionDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Collection))
	{
		const FDataflowPoints& InPoints = GetValue(Context, &Points);
		GeometryCollection::Facades::FPointsFacade PointFacade = InPoints.GetPointsFacade();

		const FManagedArrayCollection& ConstCollection = InPoints.GetPointsFacade().GetConstCollection();
		SetValue(Context, ConstCollection, &Collection);
	}
	else if (Out->IsA(&Points))
	{
		SafeForwardInput(Context, &Points, &Points);
	}
}

/* ----------------------------------------------------------------------------------------------------------------------- */

FDataflowSamplerToPointsNode::FDataflowSamplerToPointsNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Points);
	RegisterInputConnection(&Sampler);
	RegisterInputConnection(&Attribute);

	RegisterOutputConnection(&Points, &Points);
	RegisterOutputConnection(&Attribute, &Attribute);
}

FDataflowNode::FAttributeKey FDataflowSamplerToPointsNode::GetVertexAttributeToVisualize(UE::Dataflow::FContext& Context, const FName OutputName, const FName RenderGroup) const
{
	FName GroupName = TEXT("Points");

	return FAttributeKey
	{
		.AttributeName = FName(GetValue(Context, &Attribute)),
		.GroupName = GroupName
	};
}

void FDataflowSamplerToPointsNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Points))
	{
		if (IsConnected(&Points))
		{
			const FString InAttribute = GetValue(Context, &Attribute);
			const FName InAttributeName = FName(*InAttribute);
			if (InAttributeName.IsNone())
			{
				Context.Error("Attribute name is empty, data will not be set", this, Out);
				SafeForwardInput(Context, &Points, &Points);
				return;
			}

			const FDataflowPoints& InPoints = GetValue(Context, &Points);
			GeometryCollection::Facades::FPointsFacade PointFacadeInPoints = InPoints.GetPointsFacade();

			const int32 NumPoints = PointFacadeInPoints.GetNumPoints();
			if (NumPoints)
			{
				FDataflowPoints OutPoints;
				GeometryCollection::Facades::FPointsFacade PointFacadeOutPoints = OutPoints.GetPointsFacade();
				PointFacadeOutPoints.AddPoints(PointFacadeInPoints.GetPointsAsArray());

				if (IsConnected(&Sampler))
				{
					const FDataflowFloatSampler* FloatSampler = GetValue(Context, &Sampler).TryGet <FDataflowFloatSampler>();
					if (FloatSampler)
					{
						TArray<float> Values; Values.SetNumUninitialized(NumPoints);
						FloatSampler->Sample(TArray<FVector3f>(PointFacadeInPoints.GetPointsAsArray()), Values);

						if (!PointFacadeOutPoints.AddFloatAttribute(InAttributeName, Values))
						{
							SetError(Context, &Points, LOCTEXT("SamplerToPointsAttrAlreadyExist", "Attribute already exist.").ToString());
						}

						SetValue(Context, MoveTemp(OutPoints), &Points);
						return;
					}

					const FDataflowVectorSampler* VectorSampler = GetValue(Context, &Sampler).TryGet<FDataflowVectorSampler>();
					if (VectorSampler)
					{
						TArray<FVector3f> Values; Values.SetNumUninitialized(NumPoints);
						VectorSampler->Sample(TArray<FVector3f>(PointFacadeInPoints.GetPointsAsArray()), Values);

						PointFacadeOutPoints.AddVector3Attribute(InAttributeName, Values);

						SetValue(Context, MoveTemp(OutPoints), &Points);
						return;
					}
				}
				else
				{
					SafeForwardInput(Context, &Points, &Points);
					return;
				}
			}
		}

		SetValue(Context, FDataflowPoints(), &Points);
	}
	else if (Out->IsA(&Attribute))
	{
		SafeForwardInput(Context, &Attribute, &Attribute);
	}
}

/* ----------------------------------------------------------------------------------------------------------------------- */

namespace UE::Dataflow::Private
{
	/** Number of points below which gathering an attribute is not worth spreading over several threads */
	static constexpr int32 MinAttributeGatherBatchSize = 1024;

	/**
	* Gather one vertex attribute onto the generated points
	* a point made from a vertex takes its value as is, a point scattered on a face interpolates the three corners
	* the gather only reads the collection and writes one point each, so it splits across threads as is
	* Interpolate runs on every worker at once and is taken by const reference so that a stateful one fails to compile
	*/
	template<typename AttributeType, typename InterpolateType>
	static TArray<AttributeType> GatherVertexAttributeToPoints(
		const TManagedArray<AttributeType>& VertexValues,
		const TArray<int32>& VertexIndices,
		const TArray<FIntVector>& FaceIndices,
		const TArray<FVector3f>& BarycentricCoords,
		const InterpolateType& Interpolate)
	{
		const int32 NumVertexPoints = VertexIndices.Num();

		TArray<AttributeType> PointValues;
		PointValues.SetNumUninitialized(NumVertexPoints + FaceIndices.Num());

		ParallelFor(TEXT("GatherVertexAttributeToPoints.Vertices"), NumVertexPoints, MinAttributeGatherBatchSize,
			[&PointValues, &VertexValues, &VertexIndices](const int32 Index)
			{
				const int32 VertexIndex = VertexIndices[Index];
				PointValues[Index] = VertexValues.IsValidIndex(VertexIndex) ? VertexValues[VertexIndex] : AttributeType(0);
			});

		ParallelFor(TEXT("GatherVertexAttributeToPoints.Faces"), FaceIndices.Num(), MinAttributeGatherBatchSize,
			[&PointValues, &VertexValues, &FaceIndices, &BarycentricCoords, &Interpolate, NumVertexPoints](const int32 Index)
			{
				const FIntVector Corners = FaceIndices[Index];
				PointValues[NumVertexPoints + Index] =
					(VertexValues.IsValidIndex(Corners[0]) && VertexValues.IsValidIndex(Corners[1]) && VertexValues.IsValidIndex(Corners[2])) ?
					Interpolate(VertexValues[Corners[0]], VertexValues[Corners[1]], VertexValues[Corners[2]], BarycentricCoords[Index]) :
					AttributeType(0);
			});

		return PointValues;
	}

	/**
	* Copy the vertex attributes of the collection over to the generated points
	* a point made from a vertex takes its value as is, a point scattered on a face interpolates the three corners
	* shared by both versions of the CollectionVerticesToPoints node
	*/
	static void CopyVertexAttributesToPoints(
		const FManagedArrayCollection& InCollection,
		const TArray<int32>& VertexIndices,
		const TArray<FIntVector>& FaceIndices,
		const TArray<FVector3f>& BarycentricCoords,
		GeometryCollection::Facades::FPointsFacade& PointFacadeOutPoints,
		UE::Dataflow::FContext& Context,
		const FDataflowNode* Node,
		const FDataflowOutput* Out)
	{
		const TArray<FName> AttributeNames = InCollection.AttributeNames(FGeometryCollection::VerticesGroup);
		for (const FName& Attr : AttributeNames)
		{
			if (Attr == FGeometryCollection::VertexPositionAttribute)
			{
				continue;
			}

			if (InCollection.GetAttributeType(Attr, FGeometryCollection::VerticesGroup) == EManagedArrayType::FFloatType)
			{
				const TManagedArray<float>& FloatAttr = InCollection.GetAttribute<float>(Attr, FGeometryCollection::VerticesGroup);

				const TArray<float> PointFloatAttributes = GatherVertexAttributeToPoints(FloatAttr, VertexIndices, FaceIndices, BarycentricCoords,
					[](float Value0, float Value1, float Value2, const FVector3f& Bary)
					{
						return Value0 * Bary.X + Value1 * Bary.Y + Value2 * Bary.Z;
					});

				if (!PointFacadeOutPoints.AddFloatAttribute(Attr, PointFloatAttributes))
				{
					Context.Warning(FText::Format(LOCTEXT("CollectionVerticesToPointsFloatAttrAlreadyExist", "Float attribute [{0}] already exist."), FText::FromName(Attr)), Node, Out);
				}
			}
			else if (InCollection.GetAttributeType(Attr, FGeometryCollection::VerticesGroup) == EManagedArrayType::FInt32Type)
			{
				const TManagedArray<int32>& IntAttr = InCollection.GetAttribute<int32>(Attr, FGeometryCollection::VerticesGroup);

				const TArray<int32> PointInt32Attributes = GatherVertexAttributeToPoints(IntAttr, VertexIndices, FaceIndices, BarycentricCoords,
					[](int32 Value0, int32 Value1, int32 Value2, const FVector3f& Bary)
					{
						return int32(Value0 * Bary.X + Value1 * Bary.Y + Value2 * Bary.Z);
					});

				if (!PointFacadeOutPoints.AddIntAttribute(Attr, PointInt32Attributes))
				{
					Context.Warning(FText::Format(LOCTEXT("CollectionVerticesToPointsInt32AttrAlreadyExist", "Int32 attribute [{0}] already exist."), FText::FromName(Attr)), Node, Out);
				}
			}
			else if (InCollection.GetAttributeType(Attr, FGeometryCollection::VerticesGroup) == EManagedArrayType::FBoolType)
			{
				const TManagedArray<bool>& BoolAttr = InCollection.GetAttribute<bool>(Attr, FGeometryCollection::VerticesGroup);

				const TArray<bool> PointBoolAttributes = GatherVertexAttributeToPoints(BoolAttr, VertexIndices, FaceIndices, BarycentricCoords,
					[](bool bValue0, bool bValue1, bool bValue2, const FVector3f& Bary)
					{
						const float Value0 = bValue0 ? 1.0f : 0.0f;
						const float Value1 = bValue1 ? 1.0f : 0.0f;
						const float Value2 = bValue2 ? 1.0f : 0.0f;
						return ((Value0 * Bary.X + Value1 * Bary.Y + Value2 * Bary.Z) >= 0.5f);
					});

				if (!PointFacadeOutPoints.AddBoolAttribute(Attr, PointBoolAttributes))
				{
					Context.Warning(FText::Format(LOCTEXT("CollectionVerticesToPointsBoolAttrAlreadyExist", "Bool attribute [{0}] already exist."), FText::FromName(Attr)), Node, Out);
				}
			}
			else if (InCollection.GetAttributeType(Attr, FGeometryCollection::VerticesGroup) == EManagedArrayType::FVectorType)
			{
				const TManagedArray<FVector3f>& VectorAttr = InCollection.GetAttribute<FVector3f>(Attr, FGeometryCollection::VerticesGroup);

				const TArray<FVector3f> PointVec3fAttributes = GatherVertexAttributeToPoints(VectorAttr, VertexIndices, FaceIndices, BarycentricCoords,
					[](const FVector3f& Value0, const FVector3f& Value1, const FVector3f& Value2, const FVector3f& Bary)
					{
						return Value0 * Bary.X + Value1 * Bary.Y + Value2 * Bary.Z;
					});

				if (!PointFacadeOutPoints.AddVector3Attribute(Attr, PointVec3fAttributes))
				{
					Context.Warning(FText::Format(LOCTEXT("CollectionVerticesToPointsVector3fAttrAlreadyExist", "Vector3f attribute [{0}] already exist."), FText::FromName(Attr)), Node, Out);
				}
			}
		}
	}
}

FDataflowCollectionVerticesToPointsNode::FDataflowCollectionVerticesToPointsNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&Selection);
	RegisterOutputConnection(&Points);
}

void FDataflowCollectionVerticesToPointsNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Points))
	{
		if (IsConnected(&Collection))
		{
			const FManagedArrayCollection& InCollection = GetValue(Context, &Collection);

			FDataflowSelection FaceSelection(FGeometryCollection::FacesGroup);

			FDataflowSelection InVertexSelection = GetValue(Context, &Selection);
			if (!InVertexSelection.IsValidForCollection(InCollection))
			{
				// invalid select is equivalent to a select all
				InVertexSelection.Initialize(InCollection.NumElements(FGeometryCollection::VerticesGroup), true);
				FaceSelection.Initialize(InCollection.NumElements(FGeometryCollection::FacesGroup), true);
			}
			else
			{
				// Update the face selection to match the vertex selection
				GeometryCollection::Facades::FCollectionTransformSelectionFacade TransformSelectionFacade(InCollection);
				TArray<int32> SelectionArray = TransformSelectionFacade.ConvertVertexSelectionToFaceSelection(InVertexSelection.AsArray(), true);
				FaceSelection.Initialize(InCollection.NumElements(FGeometryCollection::FacesGroup), false);
				FaceSelection.SetFromArray(SelectionArray);
			}

			TArray<FVector3f> VerticesInCollectionSpace;
			GeometryCollection::Facades::FCollectionMeshFacade MeshFacade(InCollection);
			MeshFacade.GetVerticesInCollectionSpace(VerticesInCollectionSpace);

			TArray<FVector3f> VertexPoints;
			TArray<int32> VertexIndices;
			if (bUseOriginalVertices)
			{
				VertexPoints.Reserve(InVertexSelection.NumSelected());
				VertexIndices.Reserve(InVertexSelection.NumSelected());
				for (int32 Index = 0; Index < InVertexSelection.Num(); ++Index)
				{
					if (InVertexSelection.IsSelected(Index) && VerticesInCollectionSpace.IsValidIndex(Index))
					{
						VertexPoints.Add(VerticesInCollectionSpace[Index]);
						VertexIndices.Add(Index);
					}
				}
			}

			TArray<FVector3f> FacePoints;
			TArray<FIntVector> FaceIndices;
			TArray<FVector3f> BarycentricCoords;

			// Scatter points on faces
			if (bScatterExtraPoints)
			{
				FRandomStream RandomStream;

				if (bDeterministic)
				{
					RandomStream.Initialize(RandomSeed);
				}
				else
				{
					RandomStream.GenerateNewSeed();
				}
				if (InCollection.HasAttribute(FGeometryCollection::TransformAttribute, FGeometryCollection::TransformGroup))
				{
					const TManagedArray<FTransform3f>& BoneTransforms = InCollection.GetAttribute<FTransform3f>(FGeometryCollection::TransformAttribute, FGeometryCollection::TransformGroup);
					for (int32 Idx = 0; Idx < BoneTransforms.Num(); ++Idx)
					{
						const TArrayView<const FIntVector> Triangles = MeshFacade.GetTriangles(Idx);

						// GetTriangles resolves the bone through the geometry index, the face offset has to be looked up the same way
						// using the bone index directly tests the wrong faces against the selection as soon as the two differ
						const int32 GeometryIndex = MeshFacade.TransformToGeometryIndexAttribute.IsValidIndex(Idx) ? MeshFacade.TransformToGeometryIndexAttribute[Idx] : INDEX_NONE;
						const int32 FaceStart = MeshFacade.FaceStartAttribute.IsValidIndex(GeometryIndex) ? MeshFacade.FaceStartAttribute[GeometryIndex] : 0;

						for (int32 IdxTriangle = 0; IdxTriangle < Triangles.Num(); ++IdxTriangle)
						{
							const int32 GlobalFaceIndex = IdxTriangle + FaceStart;

							if (FaceSelection.IsValidIndex(GlobalFaceIndex) && FaceSelection.IsSelected(GlobalFaceIndex))
							{
								const FIntVector Triangle = Triangles[IdxTriangle];
								if (VerticesInCollectionSpace.IsValidIndex(Triangle[0]) && VerticesInCollectionSpace.IsValidIndex(Triangle[1]) && VerticesInCollectionSpace.IsValidIndex(Triangle[2]))
								{
									const FVector VertexA = FVector(VerticesInCollectionSpace[Triangle[0]]);
									const FVector VertexB = FVector(VerticesInCollectionSpace[Triangle[1]]);
									const FVector VertexC = FVector(VerticesInCollectionSpace[Triangle[2]]);

									// Area of triangle
									const double AreaTriangleABC = 0.5 * FVector::CrossProduct(VertexB - VertexA, VertexC - VertexA).Length();

									const int32 NumPointsToScatter = FMath::Min((int64)(AreaTriangleABC * PointDensity), (int64)INT32_MAX);

									for (int32 IdxPoint = 0; IdxPoint < NumPointsToScatter; ++IdxPoint)
									{
										float A = RandomStream.FRandRange(0.f, 1.f);
										float B = RandomStream.FRandRange(0.f, 1.f);
										if (A > B)
										{
											Swap(A, B);
										}
										const float U = A;
										const float V = B - A;
										const float W = 1.0 - B;
										BarycentricCoords.Add(FVector3f(U, V, W));
										FaceIndices.Add(Triangles[IdxTriangle]);

										FVector NewPoint = VertexA * U + VertexB * V + VertexC * W;
										FacePoints.Add(FVector3f(NewPoint));
									}
								}
							}
						}
					}
				}
				else
				{
					Context.Warning(LOCTEXT("MissingTransformAttribute", "Collection is missing the transform attribute"), this, Out);
				}
			}

			// Add the positions to the point collection
			FDataflowPoints OutPoints;
			GeometryCollection::Facades::FPointsFacade PointFacadeOutPoints = OutPoints.GetPointsFacade();
			if (VertexPoints.Num())
			{
				PointFacadeOutPoints.AddPoints(VertexPoints);
			}
			if (FacePoints.Num())
			{
				PointFacadeOutPoints.AppendPoints(FacePoints);
			}

			// Copy and/or interpolate attributes
			if (bCopyAttributes)
			{
				UE::Dataflow::Private::CopyVertexAttributesToPoints(InCollection, VertexIndices, FaceIndices, BarycentricCoords, PointFacadeOutPoints, Context, this, Out);
			}

			SetValue(Context, MoveTemp(OutPoints), &Points);
			return;
		}

		SetValue(Context, FDataflowPoints(), &Points);
	}
}

/* ----------------------------------------------------------------------------------------------------------------------- */

FDataflowCollectionVerticesToPointsNode_v2::FDataflowCollectionVerticesToPointsNode_v2(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&Selection);
	RegisterInputConnection(&DensityMapAttribute);
	RegisterOutputConnection(&Points);
}

void FDataflowCollectionVerticesToPointsNode_v2::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Points))
	{
		if (IsConnected(&Collection))
		{
			const FManagedArrayCollection& InCollection = GetValue(Context, &Collection);

			FDataflowSelection FaceSelection(FGeometryCollection::FacesGroup);

			FDataflowSelection InVertexSelection = GetValue(Context, &Selection);
			if (!InVertexSelection.IsValidForCollection(InCollection))
			{
				// invalid select is equivalent to a select all
				InVertexSelection.Initialize(InCollection.NumElements(FGeometryCollection::VerticesGroup), true);
				FaceSelection.Initialize(InCollection.NumElements(FGeometryCollection::FacesGroup), true);
			}
			else
			{
				// Update the face selection to match the vertex selection
				GeometryCollection::Facades::FCollectionTransformSelectionFacade TransformSelectionFacade(InCollection);
				TArray<int32> SelectionArray = TransformSelectionFacade.ConvertVertexSelectionToFaceSelection(InVertexSelection.AsArray(), true);
				FaceSelection.Initialize(InCollection.NumElements(FGeometryCollection::FacesGroup), false);
				FaceSelection.SetFromArray(SelectionArray);
			}

			TArray<FVector3f> VerticesInCollectionSpace;
			GeometryCollection::Facades::FCollectionMeshFacade MeshFacade(InCollection);
			MeshFacade.GetVerticesInCollectionSpace(VerticesInCollectionSpace);

			TArray<FVector3f> VertexPoints;
			TArray<int32> VertexIndices;
			if (bUseOriginalVertices)
			{
				VertexPoints.Reserve(InVertexSelection.NumSelected());
				VertexIndices.Reserve(InVertexSelection.NumSelected());
				for (int32 Index = 0; Index < InVertexSelection.Num(); ++Index)
				{
					if (InVertexSelection.IsSelected(Index) && VerticesInCollectionSpace.IsValidIndex(Index))
					{
						VertexPoints.Add(VerticesInCollectionSpace[Index]);
						VertexIndices.Add(Index);
					}
				}
			}

			TArray<FVector3f> FacePoints;
			TArray<FIntVector> FaceIndices;
			TArray<FVector3f> BarycentricCoords;

			// Scatter points on faces
			if (bScatterExtraPoints)
			{
				FRandomStream RandomStream;

				if (bDeterministic)
				{
					RandomStream.Initialize(RandomSeed);
				}
				else
				{
					RandomStream.GenerateNewSeed();
				}

				// optional per vertex density map, we fall back to a uniform density when we cannot find it
				const FString InDensityMap = GetValue(Context, &DensityMapAttribute);
				const TManagedArray<float>* DensityWeights = nullptr;
				if (!InDensityMap.IsEmpty())
				{
					// FindAttributeTyped and not FindAttribute, the latter asserts on an attribute of another type instead of returning null
					DensityWeights = InCollection.FindAttributeTyped<float>(FName(InDensityMap), FGeometryCollection::VerticesGroup);
					if (!DensityWeights)
					{
						Context.Warning(FText::Format(LOCTEXT("CollectionVerticesToPointsDensityMapNotFound", "Density map [{0}] could not be found as a per vertex float attribute, using a uniform density."),
							FText::FromString(InDensityMap)), this, Out);
					}
				}

				if (InCollection.HasAttribute(FGeometryCollection::TransformAttribute, FGeometryCollection::TransformGroup))
				{
					// density of the three corners of a triangle, 1 when we have no map so that the density stays uniform
					const auto GetCornerWeights = [DensityWeights](const FIntVector& Triangle)
					{
						return DensityWeights ?
							FVector3f(FMath::Max((*DensityWeights)[Triangle[0]], 0.f), FMath::Max((*DensityWeights)[Triangle[1]], 0.f), FMath::Max((*DensityWeights)[Triangle[2]], 0.f)) :
							FVector3f(1.f, 1.f, 1.f);
					};

					// collect the triangles we can scatter on and how likely each of them is to be picked
					// we weight them by their area scaled by the highest of their three densities
					// and reject down to the real density when sampling, so a triangle is never rounded down to no point at all
					TArray<FIntVector> ScatterTriangles;
					TArray<float> ScatterWeights;
					float TotalScatterWeight = 0.f;
					double TotalWeightedArea = 0.0;
					double TotalScatterArea = 0.0;
					UE::Geometry::FAxisAlignedBox3d ScatterBounds = UE::Geometry::FAxisAlignedBox3d::Empty();

					const TManagedArray<FTransform3f>& BoneTransforms = InCollection.GetAttribute<FTransform3f>(FGeometryCollection::TransformAttribute, FGeometryCollection::TransformGroup);
					for (int32 Idx = 0; Idx < BoneTransforms.Num(); ++Idx)
					{
						const TArrayView<const FIntVector> Triangles = MeshFacade.GetTriangles(Idx);

						// GetTriangles resolves the bone through the geometry index, the face offset has to be looked up the same way
						// using the bone index directly picks the wrong faces as soon as the two differ
						const int32 GeometryIndex = MeshFacade.TransformToGeometryIndexAttribute.IsValidIndex(Idx) ? MeshFacade.TransformToGeometryIndexAttribute[Idx] : INDEX_NONE;
						const int32 FaceStart = MeshFacade.FaceStartAttribute.IsValidIndex(GeometryIndex) ? MeshFacade.FaceStartAttribute[GeometryIndex] : 0;

						for (int32 IdxTriangle = 0; IdxTriangle < Triangles.Num(); ++IdxTriangle)
						{
							const int32 GlobalFaceIndex = IdxTriangle + FaceStart;

							if (FaceSelection.IsValidIndex(GlobalFaceIndex) && FaceSelection.IsSelected(GlobalFaceIndex))
							{
								const FIntVector Triangle = Triangles[IdxTriangle];
								if (VerticesInCollectionSpace.IsValidIndex(Triangle[0]) && VerticesInCollectionSpace.IsValidIndex(Triangle[1]) && VerticesInCollectionSpace.IsValidIndex(Triangle[2]))
								{
									const FVector VertexA = FVector(VerticesInCollectionSpace[Triangle[0]]);
									const FVector VertexB = FVector(VerticesInCollectionSpace[Triangle[1]]);
									const FVector VertexC = FVector(VerticesInCollectionSpace[Triangle[2]]);

									// Area of triangle
									const double AreaTriangleABC = 0.5 * FVector::CrossProduct(VertexB - VertexA, VertexC - VertexA).Length();

									const FVector3f CornerWeights = GetCornerWeights(Triangle);
									const float MaxWeight = CornerWeights.GetMax();
									if (AreaTriangleABC <= 0.0 || MaxWeight <= 0.f)
									{
										continue;
									}

									ScatterTriangles.Add(Triangle);
									ScatterWeights.Add(float(AreaTriangleABC) * MaxWeight);
									TotalScatterWeight += float(AreaTriangleABC) * MaxWeight;
									TotalWeightedArea += AreaTriangleABC * double((CornerWeights.X + CornerWeights.Y + CornerWeights.Z) / 3.f);
									TotalScatterArea += AreaTriangleABC;

									// only the triangles we can really scatter on, so the bounds cover where the points will land
									ScatterBounds.Contain(VertexA);
									ScatterBounds.Contain(VertexB);
									ScatterBounds.Contain(VertexC);
								}
							}
						}
					}

					UE::Geometry::TWeightedSamplingAliasTable<float> ScatterTable;
					if (ScatterTable.Init(ScatterWeights, TotalScatterWeight, false))
					{
						// the point count comes from the whole surface instead of from each triangle in turn
						// so that the result only depends on the area we scatter on and not on how it is tessellated
						const double NumPointsExpected = FMath::Min(TotalWeightedArea * PointDensity, double(INT32_MAX - 1));
						int32 NumPointsToScatter = int32(FMath::Floor(NumPointsExpected));

						// resolve the leftover fraction of a point randomly so that the average density stays exact
						// this is what lets a surface smaller than one point still scatter something once in a while
						if (RandomStream.FRand() < NumPointsExpected - double(NumPointsToScatter))
						{
							++NumPointsToScatter;
						}

						// a rejected sample does not produce a point so we need more draws than points
						// the acceptance rate is the ratio of the two totals, we take a margin on top of it and give up after that
						const int32 NumCandidates = FMath::Max(CandidatesPerPoint, 1);
						const double AcceptanceScale = (TotalWeightedArea > 0.0) ? double(TotalScatterWeight) / TotalWeightedArea : 1.0;
						const int32 MaxDraws = int32(FMath::Min(4.0 * double(NumPointsToScatter) * AcceptanceScale * double(NumCandidates) + 64.0, double(INT32_MAX)));

						FacePoints.Reserve(NumPointsToScatter);
						FaceIndices.Reserve(NumPointsToScatter);
						BarycentricCoords.Reserve(NumPointsToScatter);

						// spacing we would get if the points were perfectly spread over the surface
						// it sizes the octree leaves and bounds how far we bother looking for a neighbour
						// this comes from the area we actually scatter on and not from the weighted one,
						// a map that is dark everywhere lowers the weighted area and the point count together and the points end up further apart, not closer
						const double IdealSpacing = (NumPointsToScatter > 0 && TotalScatterArea > 0.0) ? FMath::Sqrt(TotalScatterArea / double(NumPointsToScatter)) : 1.0;
						const double SearchRadius = 3.0 * IdealSpacing;

						// a sparse octree rather than a uniform grid: the points land on a surface, so most of a query ball is empty space,
						// and a grid charges for every cell the ball covers whether or not anything is in it. the octree only holds cells that
						// exist and drops a whole subtree as soon as its box is further away than the nearest point found so far
						//
						// we fill it one point at a time, so cells have to split as they fill. the depth is only a floor on how small
						// a cell may get, the point budget is what the leaves actually settle on
						//
						// the budget trades the two halves of a query against each other: a smaller one leaves more cells to reject
						// by their box, a larger one leaves more points to measure once a cell is kept. rejecting boxes measured as
						// the heavier half, so the leaves are deliberately fatter than one point
						UE::Geometry::FSparseDynamicPointOctree3 PointOctree;
						PointOctree.MaxTreeDepth = 6;
						PointOctree.MaxPointsPerCell = 16;

						// a root cell is addressed by an int32, and a point past that range is clamped onto the last index
						// rather than rejected, which later leaves the range walk in a loop it cannot come out of
						//
						// the index is taken from the absolute coordinate, so the octree is fed positions measured from the middle
						// of the scatter bounds: what it has to index is then the size of the region, never how far it sits from
						// the origin. distances are handed back in collection space, which translating cannot change
						const FVector3d OctreeOrigin = ScatterBounds.Center();

						// the region can still be wide next to a spacing a density map has driven right down, so put a floor
						// under the root size as well. between the two the root index stays six orders inside the type
						const double MaxScatterExtent = ScatterBounds.MaxDim();
						const double MinRootDimension = (MaxScatterExtent > 0.0) ? MaxScatterExtent / 1.0e6 : 0.0;
						PointOctree.RootDimension = FMath::Max(IdealSpacing * 8.0, MinRootDimension);

						// handed to every query so the traversal queue is allocated once instead of once per candidate
						TArray<const UE::Geometry::FSparsePointOctreeCell*> OctreeQueryBuffer;

						int32 IdxDraw = 0;
						while (IdxDraw < MaxDraws && FacePoints.Num() < NumPointsToScatter)
						{
							// best candidate sampling, we try a few positions for the same point
							// and keep the one sitting furthest from everything placed so far, which breaks up the clumps a uniform random draw leaves behind
							FVector3f BestPoint(0.f);
							FVector3f BestBary(0.f);
							FIntVector BestTriangle(0);
							float BestScore = -1.f;

							for (int32 IdxCandidate = 0; IdxCandidate < NumCandidates && IdxDraw < MaxDraws; ++IdxCandidate)
							{
								++IdxDraw;

								// pick a triangle proportionally to its weight then a uniform point inside it
								// the draws are pulled out one at a time, the order arguments are evaluated in is up to the compiler
								// and passing two of them straight into a call would make the same seed give different points from one build to another
								const float TriangleRandom0 = RandomStream.GetFraction();
								const float TriangleRandom1 = RandomStream.GetFraction();
								const float BaryRandom0 = RandomStream.GetFraction();
								const float BaryRandom1 = RandomStream.GetFraction();

								const FIntVector Triangle = ScatterTriangles[ScatterTable.Sample(TriangleRandom0, TriangleRandom1)];
								const FVector3f Bary = UE::Geometry::VectorUtil::UniformSampleTriangleBarycentricCoords<float>(BaryRandom0, BaryRandom1);

								// reject the sample against the interpolated density
								// so that the points follow the map inside the triangle and not just from triangle to triangle
								float LocalDensity = 1.f;
								if (DensityWeights)
								{
									const FVector3f CornerWeights = GetCornerWeights(Triangle);
									LocalDensity = FVector3f::DotProduct(CornerWeights, Bary);
									if (RandomStream.FRand() * CornerWeights.GetMax() > LocalDensity)
									{
										continue;
									}
								}

								const FVector3f VertexA = VerticesInCollectionSpace[Triangle[0]];
								const FVector3f VertexB = VerticesInCollectionSpace[Triangle[1]];
								const FVector3f VertexC = VerticesInCollectionSpace[Triangle[2]];
								const FVector3f CandidatePoint = VertexA * Bary.X + VertexB * Bary.Y + VertexC * Bary.Z;

								float DistanceSq = 0.f;
								bool bHasNeighbour = false;
								if (FacePoints.Num() > 0)
								{
									// the distance itself stays in float so the score ranks candidates exactly as the hash grid did,
									// only the octree's own cell pruning runs in double
									const auto DistanceSqFunc = [&FacePoints, &CandidatePoint](int32 PointIndex) -> double
									{
										return double(FVector3f::DistSquared(FacePoints[PointIndex], CandidatePoint));
									};

									const int32 NearestIndex = PointOctree.FindClosestPoint(FVector3d(CandidatePoint) - OctreeOrigin, SearchRadius,
										[](int32) { return true; }, DistanceSqFunc, &OctreeQueryBuffer);
									if (NearestIndex != INDEX_NONE)
									{
										bHasNeighbour = true;
										DistanceSq = FVector3f::DistSquared(FacePoints[NearestIndex], CandidatePoint);
									}
								}

								// with a neighbour to measure against we scale by the local density, otherwise the emptiest part of the surface
								// always wins on distance alone and the areas the map wants sparse end up filled in,
								// the ideal spacing goes as 1/sqrt(density) so scaling the squared distance by it makes the score mean the same thing everywhere
								//
								// with nothing in range there is no distance to compare and scoring the candidates by density alone would
								// weight the map in a second time on top of the draw, so we keep the first one and let the draw decide
								const float CandidateScore = bHasNeighbour ? DistanceSq * LocalDensity : TNumericLimits<float>::Max();
								if (CandidateScore > BestScore)
								{
									BestScore = CandidateScore;
									BestPoint = CandidatePoint;
									BestBary = Bary;
									BestTriangle = Triangle;
								}
							}

							// every candidate of that round was rejected by the density map, try again
							if (BestScore < 0.f)
							{
								continue;
							}

							BarycentricCoords.Add(BestBary);
							FaceIndices.Add(BestTriangle);
							const int32 NewPointIndex = FacePoints.Add(BestPoint);
							// _DynamicExpand and not InsertPoint: the plain insert only ever descends one level, so filling the tree
							// point by point leaves everything added early sitting in a coarse cell that every later query has to walk
							PointOctree.InsertPoint_DynamicExpand(NewPointIndex,
								[&FacePoints, &OctreeOrigin](int32 PointIndex) { return FVector3d(FacePoints[PointIndex]) - OctreeOrigin; });
						}
					}
				}
				else
				{
					Context.Warning(LOCTEXT("MissingTransformAttribute", "Collection is missing the transform attribute"), this, Out);
				}
			}

			// Add the positions to the point collection
			FDataflowPoints OutPoints;
			GeometryCollection::Facades::FPointsFacade PointFacadeOutPoints = OutPoints.GetPointsFacade();
			if (VertexPoints.Num())
			{
				PointFacadeOutPoints.AddPoints(VertexPoints);
			}
			if (FacePoints.Num())
			{
				PointFacadeOutPoints.AppendPoints(FacePoints);
			}

			// Copy and/or interpolate attributes
			if (bCopyAttributes)
			{
				UE::Dataflow::Private::CopyVertexAttributesToPoints(InCollection, VertexIndices, FaceIndices, BarycentricCoords, PointFacadeOutPoints, Context, this, Out);
			}

			SetValue(Context, MoveTemp(OutPoints), &Points);
			return;
		}

		SetValue(Context, FDataflowPoints(), &Points);
	}
}


/* ----------------------------------------------------------------------------------------------------------------------- */

FPointsToDataflowPointsDataflowNode::FPointsToDataflowPointsDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Points);
	RegisterOutputConnection(&OutPoints);
}

void FPointsToDataflowPointsDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&OutPoints))
	{
		const TArray<FVector>& InPoints = GetValue(Context, &Points);

		FDataflowPoints DataflowPoints;
		GeometryCollection::Facades::FPointsFacade PointFacade = DataflowPoints.GetPointsFacade();
		PointFacade.AddPoints(InPoints);

		FDataflowPoints OutDataflowPoints;
		OutDataflowPoints.Set(PointFacade.GetConstCollection());

		SetValue(Context, MoveTemp(OutDataflowPoints), &OutPoints);
	}
}

/* ----------------------------------------------------------------------------------------------------------------------- */

FDataflowPointsToPointsDataflowNode::FDataflowPointsToPointsDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Points);
	RegisterOutputConnection(&OutPoints);
}

void FDataflowPointsToPointsDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&OutPoints))
	{
		const FDataflowPoints& InPoints = GetValue(Context, &Points);
		GeometryCollection::Facades::FPointsFacade PointFacade = InPoints.GetPointsFacade();

		TArray<FVector> PointsArr = PointFacade.GetPointsAsArray();

		SetValue(Context, MoveTemp(PointsArr), &OutPoints);
	}
}

/* ----------------------------------------------------------------------------------------------------------------------- */

FDataflowGetPointsBoundsNode::FDataflowGetPointsBoundsNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Points);
	RegisterInputConnection(&Selection);

	RegisterOutputConnection(&Points, &Points);
	RegisterOutputConnection(&Bounds);
	RegisterOutputConnection(&Sphere);
}

void FDataflowGetPointsBoundsNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Points))
	{
		SafeForwardInput(Context, &Points, &Points);
		return;
	}
	else if (Out->IsA(&Bounds) || Out->IsA(&Sphere))
	{
		FDataflowPoints InPoints = GetValue(Context, &Points, Points);

		GeometryCollection::Facades::FPointsFacade PointsFacade = InPoints.GetPointsFacade();
		TArray<FVector> InPointsArr = PointsFacade.GetPointsAsArray();

		FDataflowVertexSelection InSelection;
		if (IsConnected(&Selection))
		{
			InSelection = GetValue(Context, &Selection);
		}
		else
		{
			InSelection.Initialize(InPointsArr.Num(), true);
		}

		TArray<int32> SelectionArray = InSelection.AsArray();

		TArray<FVector> SelectedVertices;
		SelectedVertices.Reserve(SelectionArray.Num());
		
		// Output bounding box
		FBox OutBox;
		for (int32 Index = 0; Index < SelectionArray.Num(); ++Index)
		{
			if (InPointsArr.IsValidIndex(SelectionArray[Index]))
			{
				OutBox += FVector(InPointsArr[SelectionArray[Index]]);
				SelectedVertices.Add(FVector(InPointsArr[SelectionArray[Index]]));
			}
		}

		SetValue(Context, OutBox, &Bounds);

		// Output bounding sphere
		if (SelectedVertices.Num() > 0)
		{
			FSphere OutSphere(&SelectedVertices[0], SelectedVertices.Num());
				
			SetValue(Context, OutSphere, &Sphere);
		}
		else
		{
			SetValue(Context, FSphere(), &Sphere);
		}
	}
}

/* ----------------------------------------------------------------------------------------------------------------------- */

#undef LOCTEXT_NAMESPACE
