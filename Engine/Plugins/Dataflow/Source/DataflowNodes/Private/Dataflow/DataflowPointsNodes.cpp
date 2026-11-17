// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowPointsNodes.h"
#include "Dataflow/DataflowCore.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/GeometryCollectionAlgo.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#include "GeometryCollection/Facades/PointsFacade.h"
#include "GeometryCollection/Facades/CollectionMeshFacade.h"
#include "GeometryCollection/Facades/CollectionTransformSelectionFacade.h"
#include "Containers/Array.h"
#include "Dataflow/DataflowAnyTypeRegistry.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DataflowPointsNodes)

#define LOCTEXT_NAMESPACE "DataflowPointsNodes"

namespace UE::Dataflow
{
	void DataflowPointsNodes()
	{
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FFilterPointsByAttributeDataflowNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FGetPointsCollectionDataflowNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowSamplerToPointsNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowCollectionVerticesToPointsNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FPointsToDataflowPointsDataflowNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowPointsToPointsDataflowNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowGetPointsBoundsNode);

		// deprecated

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

						for (int32 IdxTriangle = 0; IdxTriangle < Triangles.Num(); ++IdxTriangle)
						{
							const int32 GlobalFaceIndex = IdxTriangle + (MeshFacade.FaceStartAttribute.IsValidIndex(Idx) ? MeshFacade.FaceStartAttribute[Idx] : 0);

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

						TArray<float> PointFloatAttributes;
						PointFloatAttributes.Reserve(VertexIndices.Num() + FacePoints.Num());

						if (VertexIndices.Num())
						{
							for (int32 Index = 0; Index < VertexIndices.Num(); ++Index)
							{
								float FloatValue = 0.0f;
								if (FloatAttr.IsValidIndex(VertexIndices[Index]))
								{
									FloatValue = FloatAttr[VertexIndices[Index]];
								}
								PointFloatAttributes.Add(FloatValue);
							}
						}

						if (FaceIndices.Num())
						{
							for (int32 Index = 0; Index < FaceIndices.Num(); ++Index)
							{
								float FloatValue = 0.0f;
								const FIntVector Indices = FaceIndices[Index];
								if (FloatAttr.IsValidIndex(Indices[0]) && FloatAttr.IsValidIndex(Indices[1]) && FloatAttr.IsValidIndex(Indices[2]))
								{
									const float Value0 = FloatAttr[Indices[0]];
									const float Value1 = FloatAttr[Indices[1]];
									const float Value2 = FloatAttr[Indices[2]];
									const FVector3f Bary = BarycentricCoords[Index];
									FloatValue = (Value0 * Bary.X + Value1 * Bary.Y + Value2 * Bary.Z);
								}
								PointFloatAttributes.Add(FloatValue);
							}
						}

						if (!PointFacadeOutPoints.AddFloatAttribute(Attr, PointFloatAttributes))
						{
							Context.Warning(FText::Format(LOCTEXT("CollectionVerticesToPointsFloatAttrAlreadyExist", "Float attribute [{0}] already exist."), FText::FromName(Attr)), this, Out);
						}
					}
					else if (InCollection.GetAttributeType(Attr, FGeometryCollection::VerticesGroup) == EManagedArrayType::FInt32Type)
					{
						const TManagedArray<int32>& IntAttr = InCollection.GetAttribute<int32>(Attr, FGeometryCollection::VerticesGroup);
						
						TArray<int32> PointInt32Attributes;
						PointInt32Attributes.Reserve(VertexIndices.Num() + FacePoints.Num());

						if (VertexIndices.Num())
						{
							for (int32 Index = 0; Index < VertexIndices.Num(); ++Index)
							{
								int32 Int32Value = 0;
								if (IntAttr.IsValidIndex(VertexIndices[Index]))
								{
									Int32Value = IntAttr[VertexIndices[Index]];
								}
								PointInt32Attributes.Add(Int32Value);
							}
						}

						if (FaceIndices.Num())
						{
							for (int32 Index = 0; Index < FaceIndices.Num(); ++Index)
							{
								int32 Int32Value = 0;
								const FIntVector Indices = FaceIndices[Index];
								if (IntAttr.IsValidIndex(Indices[0]) && IntAttr.IsValidIndex(Indices[1]) && IntAttr.IsValidIndex(Indices[2]))
								{
									const int32 Value0 = IntAttr[Indices[0]];
									const int32 Value1 = IntAttr[Indices[1]];
									const int32 Value2 = IntAttr[Indices[2]];
									const FVector3f Bary = BarycentricCoords[Index];
									Int32Value = int32(Value0 * Bary.X + Value1 * Bary.Y + Value2 * Bary.Z);
								}
								PointInt32Attributes.Add(Int32Value);
							}
						}

						if (!PointFacadeOutPoints.AddIntAttribute(Attr, PointInt32Attributes))
						{
							Context.Warning(FText::Format(LOCTEXT("CollectionVerticesToPointsInt32AttrAlreadyExist", "Int32 attribute [{0}] already exist."), FText::FromName(Attr)), this, Out);
						}
					}
					else if (InCollection.GetAttributeType(Attr, FGeometryCollection::VerticesGroup) == EManagedArrayType::FBoolType)
					{
						const TManagedArray<bool>& BoolAttr = InCollection.GetAttribute<bool>(Attr, FGeometryCollection::VerticesGroup);

						TArray<bool> PointBoolAttributes;
						PointBoolAttributes.Reserve(VertexIndices.Num() + FacePoints.Num());

						if (VertexIndices.Num())
						{
							for (int32 Index = 0; Index < VertexIndices.Num(); ++Index)
							{
								bool BoolValue = false;
								if (BoolAttr.IsValidIndex(VertexIndices[Index]))
								{
									BoolValue = BoolAttr[VertexIndices[Index]];
								}
								PointBoolAttributes.Add(BoolValue);
							}
						}

						if (FaceIndices.Num())
						{
							for (int32 Index = 0; Index < FaceIndices.Num(); ++Index)
							{
								bool BoolValue = false;
								const FIntVector Indices = FaceIndices[Index];
								if (BoolAttr.IsValidIndex(Indices[0]) && BoolAttr.IsValidIndex(Indices[1]) && BoolAttr.IsValidIndex(Indices[2]))
								{
									const float Value0 = BoolAttr[Indices[0]] ? 1.0f : 0.0f;
									const float Value1 = BoolAttr[Indices[1]] ? 1.0f : 0.0f;
									const float Value2 = BoolAttr[Indices[2]] ? 1.0f : 0.0f;
									const FVector3f Bary = BarycentricCoords[Index];
									BoolValue = ((Value0 * Bary.X + Value1 * Bary.Y + Value2 * Bary.Z) >= 0.5f);
								}
								PointBoolAttributes.Add(BoolValue);
							}
						}
						if (!PointFacadeOutPoints.AddBoolAttribute(Attr, PointBoolAttributes))
						{
							Context.Warning(FText::Format(LOCTEXT("CollectionVerticesToPointsBoolAttrAlreadyExist", "Bool attribute [{0}] already exist."), FText::FromName(Attr)), this, Out);
						}
					}
					else if (InCollection.GetAttributeType(Attr, FGeometryCollection::VerticesGroup) == EManagedArrayType::FVectorType)
					{
						const TManagedArray<FVector3f>& VectorAttr = InCollection.GetAttribute<FVector3f>(Attr, FGeometryCollection::VerticesGroup);

						TArray<FVector3f> PointVec3fAttributes;
						PointVec3fAttributes.Reserve(VertexIndices.Num() + FacePoints.Num());

						if (VertexIndices.Num())
						{
							for (int32 Index = 0; Index < VertexIndices.Num(); ++Index)
							{
								FVector3f Vec3fValue(0);
								if (VectorAttr.IsValidIndex(VertexIndices[Index]))
								{
									Vec3fValue = VectorAttr[VertexIndices[Index]];
								}
								PointVec3fAttributes.Add(Vec3fValue);
							}
						}

						if (FaceIndices.Num())
						{
							for (int32 Index = 0; Index < FaceIndices.Num(); ++Index)
							{
								FVector3f Vec3fValue(0);
								const FIntVector Indices = FaceIndices[Index];
								if (VectorAttr.IsValidIndex(Indices[0]) && VectorAttr.IsValidIndex(Indices[1]) && VectorAttr.IsValidIndex(Indices[2]))
								{
									const FVector3f Value0 = VectorAttr[Indices[0]];
									const FVector3f Value1 = VectorAttr[Indices[1]];
									const FVector3f Value2 = VectorAttr[Indices[2]];
									const FVector3f Bary = BarycentricCoords[Index];
									Vec3fValue = (Value0* Bary.X + Value1 * Bary.Y + Value2 * Bary.Z);
								}
								PointVec3fAttributes.Add(Vec3fValue);
							}
						}

						if (!PointFacadeOutPoints.AddVector3Attribute(Attr, PointVec3fAttributes))
						{
							Context.Warning(FText::Format(LOCTEXT("CollectionVerticesToPointsVector3fAttrAlreadyExist", "Vector3f attribute [{0}] already exist."), FText::FromName(Attr)), this, Out);
						}
					}
				}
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
