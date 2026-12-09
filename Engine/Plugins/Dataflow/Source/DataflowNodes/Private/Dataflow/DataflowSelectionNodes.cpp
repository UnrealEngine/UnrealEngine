// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Dataflow/DataflowSelectionNodes.h"
#include "Engine/StaticMesh.h"
#include "GeometryCollection/Facades/CollectionSelectionFacade.h"
#include "Dataflow/DataflowSelection.h"
#include "GeometryCollection/Facades/CollectionCurveFacade.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/Facades/CollectionTransformFacade.h"
#include "Spatial/PointHashGrid3.h"
#include "Async/ParallelFor.h"
#include "Containers/StaticArray.h"

#include <atomic>

#include UE_INLINE_GENERATED_CPP_BY_NAME(DataflowSelectionNodes)

#define LOCTEXT_NAMESPACE "DataflowSelectionNodes"

namespace UE::Dataflow
{
	void RegisterSelectionNodes()
	{
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FSelectionSetDataflowNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FMakeSelectionSetDataflowNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FGetSelectionSetDataflowNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowCollectionMirrorSelectionNode);
	}
};

namespace UE::Dataflow::Private
{
	enum class ECollectionSpacePositionsResult : uint8
	{
		Success,
		UnsupportedGroup,
		InvalidIndices,
	};

	/** @return the largest squared corner distance, under the corner pairing that minimizes it */
	static double ComputeCornerMatchErrorSquared(const TStaticArray<FVector, 3>& CornersA, const TStaticArray<FVector, 3>& CornersB)
	{
		static constexpr int32 Pairings[6][3] = { {0, 1, 2}, {0, 2, 1}, {1, 0, 2}, {1, 2, 0}, {2, 0, 1}, {2, 1, 0} };

		double MinErrorSquared = TNumericLimits<double>::Max();
		for (int32 PairingIndex = 0; PairingIndex < 6; ++PairingIndex)
		{
			double ErrorSquared = 0.0;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				ErrorSquared = FMath::Max(ErrorSquared, FVector::DistSquared(CornersA[Corner], CornersB[Pairings[PairingIndex][Corner]]));
			}
			MinErrorSquared = FMath::Min(MinErrorSquared, ErrorSquared);
		}
		return MinErrorSquared;
	}

	/** OutFaceCorners is only filled for the faces group */
	static ECollectionSpacePositionsResult ComputeCollectionSpacePositions(const FManagedArrayCollection& InCollection, const FName GroupName, const bool bParallel, TArray<FVector>& OutPositions, TArray<TStaticArray<FVector, 3>>& OutFaceCorners)
	{
		using namespace GeometryCollection::Facades;

		const EParallelForFlags ParallelForFlags = bParallel ? EParallelForFlags::None : EParallelForFlags::ForceSingleThread;
		std::atomic<bool> bHasInvalidIndices = false;

		if (GroupName == FDataflowTransformSelection::TransformGroupName)
		{
			const FCollectionTransformFacade TransformFacade(InCollection);
			if (!TransformFacade.IsValid())
			{
				return ECollectionSpacePositionsResult::UnsupportedGroup;
			}
			const TArray<FTransform> CollectionSpaceTransforms = TransformFacade.ComputeCollectionSpaceTransforms();
			OutPositions.Reserve(CollectionSpaceTransforms.Num());
			for (const FTransform& Transform : CollectionSpaceTransforms)
			{
				OutPositions.Add(Transform.GetTranslation());
			}
			return ECollectionSpacePositionsResult::Success;
		}

		if (GroupName == FDataflowCurveSelection::CurveGroupName)
		{
			const FCollectionCurveGeometryFacade CurveFacade(InCollection);
			if (!CurveFacade.IsValid())
			{
				return ECollectionSpacePositionsResult::UnsupportedGroup;
			}
			// rest positions are already the final groom positions so we do not apply any geometry or bone transform here,
			// the groom nodes (spline skinning, guides LODs, groom terminal) all use them as-is
			const TArray<FVector3f>& PointPositions = CurveFacade.GetPointRestPositions();
			const TArray<int32>& CurvePointOffsets = CurveFacade.GetCurvePointOffsets();
			OutPositions.SetNumUninitialized(CurvePointOffsets.Num());
			ParallelFor(CurvePointOffsets.Num(), [&PointPositions, &CurvePointOffsets, &OutPositions, &bHasInvalidIndices](int32 CurveIndex)
				{
					const int32 PointStart = CurveIndex > 0 ? CurvePointOffsets[CurveIndex - 1] : 0;
					const int32 PointEnd = CurvePointOffsets[CurveIndex];
					FVector Centroid = FVector::ZeroVector;
					if (PointStart < 0 || PointEnd < PointStart || PointEnd > PointPositions.Num())
					{
						bHasInvalidIndices.store(true, std::memory_order_relaxed);
					}
					else
					{
						for (int32 PointIndex = PointStart; PointIndex < PointEnd; ++PointIndex)
						{
							Centroid += FVector(PointPositions[PointIndex]);
						}
						if (PointEnd > PointStart)
						{
							Centroid /= PointEnd - PointStart;
						}
					}
					OutPositions[CurveIndex] = Centroid;
				}, ParallelForFlags);
			return bHasInvalidIndices ? ECollectionSpacePositionsResult::InvalidIndices : ECollectionSpacePositionsResult::Success;
		}

		// Not FCollectionMeshFacade: its validity demands the full render schema,
		// and its collection space output is packed per geometry rather than indexed per vertex.
		const TManagedArray<FVector3f>* LocalVertices = InCollection.FindAttribute<FVector3f>(FGeometryCollection::VertexPositionAttribute, FGeometryCollection::VerticesGroup);
		if (!LocalVertices)
		{
			return ECollectionSpacePositionsResult::UnsupportedGroup;
		}

		const TManagedArray<int32>* BoneMap = InCollection.FindAttribute<int32>(FGeometryCollection::VertexBoneMapAttribute, FGeometryCollection::VerticesGroup);
		const FCollectionTransformFacade TransformFacade(InCollection);
		const TArray<FTransform> CollectionSpaceTransforms = (BoneMap && TransformFacade.IsValid()) ? TransformFacade.ComputeCollectionSpaceTransforms() : TArray<FTransform>();

		TArray<FVector> Vertices;
		Vertices.SetNumUninitialized(LocalVertices->Num());
		ParallelFor(LocalVertices->Num(), [LocalVertices, BoneMap, &CollectionSpaceTransforms, &Vertices, &bHasInvalidIndices](int32 VertexIndex)
			{
				Vertices[VertexIndex] = FVector((*LocalVertices)[VertexIndex]);
				if (!CollectionSpaceTransforms.IsEmpty())
				{
					const int32 TransformIndex = (*BoneMap)[VertexIndex];
					if (!CollectionSpaceTransforms.IsValidIndex(TransformIndex))
					{
						bHasInvalidIndices.store(true, std::memory_order_relaxed);
					}
					else
					{
						Vertices[VertexIndex] = CollectionSpaceTransforms[TransformIndex].TransformPosition(Vertices[VertexIndex]);
					}
				}
			}, ParallelForFlags);

		if (GroupName == FDataflowVertexSelection::VerticesGroupName)
		{
			OutPositions = MoveTemp(Vertices);
			return bHasInvalidIndices ? ECollectionSpacePositionsResult::InvalidIndices : ECollectionSpacePositionsResult::Success;
		}

		if (GroupName == FDataflowFaceSelection::FacesGroupName)
		{
			const TManagedArray<FIntVector>* FaceIndices = InCollection.FindAttribute<FIntVector>(FGeometryCollection::FaceIndicesAttribute, FGeometryCollection::FacesGroup);
			if (!FaceIndices)
			{
				return ECollectionSpacePositionsResult::UnsupportedGroup;
			}
			const TManagedArray<FIntVector>& Indices = *FaceIndices;
			OutPositions.SetNumUninitialized(Indices.Num());
			OutFaceCorners.SetNumUninitialized(Indices.Num());
			ParallelFor(Indices.Num(), [&Indices, &Vertices, &OutPositions, &OutFaceCorners, &bHasInvalidIndices](int32 FaceIndex)
				{
					const FIntVector& Face = Indices[FaceIndex];
					TStaticArray<FVector, 3>& Corners = OutFaceCorners[FaceIndex];
					if (!Vertices.IsValidIndex(Face.X) || !Vertices.IsValidIndex(Face.Y) || !Vertices.IsValidIndex(Face.Z))
					{
						bHasInvalidIndices.store(true, std::memory_order_relaxed);
						Corners = TStaticArray<FVector, 3>(InPlace, FVector::ZeroVector);
					}
					else
					{
						Corners[0] = Vertices[Face.X];
						Corners[1] = Vertices[Face.Y];
						Corners[2] = Vertices[Face.Z];
					}
					OutPositions[FaceIndex] = (Corners[0] + Corners[1] + Corners[2]) / 3.0;
				}, ParallelForFlags);
			return bHasInvalidIndices ? ECollectionSpacePositionsResult::InvalidIndices : ECollectionSpacePositionsResult::Success;
		}

		if (GroupName == FDataflowGeometrySelection::GeometryGroupName)
		{
			const TManagedArray<int32>* VertexStartAttribute = InCollection.FindAttribute<int32>(FGeometryCollection::VertexStartAttribute, FGeometryCollection::GeometryGroup);
			const TManagedArray<int32>* VertexCountAttribute = InCollection.FindAttribute<int32>(FGeometryCollection::VertexCountAttribute, FGeometryCollection::GeometryGroup);
			if (!VertexStartAttribute || !VertexCountAttribute)
			{
				return ECollectionSpacePositionsResult::UnsupportedGroup;
			}
			const TManagedArray<int32>& VertexStarts = *VertexStartAttribute;
			const TManagedArray<int32>& VertexCounts = *VertexCountAttribute;
			OutPositions.SetNumUninitialized(VertexStarts.Num());
			ParallelFor(VertexStarts.Num(), [&VertexStarts, &VertexCounts, &Vertices, &OutPositions, &bHasInvalidIndices](int32 GeometryIndex)
				{
					const int32 VertexStart = VertexStarts[GeometryIndex];
					const int32 VertexCount = VertexCounts[GeometryIndex];
					FVector Centroid = FVector::ZeroVector;
					if (VertexStart < 0 || VertexCount < 0 || VertexStart + VertexCount > Vertices.Num())
					{
						bHasInvalidIndices.store(true, std::memory_order_relaxed);
					}
					else
					{
						for (int32 VertexIndex = VertexStart; VertexIndex < VertexStart + VertexCount; ++VertexIndex)
						{
							Centroid += Vertices[VertexIndex];
						}
						if (VertexCount > 0)
						{
							Centroid /= VertexCount;
						}
					}
					OutPositions[GeometryIndex] = Centroid;
				}, ParallelForFlags);
			return bHasInvalidIndices ? ECollectionSpacePositionsResult::InvalidIndices : ECollectionSpacePositionsResult::Success;
		}

		return ECollectionSpacePositionsResult::UnsupportedGroup;
	}
}

void FSelectionSetDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA<DataType>(&IndicesOut))
	{
		TArray<int32> IntArray;
		TArray<FString> StrArray;
		Indices.ParseIntoArray(StrArray, *FString(" "));
		for (FString Elem : StrArray)
		{
			if (FCString::IsNumeric(*Elem))
			{
				IntArray.Add(FCString::Atoi(*Elem));
			}
		}

		Out->SetValue<DataType>(MoveTemp(IntArray), Context);
	}
}

// --------------------------------------------------------------------------------------------------------------------------------------

FMakeSelectionSetDataflowNode::FMakeSelectionSetDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&Selection);
	RegisterInputConnection(&Attribute);
	RegisterOutputConnection(&Collection, &Collection);
}

FDataflowNode::FAttributeKey FMakeSelectionSetDataflowNode::GetVertexAttributeToVisualize(UE::Dataflow::FContext& Context, const FName OutputName, const FName RenderGroup) const
{
	FName GroupName;
	if (const FDataflowInput* SelectionInput = FindInput(&Selection))
	{
		GroupName = FDataflowSelection::GetSelectionTypeFromCollection(*SelectionInput);
	}

	return FAttributeKey
	{
		.AttributeName = FName(GetValue(Context, &Attribute)),
		.GroupName = GroupName
	};
}

void FMakeSelectionSetDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Collection))
	{
		if (IsConnected(&Collection))
		{
			if (IsConnected(&Selection))
			{
				FManagedArrayCollection InCollection = GetValue(Context, &Collection);
				GeometryCollection::Facades::FSelectionFacade SelectionFacade(InCollection);

				FString InAttribute = GetValue(Context, &Attribute);

				const FDataflowInput* SelectionInput = FindInput(&Selection);
				if (SelectionInput)
				{
					const FDataflowSelection& InSelection = GetValue(Context, &Selection);

					if (SelectionInput->IsType<FDataflowTransformSelection>())
					{
						FDataflowTransformSelection NewSelection;
						NewSelection.Initialize(InSelection);

						SelectionFacade.AddSelectionToCollection(FDataflowTransformSelection::TransformGroupName, NewSelection.GetBitArray(), InAttribute, bStoreAsFloat);
					}
					else if (SelectionInput->IsType<FDataflowVertexSelection>())
					{
						FDataflowVertexSelection NewSelection;
						NewSelection.Initialize(InSelection);

						SelectionFacade.AddSelectionToCollection(FDataflowVertexSelection::VerticesGroupName, NewSelection.GetBitArray(), InAttribute, bStoreAsFloat);
					}
					else if (SelectionInput->IsType<FDataflowFaceSelection>())
					{
						FDataflowFaceSelection NewSelection;
						NewSelection.Initialize(InSelection);

						SelectionFacade.AddSelectionToCollection(FDataflowFaceSelection::FacesGroupName, NewSelection.GetBitArray(), InAttribute, bStoreAsFloat);
					}
					else if (SelectionInput->IsType<FDataflowGeometrySelection>())
					{
						FDataflowGeometrySelection NewSelection;
						NewSelection.Initialize(InSelection);

						SelectionFacade.AddSelectionToCollection(FDataflowGeometrySelection::GeometryGroupName, NewSelection.GetBitArray(), InAttribute, bStoreAsFloat);
					}
					else if (SelectionInput->IsType<FDataflowCurveSelection>())
					{
						FDataflowCurveSelection NewSelection;
						NewSelection.Initialize(InSelection);

						SelectionFacade.AddSelectionToCollection(FDataflowCurveSelection::CurveGroupName, NewSelection.GetBitArray(), InAttribute, bStoreAsFloat);
					}
					else if (SelectionInput->IsType<FDataflowPointsSelection>())
					{
						FDataflowPointsSelection NewSelection;
						NewSelection.Initialize(InSelection);

						SelectionFacade.AddSelectionToCollection(FDataflowPointsSelection::PointsGroupName, NewSelection.GetBitArray(), InAttribute, bStoreAsFloat);
					}
					else if (SelectionInput->IsType<FDataflowMaterialSelection>())
					{
						FDataflowMaterialSelection NewSelection;
						NewSelection.Initialize(InSelection);

						SelectionFacade.AddSelectionToCollection(FDataflowMaterialSelection::MaterialGroupName, NewSelection.GetBitArray(), InAttribute, bStoreAsFloat);
					}

					SetValue(Context, MoveTemp(InCollection), &Collection);
					return;
				}
			}

			SafeForwardInput(Context, &Collection, &Collection);
			return;
		}
		
		SetValue(Context, FManagedArrayCollection(), &Collection);
	}
}

// --------------------------------------------------------------------------------------------------------------------------------------

FGetSelectionSetDataflowNode::FGetSelectionSetDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&Attribute);
	RegisterOutputConnection(&Collection, &Collection);
	RegisterOutputConnection(&Selection);
}

FDataflowNode::FAttributeKey FGetSelectionSetDataflowNode::GetVertexAttributeToVisualize(UE::Dataflow::FContext& Context, const FName OutputName, const FName RenderGroup) const
{
	FName GroupName;
	if (const FDataflowOutput* SelectionOutput = FindOutput(&Selection))
	{
		GroupName = FDataflowSelection::GetSelectionTypeFromCollection(*SelectionOutput);
	}

	return FAttributeKey
	{
		.AttributeName = FName(GetValue(Context, &Attribute)),
		.GroupName = GroupName
	};
}

void FGetSelectionSetDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Selection))
	{
		if (IsConnected(&Collection))
		{
			FManagedArrayCollection InCollection = GetValue(Context, &Collection);
			GeometryCollection::Facades::FSelectionFacade SelectionFacade(InCollection);

			const FDataflowOutput* SelectionOutput = FindOutput(&Selection);

			FString InAttribute = GetValue(Context, &Attribute);

			FName GroupName;
			if (SelectionOutput)
			{
				using namespace GeometryCollection::Facades;

				GroupName = FDataflowSelection::GetSelectionTypeFromCollection(*SelectionOutput);

				TBitArray<> SelectionArray;
				FSelectionFacade::EErrorCode ErrorCode = SelectionFacade.GetSelectionFromCollection(GroupName, InAttribute, SelectionArray);

				if (ErrorCode == FSelectionFacade::EErrorCode::SelectionGroupCantBeFound)
				{
					SetError(Context, &Collection, TEXT("Collection doesn't contain selection(s)"));
				}
				else if (ErrorCode == FSelectionFacade::EErrorCode::AttributeCantBeFound)
				{
					SetError(Context, &Collection, TEXT("Collection doesn't have a selection with the specified attribute"));
				}

				FDataflowSelection OutSelection(GroupName);
				OutSelection.SetFromBitArray(MoveTemp(SelectionArray));

				SetValue(Context, MoveTemp(OutSelection), &Selection);

				return;
			}
		}

		SetValue(Context, FDataflowSelection(), &Selection);
	}
	else if (Out->IsA(&Collection))
	{
		SafeForwardInput(Context, &Collection, &Collection);
	}
}

// --------------------------------------------------------------------------------------------------------------------------------------

FDataflowCollectionMirrorSelectionNode::FDataflowCollectionMirrorSelectionNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	static const FName TypeDependencyGroup("Main");
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&Selection)
		.SetTypeDependencyGroup(TypeDependencyGroup);
	RegisterInputConnection(&MirrorPlane);
	RegisterInputConnection(&Tolerance);
	RegisterOutputConnection(&Collection, &Collection);
	RegisterOutputConnection(&Selection, &Selection)
		.SetTypeDependencyGroup(TypeDependencyGroup);
}

void FDataflowCollectionMirrorSelectionNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Collection))
	{
		SafeForwardInput(Context, &Collection, &Collection);
	}
	else if (Out->IsA(&Selection))
	{
		FDataflowSelection OutSelection = GetValue(Context, &Selection);

		if (OutSelection.AnySelected())
		{
			const FManagedArrayCollection& InCollection = GetValue(Context, &Collection);
			const FName GroupName = FDataflowSelection::GetSelectionTypeFromCollection(*FindInput(&Selection));

			// Editing the plane's properties bypasses the constructor that normalizes it.
			const FDataflowPlane& InMirrorPlane = GetValue(Context, &MirrorPlane);
			const FVector PlaneNormal = InMirrorPlane.GetNormal().GetSafeNormal();

			using UE::Dataflow::Private::ECollectionSpacePositionsResult;

			TArray<FVector> Positions;
			TArray<TStaticArray<FVector, 3>> FaceCorners;
			const ECollectionSpacePositionsResult PositionsResult = UE::Dataflow::Private::ComputeCollectionSpacePositions(InCollection, GroupName, bParallel, Positions, FaceCorners);
			if (PlaneNormal.IsZero())
			{
				Context.Error(LOCTEXT("MirrorSelectionZeroNormal", "Mirror plane normal is zero"), this, Out);
			}
			else if (PositionsResult == ECollectionSpacePositionsResult::UnsupportedGroup)
			{
				Context.Error(FText::Format(LOCTEXT("MirrorSelectionUnsupportedGroup", "Cannot compute positions for the [{0}] group of this collection"), FText::FromName(GroupName)), this, Out);
			}
			else if (PositionsResult == ECollectionSpacePositionsResult::InvalidIndices)
			{
				Context.Error(FText::Format(LOCTEXT("MirrorSelectionInvalidIndices", "Some [{0}] elements reference out of range vertices or points"), FText::FromName(GroupName)), this, Out);
			}
			else if (Positions.Num() != OutSelection.Num())
			{
				Context.Error(LOCTEXT("MirrorSelectionSizeMismatch", "Selection does not match the number of elements in the collection"), this, Out);
			}
			else
			{
				const double MatchTolerance = FMath::Max(static_cast<double>(GetValue(Context, &Tolerance)), 0.0);
				const double MatchToleranceSquared = MatchTolerance * MatchTolerance;
				// Grid queries need a positive radius and exclude their boundary,
				// so they reach slightly past the tolerance and acceptance applies it exactly.
				const double QueryRadius = MatchTolerance + UE_KINDA_SMALL_NUMBER;
				const FPlane Plane(InMirrorPlane.GetPoint(), PlaneNormal);

				UE::Geometry::TPointHashGrid3d<int32> PositionGrid(QueryRadius, INDEX_NONE);
				PositionGrid.Reserve(Positions.Num());
				for (int32 ElementIndex = 0; ElementIndex < Positions.Num(); ++ElementIndex)
				{
					PositionGrid.InsertPointUnsafe(ElementIndex, Positions[ElementIndex]);
				}

				// Matches land in their own slots because the selection's bit array tears under concurrent writes.
				const TArray<int32> SelectedIndices = OutSelection.AsArray();
				TArray<int32> MirroredIndices;
				MirroredIndices.SetNumUninitialized(SelectedIndices.Num());
				ParallelFor(SelectedIndices.Num(), [&SelectedIndices, &MirroredIndices, &Positions, &FaceCorners, &PositionGrid, QueryRadius, MatchToleranceSquared, &Plane](int32 SlotIndex)
					{
						const int32 SelectedIndex = SelectedIndices[SlotIndex];
						const FVector MirroredPosition = Positions[SelectedIndex].MirrorByPlane(Plane);

						const auto DistanceSquaredToMirrored = [&Positions, &MirroredPosition](const int32& ElementIndex)
							{
								return FVector::DistSquared(Positions[ElementIndex], MirroredPosition);
							};

						if (FaceCorners.IsEmpty())
						{
							const TPair<int32, double> Nearest = PositionGrid.FindNearestInRadius(MirroredPosition, QueryRadius, DistanceSquaredToMirrored);
							MirroredIndices[SlotIndex] = Nearest.Value <= MatchToleranceSquared ? Nearest.Key : INDEX_NONE;
							return;
						}

						// Corners matching within tolerance put the centroids within tolerance too,
						// so the centroid ball holds every candidate face.
						TStaticArray<FVector, 3> MirroredCorners = FaceCorners[SelectedIndex];
						for (FVector& Corner : MirroredCorners)
						{
							Corner = Corner.MirrorByPlane(Plane);
						}

						TArray<int32> CandidateFaces;
						PositionGrid.FindPointsInBall(MirroredPosition, QueryRadius, DistanceSquaredToMirrored, CandidateFaces);

						int32 BestFace = INDEX_NONE;
						double BestErrorSquared = MatchToleranceSquared;
						for (const int32 CandidateFace : CandidateFaces)
						{
							const double ErrorSquared = UE::Dataflow::Private::ComputeCornerMatchErrorSquared(MirroredCorners, FaceCorners[CandidateFace]);
							if (ErrorSquared <= BestErrorSquared)
							{
								BestFace = CandidateFace;
								BestErrorSquared = ErrorSquared;
							}
						}
						MirroredIndices[SlotIndex] = BestFace;
					}, bParallel ? EParallelForFlags::None : EParallelForFlags::ForceSingleThread);

				int32 NumUnmatched = 0;
				for (const int32 MirroredIndex : MirroredIndices)
				{
					if (MirroredIndex != INDEX_NONE)
					{
						OutSelection.SetSelected(MirroredIndex);
					}
					else
					{
						++NumUnmatched;
					}
				}

				if (NumUnmatched > 0)
				{
					Context.Warning(FText::Format(LOCTEXT("MirrorSelectionUnmatched", "{0} selected element(s) have no mirrored match within tolerance"), NumUnmatched), this, Out);
				}
			}
		}

		SetValue(Context, MoveTemp(OutSelection), &Selection);
	}
}

#undef LOCTEXT_NAMESPACE

