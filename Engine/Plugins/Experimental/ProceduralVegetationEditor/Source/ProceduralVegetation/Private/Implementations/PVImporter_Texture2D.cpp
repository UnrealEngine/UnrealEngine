// Copyright Epic Games, Inc. All Rights Reserved.

#include "Implementations/PVImporter_Texture2D.h"
#include "Helpers/PVImportHelpers.h"
#include "Utils/PVDynamicMeshVertexAttribute.h"

#include "IntVectorTypes.h"
#include "PCGSettings.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PVPlantTraversalHelper.h"

#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "Polygon2.h"

#include "Materials/MaterialInterface.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/GeometryCollectionUtility.h"
#include "SpatialAlgo/PCGMarchingSquares.h"
#include "CompGeom/Delaunay2.h"
#include "Selections/MeshConnectedComponents.h"

namespace Internal
{
	using FBooleanVertexAttribute = PV::DynamicMeshHelper::FBooleanVertexAttribute;
	using FFloatVertexAttribute = PV::DynamicMeshHelper::FFloatVertexAttribute; 
	using FIndex2i = UE::Geometry::FIndex2i;

	using FIndex3i = UE::Geometry::FIndex3i;
	using FVector2i = UE::Geometry::FVector2i;
	using FMeshConnectedComponents = UE::Geometry::FMeshConnectedComponents;
	using FDynamicMeshAABBTree3 = UE::Geometry::FDynamicMeshAABBTree3;
	using FDynamicMesh3 = UE::Geometry::FDynamicMesh3;
	using FDynamicMeshQueries3 = UE::Geometry::TMeshQueries<FDynamicMesh3>;
	using FPolygon2f = UE::Geometry::FPolygon2f;
	using FDelaunay2 = UE::Geometry::FDelaunay2;

	const static FName PixelsDebugGroupName = TEXT("PixelDebug");
	const static FName PixelPositionsAttributeName = TEXT("Position");
	const static FName PixelValueAttributeName = TEXT("Value");
	const static FName PerimeterCurveGroupName = TEXT("PerimeterCurves");
	const static FName PerimeterCurveAttributeName = TEXT("PerimeterCurve");
	const static FName InputRootPointsGroupName = TEXT("InputRootPoints");
	const static FName InputRootPointsAttributeName = TEXT("Point");
	const static FName LabelsGroupName = TEXT("Labels");
	const static FName LabelPositionAttributeName = TEXT("Position");
	const static FName LabelScaleAttributeName = TEXT("Scale");
	const static FName LabelTextAttributeName = TEXT("Text");

	const static PV::TDynamicMeshVertexAttributeDefinition<bool> PerimeterAttributeDefinition(TEXT("Perimeter"));
	
	static int32 GetPixelIndex(const FVector2i& PixelCoords, int32 ImageWidth)
	{
		return PixelCoords.X + PixelCoords.Y * ImageWidth;
	}

	static FVector2f PixelCoordToUV(const FVector2i& PixelCoord, const FVector2i& ImageSize)
	{
		const float U = ImageSize.X > 1 ? PixelCoord.X / static_cast<float>(ImageSize.X - 1) : 0;
		const float V = ImageSize.Y > 1 ? PixelCoord.Y / static_cast<float>(ImageSize.Y - 1) : 0;
		return FVector2f(U, V);
	}
	
	template<typename Vector3dType = float, typename Vector2dType = float>
	UE::Math::TVector<Vector3dType> ToVector3(const UE::Math::TVector2<Vector2dType>& Vec2D, float Scale)
	{
		return UE::Math::TVector<Vector3dType>(0, Vec2D.X * Scale, (1.0 - Vec2D.Y) * Scale);
	}

	static void AddLabelsToCollection(FManagedArrayCollection& InOutCollection, const TArray<TTuple<FVector3f, FString, float>>& Labels)
	{
		if (!InOutCollection.HasGroup(LabelsGroupName))
		{
			InOutCollection.AddGroup(LabelsGroupName);
		}

		if (!InOutCollection.HasAttribute(LabelTextAttributeName, LabelsGroupName))
		{
			InOutCollection.AddAttribute<FString>(LabelTextAttributeName, LabelsGroupName);
		}

		if (!InOutCollection.HasAttribute(LabelPositionAttributeName, LabelsGroupName))
		{
			InOutCollection.AddAttribute<FVector3f>(LabelPositionAttributeName, LabelsGroupName);
		}

		if (!InOutCollection.HasAttribute(LabelScaleAttributeName, LabelsGroupName))
		{
			InOutCollection.AddAttribute<float>(LabelScaleAttributeName, LabelsGroupName);
		}

		if (!ensure(InOutCollection.GetAttributeType(LabelTextAttributeName, LabelsGroupName) == FManagedArrayCollection::EArrayType::FStringType))
		{
			return;
		}

		if (!ensure(InOutCollection.GetAttributeType(LabelPositionAttributeName, LabelsGroupName) == FManagedArrayCollection::EArrayType::FVectorType))
		{
			return;
		}

		if (!ensure(InOutCollection.GetAttributeType(LabelScaleAttributeName, LabelsGroupName) == FManagedArrayCollection::EArrayType::FFloatType))
		{
			return;
		}

		const int32 StartIndex = InOutCollection.NumElements(LabelsGroupName);

		InOutCollection.AddElements(Labels.Num(), LabelsGroupName);

		TManagedArray<FString>& LabelTextAttribute = *InOutCollection.FindAttribute<FString>(LabelTextAttributeName, LabelsGroupName);
		TManagedArray<FVector3f>& LabelPositionAttribute = *InOutCollection.FindAttribute<FVector3f>(LabelPositionAttributeName, LabelsGroupName);
		TManagedArray<float>& LabelScaleAttribute = *InOutCollection.FindAttribute<float>(LabelScaleAttributeName, LabelsGroupName);

		for (int32 i = 0; i < Labels.Num(); ++i)
		{
			LabelPositionAttribute[StartIndex + i] = Labels[i].Get<FVector3f>();
			LabelTextAttribute[StartIndex + i] = Labels[i].Get<FString>();
			LabelScaleAttribute[StartIndex + i] = Labels[i].Get<float>();
		}
	}

	static void AddPlantSettingsToCollection(FManagedArrayCollection& InOutCollection, const TArray<FPVImportTexture2DPlantSettings>& InPlantSettings, float Scale, const FVector& Offset = FVector::ZeroVector)
	{
		InOutCollection.AddGroup(InputRootPointsGroupName);
		InOutCollection.AddElements(InPlantSettings.Num(), InputRootPointsGroupName);
		
		TArray<TTuple<FVector3f, FString, float>> Labels;
		Labels.Reserve(InPlantSettings.Num());

		auto& InputRootPointAttribute = InOutCollection.AddAttribute<FVector3f>(InputRootPointsAttributeName, InputRootPointsGroupName);
		for (int32 i = 0; i < InPlantSettings.Num(); ++i)
		{
			const FVector3f PointPosition = ToVector3(InPlantSettings[i].RootPosition, Scale) + FVector3f(Offset);
			InputRootPointAttribute[i] = PointPosition;
			Labels.Emplace(PointPosition, FString::Printf(TEXT("%d"), i), 1.f);
		}

		AddLabelsToCollection(InOutCollection, Labels);
	}
	
	static void AddDebugPixelValuesToCollection(FManagedArrayCollection& InOutCollection, const TArray<bool>& ImageData, const FVector2i& ImageSize, float Scale)
	{
		check(ImageData.Num() == ImageSize.X * ImageSize.Y);
		
		InOutCollection.AddGroup(PixelsDebugGroupName);
		InOutCollection.AddElements(ImageData.Num(), PixelsDebugGroupName);
		auto& PixelPositionsAttribute = InOutCollection.AddAttribute<FVector3f>(PixelPositionsAttributeName, PixelsDebugGroupName);
		auto& PixelValueAttribute = InOutCollection.AddAttribute<bool>(PixelValueAttributeName, PixelsDebugGroupName);

		for (int32 x = 0; x < ImageSize.X; x++)
		{
			for (int32 y = 0; y < ImageSize.Y; y++)
			{
				const FVector2i PixelCoords = FVector2i(x, y);
				const FVector2f UV = PixelCoordToUV(PixelCoords, ImageSize);
				
				const int32 PixelIndex = GetPixelIndex(PixelCoords, ImageSize.X);
				PixelPositionsAttribute[PixelIndex] = ToVector3(UV, Scale);
				PixelValueAttribute[PixelIndex] = ImageData[PixelIndex];
			}
		}
	}

	static void AddPerimeterCurvesToCollection(
		FManagedArrayCollection& InOutCollection, 
		const TArray<FPolygon2f>& InPerimeterCurves,
		float Scale, 
		const FVector& Offset = FVector::ZeroVector
	)
	{
		InOutCollection.AddGroup(PerimeterCurveGroupName);
		InOutCollection.AddElements(InPerimeterCurves.Num(), PerimeterCurveGroupName);
    	
		auto& PerimeterCurveAttribute = InOutCollection.AddAttribute<TArray<FVector3f>>(PerimeterCurveAttributeName, PerimeterCurveGroupName);
		for (int32 i = 0; i < InPerimeterCurves.Num(); i++)
		{
			const TArray<FVector2f>& Curve = InPerimeterCurves[i].GetVertices();
			for (const FVector2f& CurvePos : Curve)
			{
				PerimeterCurveAttribute[i].Add(ToVector3(CurvePos, Scale) + FVector3f(Offset));
			}
		}
	}

	static void AddDynamicMeshVerticesToCollection(
		FManagedArrayCollection& InOutCollection, 
		const FName GroupName,
		const FName AttributeName,
		const UE::Geometry::FDynamicMesh3& DynamicMesh, 
		const FBooleanVertexAttribute& Filter,
		const FVector& Offset
	)
	{
		const TArray<int32> VertexIndices = Filter.FindAllNonZero();
		
		InOutCollection.AddGroup(GroupName);
		InOutCollection.AddElements(VertexIndices.Num(), GroupName);

		auto& Attribute = InOutCollection.AddAttribute<FVector3f>(AttributeName, GroupName);
		for (int32 i = 0; i < VertexIndices.Num(); ++i)
		{
			Attribute[i] = FVector3f(DynamicMesh.GetVertex(VertexIndices[i]) + Offset);
		}
	}

	static void AddTextureQuadToCollection(
		FManagedArrayCollection& InOutCollection,
		UTexture2D& Texture2D,
		const UMaterialInterface* TextureVisualizationMaterial,
		float Scale,
		const FVector& Offset = FVector::ZeroVector
	)
	{
		const TArray<FVector> Points = {
			FVector(0, 0, 1),
			FVector(0, 1, 1),
			FVector(0, 1, 0),
			FVector(0, 0, 0)
		};
		const TArray<FVector3f> Normals = {
			FVector3f(-1, 0, 0),
			FVector3f(-1, 0, 0),
			FVector3f(-1, 0, 0),
			FVector3f(-1, 0, 0)
		};
		const TArray<UE::Geometry::FVector3i> Triangles = {
			{ 0, 1, 2 },
			{ 2, 3, 0 }
		};
		const TArray<FVector2f> UVs = {
			FVector2f(0, 0),
			FVector2f(1, 0),
			FVector2f(1, 1),
			FVector2f(0, 1),
		};
		const TSharedPtr<FGeometryCollection> MeshGeomCollection = GeometryCollection::MakeMeshElement(
			Points,
			Normals,
			Triangles,
			UVs,
			FTransform(FRotator::ZeroRotator, Offset, FVector(Scale)),
			FTransform::Identity,
			1
		);

		const static FName MaterialPathAttributeName("MaterialPath");
		auto& MaterialArray = MeshGeomCollection->AddAttribute<FString>(MaterialPathAttributeName, FGeometryCollection::MaterialGroup);
		MaterialArray[0] = TextureVisualizationMaterial ? TextureVisualizationMaterial->GetPathName() : TEXT("None");

		MeshGeomCollection->CopyTo(&InOutCollection);
	}

	static void ArrangePlantsInGrid(
		FManagedArrayCollection& InCollection, 
		const TArray<int32>& PlantNumberToPlantIndices,
		const FVector& InOffset = FVector::ZeroVector
	)
	{
		using namespace PV::PlantTraversalHelper;

		TArray<TTuple<FVector3f, FString, float>> Labels;
		Labels.Reserve(PlantNumberToPlantIndices.Num());

		struct FPlantOffsetInfo
		{
			int32 PlantNumber;
			FBox3f Bounds;
		};
		TArray<FPlantOffsetInfo> PlantsOffsetInfo;

		PV::FPointPositionAttributeView PointPositionAttribute = PV::FPointPositionAttribute::FindAttribute(InCollection);
		if (!ensure(PointPositionAttribute.IsValid()))
		{
			return;
		}

		ForEachPlant(InCollection, [&](int32 PlantNumber)
		{
			FPlantOffsetInfo& PlantOffsetInfo = PlantsOffsetInfo.AddDefaulted_GetRef();
			PlantOffsetInfo.PlantNumber = PlantNumber;

			ForEachPlantPoint(InCollection, PlantNumber, [&](int32 BranchIndex, int32 PointIndex)
			{
				PlantOffsetInfo.Bounds += PointPositionAttribute[PointIndex];
				return EForEachResult::Continue;
			});
			return EForEachResult::Continue;
		});

		FVector3f Offset = FVector3f(InOffset);
		for (int32 i = 0; i < PlantsOffsetInfo.Num(); ++i)
		{
			Offset.Y -= PlantsOffsetInfo[i].Bounds.Max.Y + 10.f;

			ForEachPlantPoint(InCollection, PlantsOffsetInfo[i].PlantNumber, [&](int32 BranchIndex, int32 PointIndex)
			{
				FVector3f& PointPosition = PointPositionAttribute[PointIndex];
				PointPosition += Offset;
				return EForEachResult::Continue;
			});

			const int32 PlantIndex = PlantNumberToPlantIndices.IsValidIndex(PlantsOffsetInfo[i].PlantNumber)
				? PlantNumberToPlantIndices[PlantsOffsetInfo[i].PlantNumber]
				: INDEX_NONE;

			Labels.Emplace(Offset + FVector3f(0, 0, -10.f), FString::Printf(TEXT("%d"), PlantIndex), 1.0);

			Offset.Y += PlantsOffsetInfo[i].Bounds.Min.Y;
		}

		AddLabelsToCollection(InCollection, Labels);
	}

	static bool SampleImage(UTexture2D& InTexture2D, FVector2i& InOutSampleSize, TArray<bool>& OutBlackAndWhiteImageData, bool bInvertImage, float WhiteLevel)
	{
#if WITH_EDITOR
		FTextureSource& InTextureSource = InTexture2D.Source;
		if (!InTextureSource.IsValid())
		{
			return false;
		}

		// FTextureSource::FMipLock is only available in editor. For the time being this functionality is not needed outside the editor despite this module being a 
		// runtime module, so we exclude this in non-editor builds.

		const FTextureSource::FMipLock LockedMip0(FTextureSource::ELockState::ReadOnly, &InTextureSource, 0);
		check(LockedMip0.IsValid());

		const int32 ImageWith =  LockedMip0.Image.GetWidth();
		const int32 ImageHeight = LockedMip0.Image.GetHeight();
		InOutSampleSize.X = FMath::Min(InOutSampleSize.X, ImageWith);
		InOutSampleSize.Y  = FMath::Min(InOutSampleSize.Y, ImageHeight);

		OutBlackAndWhiteImageData.SetNum(InOutSampleSize.X * InOutSampleSize.Y);
		for (int32 x = 0; x < InOutSampleSize.X; x++)
		{
			for (int32 y = 0; y < InOutSampleSize.Y; y++)
			{
				const FVector2i PixelCoords = FVector2i(x, y);
				const FVector2f UV = PixelCoordToUV(PixelCoords, InOutSampleSize);

				const int32 SamplePosX = FMath::RoundToInt(UV.X * (ImageWith - 1));
				const int32 SamplePosY = FMath::RoundToInt(UV.Y * (ImageHeight - 1));
				check(SamplePosX >= 0 && SamplePosX < ImageWith);
				check(SamplePosY >= 0 && SamplePosY < ImageHeight);
				
				const FLinearColor PixelColor = LockedMip0.Image.GetOnePixelLinear(SamplePosX, SamplePosY);
				const int32 PixelIndex = GetPixelIndex(PixelCoords, InOutSampleSize.X);
				const float Alpha = bInvertImage ? 1.0 - PixelColor.R : PixelColor.R;
				OutBlackAndWhiteImageData[PixelIndex] = Alpha > WhiteLevel;
			}
		}

		return true;
#else
		return false;
#endif
	}
	
	static void TraceImage(const TArray<bool>& ImageData, const FVector2i& ImageSize, TArray<FPolygon2f>& OutCurves)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(TraceImage);
		
		const auto ValueQuery = [&](int32 X, int32 Y)->double 
		{ 
			return ImageData[GetPixelIndex(FVector2i(X, Y), ImageSize.X)]; 
		};
		const TArray<PCGSpatialAlgo::FPCGMarchingSquareResult> Results = PCGSpatialAlgo::MarchingSquares(
			ImageSize.X, 
			ImageSize.Y,
			1, 
			ValueQuery, 
			false
		);
		
		TArray<FVector2f> PerimeterCurve;
		OutCurves.Reserve(Results.Num());
		for (const PCGSpatialAlgo::FPCGMarchingSquareResult& Result : Results)
		{
			if (!Result.bClosed)
			{
				continue;
			}
			
			PerimeterCurve.Reset(Result.LinkedGridCoordinates.Num());
			for (const FVector2D& Coordinate : Result.LinkedGridCoordinates)
			{
				PerimeterCurve.Add(FVector2f(Coordinate.X / (ImageSize.X - 1), Coordinate.Y / (ImageSize.Y - 1)));
			}
			OutCurves.Emplace(MoveTemp(PerimeterCurve));
		}
	}
	
	static void RemoveSmallCurves(TArray<FPolygon2f>& InOutPerimeterCurves, float Threshold)
	{
		const float ThresholdSqr = Threshold * Threshold;
		for (int32 i = InOutPerimeterCurves.Num() - 1; i >= 0; i--)
		{
			const TArray<FVector2f>& Curve = InOutPerimeterCurves[i].GetVertices();
			FVector2f Min = FVector2f(MAX_flt);
			FVector2f Max = FVector2f(-MAX_flt);
			
			for (const FVector2f& Point : Curve)
			{
				Min.X = FMath::Min(Min.X, Point.X);
				Min.Y = FMath::Min(Min.Y, Point.Y);
				Max.X = FMath::Max(Max.X, Point.X);
				Max.Y = FMath::Max(Max.Y, Point.Y);
			}
			
			const float Area = (Max.X - Min.X) * (Max.Y - Min.Y); 
			const float AreaSqr = Area * Area;
			if (AreaSqr < ThresholdSqr)
			{
				InOutPerimeterCurves.RemoveAtSwap(i);
			}
		}
	}
	
	static void SmoothCurves(TArray<FPolygon2f>& InOutPerimeterCurves, int32 SmoothingIterations)
	{
		while (SmoothingIterations != 0)
		{
			for (FPolygon2f& PerimeterCurve : InOutPerimeterCurves)
			{
				const TArray<FVector2f>& Vertices = PerimeterCurve.GetVertices();

				TArray<FVector2f> SmoothedCurve;
				SmoothedCurve.SetNum(Vertices.Num());
			
				for (int32 i = 0; i < Vertices.Num(); i++)
				{
					const FVector2f& Pos1 = i == 0 ? Vertices.Last() : Vertices[i - 1];
					const FVector2f& Pos2 = Vertices[i];
					const FVector2f& Pos3 = i == Vertices.Num() - 1 ? Vertices[0] : Vertices[i + 1];
				
					const FVector2f AvgPos = (Pos1 + Pos2 + Pos3) / 3; 
					SmoothedCurve[i] = AvgPos;
				}
			
				PerimeterCurve = FPolygon2f(MoveTemp(SmoothedCurve));
			}
			
			SmoothingIterations -= 1;
		}
	}
	
	static void SimplifyCurves(TArray<FPolygon2f>& InOutPerimeterCurves, float SimplificationAmount)
	{
		for (FPolygon2f& PerimeterCurve : InOutPerimeterCurves)
		{
			const float LineDeviationTolerance = SimplificationAmount * 0.001;
			const float ClusterTolerance = LineDeviationTolerance * 0.001;
			PerimeterCurve.Simplify(ClusterTolerance, LineDeviationTolerance);
		}
	}
	
	static void TriangulateCurvesAndSplitEdges(const TArray<FPolygon2f>& InPerimeterCurves, UE::Geometry::FDynamicMesh3& OutMesh, float Scale)
	{
		/*
		* This function convertes the perimeter curves into a DynamicMesh and adds a vertex at the center of each edge spanning two perimeter points.
		* 
		* It does this by first triangulating the curve using FDelaunay2, it then looks at each edge and if said edge has two perimeter points, it inserts a new vertex
		* at the center of the edge. It does this for all edges and then re-triangulates the entire mesh with this new vertex set.
		* 
		* The end result will look something like the following diagram:
		*      *      
		*     / \           /|\
		*    /   \         / | \
		*   /     \       /__|__\
		*   *     *       |\ | /|
		*   |     |  -->  | \|/ |
		*   *     *       |--|--|
		*   |     |       | /|\ |
		*   *     *       |/ | \|
		*/

		PerimeterAttributeDefinition.AttachAttribute(OutMesh);

		for (int32 CurveIndex = 0; CurveIndex < InPerimeterCurves.Num(); CurveIndex++)
		{
			const FPolygon2f& PerimeterCurve = InPerimeterCurves[CurveIndex];
			const TArray<FVector2f>& CurveVertices = PerimeterCurve.GetVertices();

			const TArray<FIndex2i> OriginalCurveEdges = Invoke([&]() 
			{
				TArray<FIndex2i> Edges;
				Edges.Reserve(CurveVertices.Num());

				for (int32 Last = CurveVertices.Num() - 1, Idx = 0; Idx < CurveVertices.Num(); Last = Idx++)
				{
					Edges.Emplace(Last, Idx);
				}

				return Edges;
			});
			
			FDelaunay2 Delaunay;
			Delaunay.Triangulate(CurveVertices, OriginalCurveEdges);
			
			bool bTriangulateSucess = Delaunay.GetResult() == UE::Geometry::FDelaunay2::EResult::MissingEdges
				|| Delaunay.GetResult() == UE::Geometry::FDelaunay2::EResult::Success;

			if (!bTriangulateSucess)
			{
				continue;
			}

			const FDelaunay2::EFillMode FillMode = PerimeterCurve.IsClockwise() 
				? FDelaunay2::EFillMode::NegativeWinding 
				: FDelaunay2::EFillMode::PositiveWinding;
			
			TArray<FIndex3i> OriginalCurveTriangles;
			Delaunay.GetFilledTrianglesGeneralizedWinding(OriginalCurveTriangles, CurveVertices, OriginalCurveEdges, FillMode);

			TArray<FVector2f> SubdividedMeshPoints;
			SubdividedMeshPoints.Reserve(CurveVertices.Num() + OriginalCurveTriangles.Num());
			SubdividedMeshPoints.Append(CurveVertices);
			
			TArray<FIndex2i> SubdividedMeshEdges;
			SubdividedMeshEdges.Reserve(OriginalCurveTriangles.Num() * 4);
			SubdividedMeshEdges.Append(OriginalCurveEdges);
			
			TSet<FIndex2i> CheckedEdges;
			CheckedEdges.Reserve(OriginalCurveTriangles.Num() * 3);
			CheckedEdges.Append(OriginalCurveEdges);
			
			for (const FIndex3i& Triangle : OriginalCurveTriangles)
			{
				for (int32 i = 0; i < 3; i++)
				{
					FIndex2i EdgeIndex(Triangle[i], Triangle[(i + 1) % 3]);
					EdgeIndex.Sort();
					
					bool bAlreadyAdded = false;
					CheckedEdges.Add(EdgeIndex, &bAlreadyAdded);
					if (!bAlreadyAdded)
					{
						const int32 PointIndex1 = EdgeIndex[0];
						const int32 PointIndex2 = EdgeIndex[1];
						const FVector2f& Pos1 = CurveVertices[PointIndex1];
						const FVector2f& Pos2 = CurveVertices[PointIndex2];
						const int32 NewPointIndex = SubdividedMeshPoints.Add((Pos1 + Pos2) / 2);
						
						const FIndex2i NewEdge1(PointIndex1, NewPointIndex);
						const FIndex2i NewEdge2(PointIndex2, NewPointIndex);
						
						SubdividedMeshEdges.Add(NewEdge1);
						SubdividedMeshEdges.Add(NewEdge2);
					}
				}
			}
			
			Delaunay.Triangulate(SubdividedMeshPoints, SubdividedMeshEdges);

			bTriangulateSucess = Delaunay.GetResult() == UE::Geometry::FDelaunay2::EResult::MissingEdges
				|| Delaunay.GetResult() == UE::Geometry::FDelaunay2::EResult::Success;

			if (!bTriangulateSucess)
			{
				continue;
			}
			
			UE::Geometry::FDynamicMesh3 NewDynamicMesh;
			PerimeterAttributeDefinition.AttachAttribute(NewDynamicMesh);
			auto& PerimeterAttribute = PerimeterAttributeDefinition.GetAttributeChecked(NewDynamicMesh);
			
			const TArray<FVector2f>& Vertices = SubdividedMeshPoints;
			TArray<FIndex3i> Triangles;
			Delaunay.GetFilledTrianglesGeneralizedWinding(Triangles, Vertices, OriginalCurveEdges, FillMode);
			
			for (int32 i = 0; i < Vertices.Num(); ++i)
			{
				const FVector2f& Vertex = Vertices[i];
				UE::Geometry::FVertexInfo VertexInfo(
					ToVector3<double, float>(Vertex, Scale),
					FVector3f(-1, 0, 0)
				);
				
				const int32 VertexID = NewDynamicMesh.AppendVertex(VertexInfo);
				PerimeterAttribute.SetValue(VertexID, i < CurveVertices.Num());
			}
			
			for (const FIndex3i& Triangle : Triangles)
			{
				NewDynamicMesh.AppendTriangle(Triangle);
			}
			
			OutMesh.AppendWithOffsets(NewDynamicMesh);
		}
	}

	static void ComputeVertexScale2D(
		const UE::Geometry::FDynamicMesh3& DynamicMesh,
		const FBooleanVertexAttribute& PerimeterAttribute,
		FFloatVertexAttribute& VertexScaleAttribute
	)
	{
		/*
		* This function computes the vertex scale for each vertex in the mesh by finding the nearest point on the perimeter curve.
		*/

		const auto FindDistToPerimeter = [&](const FVector3d& Point, const TArray<int32>& PerimeterVertices)
		{
			// TODO: This algorithm is N^2, we can probably reduce that by using FSparseDynamicOctree3

			double ClosestDistSqr = MAX_flt;

			for (int32 i = 0; i < PerimeterVertices.Num(); ++i)
			{
				const int32 PointIndex0 = PerimeterVertices[i];
				const int32 PointIndex1 = PerimeterVertices[FMath::WrapExclusive(i + 1, 0, PerimeterVertices.Num())];

				const FVector3d& VertexLocation1 = DynamicMesh.GetVertex(PointIndex0);
				const FVector3d& VertexLocation2 = DynamicMesh.GetVertex(PointIndex1);

				const FVector3d ClosestPointOnLine = FMath::ClosestPointOnSegment(Point, VertexLocation1, VertexLocation2);
				const double DistToLineSqr = (Point - ClosestPointOnLine).SizeSquared();
				if (DistToLineSqr < ClosestDistSqr)
				{
					ClosestDistSqr = DistToLineSqr;
				}
			}

			return ClosestDistSqr > 0 ? FMath::Sqrt(ClosestDistSqr) : 0;
		};

		UE::Geometry::FMeshConnectedComponents ConnectedComponents(&DynamicMesh);
		ConnectedComponents.FindConnectedVertices();

		for (const auto& Component : ConnectedComponents)
		{
			TArray<int32> PerimeterVertices = PerimeterAttribute.FindAllNonZero(Component.Indices);
			PerimeterVertices.Sort(); // This assumes perimeter vertices are ordered sequentially, which is currently the case.

			for (int32 VertexID : Component.Indices)
			{
				if (!PerimeterAttribute.GetValue(VertexID))
				{
					const float VertexScale = FindDistToPerimeter(DynamicMesh.GetVertex(VertexID), PerimeterVertices);
					VertexScaleAttribute.SetValue(VertexID, VertexScale);
				}
			}
		}
	}

	static void FindEndPoints2D(
		const UE::Geometry::FDynamicMesh3& DynamicMesh,
		float MaxTipAngleSearchDist,
		float TipAngleThresholdDeg,
		FBooleanVertexAttribute& EndPointAttribute,
		const FBooleanVertexAttribute& PerimeterAttribute
	)
	{
		/*
		* This function finds the end points (or "tips") on a 2D mesh by walking the perimeter vertices and checking the angle between itself and its nearest 
		* two neighbours on the perimeter. To allow for curved (or flat-tipped) end points to be detected, the function takes a second pass where it walks outwards along the
		* perimited (limited by MaxTipAngleSearchDist), and checks the angle of the current vertex towards the subsequent neighbours. (see diagram a for example if flat-tipped end point)
		* 
		*     a: ___     b:
		*       /   \      /\
		*       |   |     |  |
		*       |   |     |  |
		*/

		using namespace PV::DynamicMeshHelper;

		const static auto ComputeAngleDeg = [](
			const UE::Geometry::FDynamicMesh3& Mesh,
			const TArray<int32>& PerimeterVertices, 
			int32 PerimeterIndex, 
			int32 LeftPerimeterIndex, 
			int32 RightPerimeterIndex)->float
		{
			check(PerimeterVertices.IsValidIndex(PerimeterIndex));
			check(Mesh.IsVertex(PerimeterVertices[PerimeterIndex]));

			LeftPerimeterIndex = FMath::WrapExclusive(LeftPerimeterIndex, 0, PerimeterVertices.Num());
			RightPerimeterIndex = FMath::WrapExclusive(RightPerimeterIndex, 0, PerimeterVertices.Num());

			const int32 VertexIndex = PerimeterVertices[PerimeterIndex];
			const int32 NeighbourVertexIndex1 = PerimeterVertices[LeftPerimeterIndex];
			const int32 NeighbourVertexIndex2 = PerimeterVertices[RightPerimeterIndex];

			const FVector3d& PointPos = Mesh.GetVertex(VertexIndex);
			const FVector3d& PerimeterNeighbour1Pos = Mesh.GetVertex(NeighbourVertexIndex1);
			const FVector3d& PerimeterNeighbour2Pos = Mesh.GetVertex(NeighbourVertexIndex2);

			const FVector3d Normal1 = (PointPos - PerimeterNeighbour1Pos).GetSafeNormal();
			const FVector3d Normal2 = (PointPos - PerimeterNeighbour2Pos).GetSafeNormal();

			const double ClampedDot = FMath::Clamp(FVector3d::DotProduct(Normal1, Normal2), -1.0, 1.0); // Clamp to ensure range does not exceed [-1, 1] due to floating point imprecision
			const double AngleRadians = FMath::Acos(ClampedDot);
			return 180.f - FMath::RadiansToDegrees(AngleRadians);
		};

		UE::Geometry::FMeshConnectedComponents ConnectedComponents(&DynamicMesh);
		ConnectedComponents.FindConnectedVertices();

		for (const auto& Component : ConnectedComponents)
		{
			const TArray<int32> PerimeterVertices = PerimeterAttribute.FindAllNonZero(Component.Indices);
			 	
			TArray<int32> ExcludedPerimeterVertices;
			ExcludedPerimeterVertices.Reserve(PerimeterVertices.Num());
			 	
			TArray<float> PerimeterAngles;
			PerimeterAngles.SetNumZeroed(PerimeterVertices.Num());
			 	
			for (int32 PerimeterIndex = 0; PerimeterIndex < PerimeterVertices.Num(); ++PerimeterIndex)
			{
				const int32 PointIndex = PerimeterVertices[PerimeterIndex];
			 	check(DynamicMesh.IsVertex(PointIndex));
			 		
			 	int32 NumInternalNeighbours = 0;
				const TArray<int32> PointNeighbours = PV::DynamicMeshHelper::GetVertexNeighbours(DynamicMesh, PointIndex);
			 	for (int32 NeighbourIndex : PointNeighbours)
			 	{
			 		if (!PerimeterAttribute.GetValue(NeighbourIndex))
			 		{
			 			NumInternalNeighbours += 1;
			 		}
			 	}
			 	
				// TODO: Since we do not know whether the tip is pointing inwards or outwards, we use the fact that most outward pointing tips only have one
				// internal connection (e.g. a connection to a vertec which is not a perimeter vertex). This is however not a very reliable method of
				// determining the direction of the tip. A better alternative would be to calculate the normal for each vertex in the perimeter curve
				// and use said normal to determine whether the tip is pointing outwads.
			 	if (NumInternalNeighbours == 1)
			 	{
			 		const double TipAngle = ComputeAngleDeg(DynamicMesh, PerimeterVertices, PerimeterIndex, PerimeterIndex - 1, PerimeterIndex + 1);
			 		if (TipAngle >= TipAngleThresholdDeg)
			 		{
						EndPointAttribute.SetValue(PointIndex, true);
						PerimeterAngles[PerimeterIndex] = TipAngle;
			 		}
			 		else 
			 		{
						ExcludedPerimeterVertices.Add(PerimeterIndex);
			 		}
			 	}
			}
			 	
			const float MaxTipAngleSearchDistSqr = MaxTipAngleSearchDist * MaxTipAngleSearchDist;
			for (int32 PerimeterIndex : ExcludedPerimeterVertices)
			{
				const int32 PointIndex = PerimeterVertices[PerimeterIndex];

			 	float LeftDistSqr = 0.f;
			 	float RightDistSqr = 0.f;
			 		
			 	int32 LeftPerimeterIndex = PerimeterIndex;
			 	int32 RightPerimeterIndex = PerimeterIndex;
			 		
			 	while (LeftDistSqr < MaxTipAngleSearchDistSqr || RightDistSqr < MaxTipAngleSearchDistSqr)
			 	{
			 		if (LeftDistSqr < MaxTipAngleSearchDistSqr)
			 		{
						LeftPerimeterIndex = FMath::WrapExclusive(LeftPerimeterIndex - 1, 0, PerimeterVertices.Num());
			 				
			 			if (LeftPerimeterIndex == PerimeterIndex)
			 			{
			 				break;
			 			}
			 			
						const int32 LeftVertexIndex = PerimeterVertices[LeftPerimeterIndex];

			 			if (EndPointAttribute.GetValue(LeftVertexIndex))
			 			{
			 				LeftDistSqr = MaxTipAngleSearchDistSqr;
			 			}
			 			else
			 			{
			 				LeftDistSqr = (DynamicMesh.GetVertex(PointIndex) - DynamicMesh.GetVertex(LeftVertexIndex)).SizeSquared();
			 			}
			 		}
			 			
			 		if (RightDistSqr < MaxTipAngleSearchDistSqr)
			 		{
						RightPerimeterIndex = FMath::WrapExclusive(RightPerimeterIndex + 1, 0, PerimeterVertices.Num());
			 			
			 			if (RightPerimeterIndex == PerimeterIndex)
			 			{
			 				break;
			 			}

						const int32 RightPointIndex = PerimeterVertices[RightPerimeterIndex];
			 				
			 			if (EndPointAttribute.GetValue(RightPointIndex))
			 			{
			 				RightDistSqr = MaxTipAngleSearchDistSqr;
			 			}
			 			else
			 			{
							RightDistSqr = (DynamicMesh.GetVertex(PointIndex) - DynamicMesh.GetVertex(RightPointIndex)).SizeSquared();
			 			}
			 		}
			 			
			 		const float TipAngle = ComputeAngleDeg(DynamicMesh, PerimeterVertices, PerimeterIndex, LeftPerimeterIndex, RightPerimeterIndex);
			 		if (TipAngle >= TipAngleThresholdDeg)
			 		{
						EndPointAttribute.SetValue(PointIndex, true);
						PerimeterAngles[PerimeterIndex] = TipAngle;
			 			break;
			 		}
			 	}
			}
			 	
			// When we have 2 neighbouring end points (e.g. when the tip is a plane with 2 45* corners that can both be considered end points),
			// then select the one with the steepest angle
			for (int32 PerimeterIndex = 0; PerimeterIndex < PerimeterVertices.Num(); ++PerimeterIndex)
			{
				const int32 PointIndex = PerimeterVertices[PerimeterIndex];
				if (!EndPointAttribute.GetValue(PointIndex))
				{
					continue;
				}

			 	const int32 NextPerimeterIndex = FMath::WrapExclusive(PerimeterIndex + 1, 0, PerimeterVertices.Num());
				const int32 NextPointIndex = PerimeterVertices[NextPerimeterIndex];

			 	if (EndPointAttribute.GetValue(NextPointIndex))
			 	{
			 		const int32 EndPointToRemove = PerimeterAngles[NextPerimeterIndex] >= PerimeterAngles[PerimeterIndex] ? PointIndex : NextPointIndex;
					EndPointAttribute.SetValue(EndPointToRemove, false);
			 	}
			}
		}
	}

	struct FPlantMesh
	{
		FMeshConnectedComponents::FComponent MeshComponent;
		int32 RootVertexIndex = INDEX_NONE;
	};

	static void MapPlantSettingsToMeshComponents(
		const UE::Geometry::FDynamicMesh3& DynamicMesh,
		float Scale,
		const TArray<FPVImportTexture2DPlantSettings>& InputPlantSettings,
		TArray<FPlantMesh>& OutPlantMapping
	)
	{
		using namespace PV::DynamicMeshHelper;

		/*
		* 1. Compute the distance to the closest mesh component for each InputPlantSettings
		* 2. For each mesh component, select the closest InputPlantSettings
		* 3. Determine which vertex to use as root point
		*/

		FMeshConnectedComponents Components(&DynamicMesh);
		Components.FindConnectedTriangles();

		TArray<FDynamicMeshAABBTree3> AABBTrees;
		AABBTrees.Reserve(Components.Components.Num());

		for (const auto& Component : Components)
		{
			FDynamicMeshAABBTree3 DynamicMeshAABBTree(&DynamicMesh, false);
			DynamicMeshAABBTree.Build(Component.Indices);

			AABBTrees.Add(MoveTemp(DynamicMeshAABBTree));
		}

		struct FClosestTriangle
		{
			int32 ComponentIndex = INDEX_NONE;
			double DistSqr = TNumericLimits<double>::Max();
			int32 ClosestTriangle = INDEX_NONE;
		};
		TArray<FClosestTriangle> PlantSettingsClosestTriangle;
		PlantSettingsClosestTriangle.SetNum(InputPlantSettings.Num());

		for (int32 PlantIndex = 0; PlantIndex < InputPlantSettings.Num(); ++PlantIndex)
		{
			const FPVImportTexture2DPlantSettings& PlantSettings = InputPlantSettings[PlantIndex];
			FClosestTriangle& ClosestTriangle = PlantSettingsClosestTriangle[PlantIndex];

			for (int32 ComponentIndex = 0; ComponentIndex < Components.Num(); ComponentIndex++)
			{
				const FDynamicMeshAABBTree3& AABBTree = AABBTrees[ComponentIndex];

				double DistSqr = 0;
				const FVector3d RootPoint = ToVector3<double, float>(PlantSettings.RootPosition, Scale);
				const int32 NearTriID = AABBTree.FindNearestTriangle(RootPoint, DistSqr);
				if (NearTriID != INDEX_NONE)
				{
					UE::Geometry::FDistPoint3Triangle3d Query = FDynamicMeshQueries3::TriangleDistance(DynamicMesh, NearTriID, RootPoint);
					DistSqr = Query.GetSquared();
					if (DistSqr < ClosestTriangle.DistSqr)
					{
						ClosestTriangle.ComponentIndex = ComponentIndex;
						ClosestTriangle.DistSqr = DistSqr;
						ClosestTriangle.ClosestTriangle = NearTriID;
					}
				}
			}
		}

		struct FPlantIndexDistPair
		{
			int32 PlantIndex = INDEX_NONE;
			double DistSqr = TNumericLimits<double>::Max();
		};
		TArray<FPlantIndexDistPair> ComponentToPlantDist;
		ComponentToPlantDist.SetNum(Components.Num());

		for (int32 PlantIndex = 0; PlantIndex < InputPlantSettings.Num(); ++PlantIndex)
		{
			const int32 ComponentIndex = PlantSettingsClosestTriangle[PlantIndex].ComponentIndex;
			if (ComponentIndex == INDEX_NONE)
			{
				continue;
			}

			if (PlantSettingsClosestTriangle[PlantIndex].DistSqr < ComponentToPlantDist[ComponentIndex].DistSqr)
			{
				ComponentToPlantDist[ComponentIndex].PlantIndex = PlantIndex;
				ComponentToPlantDist[ComponentIndex].DistSqr = PlantSettingsClosestTriangle[PlantIndex].DistSqr;
			}
		}

		OutPlantMapping.SetNum(InputPlantSettings.Num());
		for (int32 ComponentIndex = 0; ComponentIndex < Components.Num(); ComponentIndex++)
		{
			if (ComponentToPlantDist[ComponentIndex].PlantIndex == INDEX_NONE)
			{
				// Unable to map this plant setting to a mesh component
				continue;
			}

			const int32 PlantIndex = ComponentToPlantDist[ComponentIndex].PlantIndex;
			const FPVImportTexture2DPlantSettings& PlantSettings = InputPlantSettings[PlantIndex];

			const FVector3d& RootPosition = ToVector3<double, float>(PlantSettings.RootPosition, Scale);
			const int32 TriangleID = PlantSettingsClosestTriangle[PlantIndex].ClosestTriangle;
			const FIndex3i& Triangle = DynamicMesh.GetTriangle(TriangleID);
			const int32 ClosestTriangleVertex = FMath::Min3Index(
				(RootPosition - DynamicMesh.GetVertex(Triangle[0])).SizeSquared(),
				(RootPosition - DynamicMesh.GetVertex(Triangle[1])).SizeSquared(),
				(RootPosition - DynamicMesh.GetVertex(Triangle[2])).SizeSquared()
			);

			const int32 RootVertexID = Triangle[ClosestTriangleVertex];

			OutPlantMapping[PlantIndex] = { MoveTemp(Components[ComponentIndex]), RootVertexID };
		}
	}

	static void MapPlantIndicesToBranchHierarchies(
		const TArray<FPlantMesh>& PlantMapping,
		const TArray<PV::DynamicMeshHelper::FMeshBranchHierarchy>& DynamicMeshBranchHierarchies,
		TArray<int32>& OutBranchHierarchiesToPlantIndices
	)
	{
		TMap<int32, int32> RootVertexPlantIndexMap;
		RootVertexPlantIndexMap.Reserve(PlantMapping.Num());
		for (int32 PlantIndex = 0; PlantIndex < PlantMapping.Num(); ++PlantIndex)
		{
			const FPlantMesh& PlantMesh = PlantMapping[PlantIndex];
			RootVertexPlantIndexMap.Emplace(PlantMesh.RootVertexIndex, PlantIndex);
		}

		OutBranchHierarchiesToPlantIndices.SetNum(DynamicMeshBranchHierarchies.Num());
		for (int32& PlantIndex : OutBranchHierarchiesToPlantIndices)
		{
			PlantIndex = INDEX_NONE;
		}

		for (int32 i = 0; i < DynamicMeshBranchHierarchies.Num(); ++i)
		{
			check(DynamicMeshBranchHierarchies[i].Branches.Num() > 0);
			check(DynamicMeshBranchHierarchies[i].Branches[0].BranchPoints.Num() > 0);

			const int32 RootVertexID = DynamicMeshBranchHierarchies[i].Branches[0].BranchPoints[0];
			if (int32* PlantIndex = RootVertexPlantIndexMap.Find(RootVertexID))
			{
				OutBranchHierarchiesToPlantIndices[i] = *PlantIndex;
			}
		}
	}

	static void ApplyPlantMappingToDynamicMesh(
		UE::Geometry::FDynamicMesh3& DynamicMesh,
		const TArray<FPVImportTexture2DPlantSettings>& InputPlantSettings,
		const TArray<FPlantMesh>& InPlantMapping,
		FBooleanVertexAttribute& RootPointAttribute,
		FBooleanVertexAttribute& EndPointAttribute
	)
	{
		check(InputPlantSettings.Num() == InPlantMapping.Num());

		for (int32 PlantIndex = 0; PlantIndex < InputPlantSettings.Num(); ++PlantIndex)
		{
			const FPlantMesh& PlantMesh = InPlantMapping[PlantIndex];
			if (PlantMesh.RootVertexIndex == INDEX_NONE)
			{
				continue;
			}

			const int32 RootVertexID = PlantMesh.RootVertexIndex;
			const FPVImportTexture2DPlantSettings& PlantSettings = InputPlantSettings[PlantIndex];

			RootPointAttribute.SetValue(RootVertexID, true);
			EndPointAttribute.SetValue(RootVertexID, false);

			const FVector VertexTranslation = DynamicMesh.GetVertex(RootVertexID);
			const FQuat VertexRotation = FQuat(FVector::ForwardVector, FMath::DegreesToRadians(PlantSettings.Rotation));

			for (int32 VertexIndex : PV::DynamicMeshHelper::GetUniqueVertexIndices(DynamicMesh, PlantMesh.MeshComponent.Indices))
			{
				FVector Vertex = DynamicMesh.GetVertex(VertexIndex);
				Vertex -= VertexTranslation;
				Vertex = VertexRotation.UnrotateVector(Vertex);
				DynamicMesh.SetVertex(VertexIndex, Vertex);
			}
		}
	}
};

PV::Texture2DImport::EImportResult PV::Texture2DImport::ImportGrowthDataFromTexture2D(const FPVImportTexture2DParams& InParams, const UMaterialInterface* TextureVisualizationMaterial, FPVImportTexture2DOutput& Output)
{
	using namespace PV::DynamicMeshHelper;
	using namespace Internal;
	
	if (!InParams.Texture2DAsset)
	{
		return EImportResult::InvalidSourceTexture;
	}

	if (InParams.Scale <= 0)
	{
		return EImportResult::InvalidScale;
	}

	FVector2i SampleSize = FVector2i(InParams.SampleWidth, InParams.SampleHeight);
	if (SampleSize.X <= 1 || SampleSize.Y <= 1)
	{
		return EImportResult::InvalidSampleSize;
	}
	
	TArray<bool> BlackAndWhiteImageData;

	if (!SampleImage(*InParams.Texture2DAsset.Get(), SampleSize, BlackAndWhiteImageData, InParams.bInvertImage, InParams.WhiteLevel))
	{
		return EImportResult::InvalidSourceTexture;
	}

	if (SampleSize.X <= 1 || SampleSize.Y <= 1)
	{
		return EImportResult::InvalidTextureSize;
	}
	
	if (InParams.DebugState == EPVImportTexture2DDebugState::SampleImage)
	{
		FManagedArrayCollection& DebugCollection = Output.DebugCollection.Emplace();
		AddDebugPixelValuesToCollection(DebugCollection, BlackAndWhiteImageData, SampleSize, InParams.Scale);
		AddTextureQuadToCollection(DebugCollection, *InParams.Texture2DAsset, TextureVisualizationMaterial, InParams.Scale);
	}

	TArray<FPolygon2f> PerimeterCurves;
	TraceImage(BlackAndWhiteImageData, SampleSize, PerimeterCurves);
	RemoveSmallCurves(PerimeterCurves, InParams.MinBoundsArea);
	SmoothCurves(PerimeterCurves, InParams.SmoothingIterations);
	SimplifyCurves(PerimeterCurves, InParams.SimplificationAmount);

	UE::Geometry::FDynamicMesh3 DynamicMesh;
	TriangulateCurvesAndSplitEdges(PerimeterCurves, DynamicMesh, InParams.Scale);

	if (InParams.DebugState == EPVImportTexture2DDebugState::TriangulateCurves)
	{
		FManagedArrayCollection& DebugCollection = Output.DebugCollection.Emplace();
		AddDynamicMeshToCollection(DynamicMesh, DebugCollection);
		PerimeterAttributeDefinition.CopyAttributeToCollection(DynamicMesh, DebugCollection);
	}

	ComputeVertexScale2D(
		DynamicMesh, 
		PerimeterAttributeDefinition.GetOrAttachAttribute(DynamicMesh),
		VertexScaleAttributeDefinition.GetOrAttachAttribute(DynamicMesh)
	);

	if (InParams.DebugState == EPVImportTexture2DDebugState::ComputeVertexScale)
	{
		FManagedArrayCollection& DebugCollection = Output.DebugCollection.Emplace();
		AddDynamicMeshToCollection(DynamicMesh, DebugCollection);
		VertexScaleAttributeDefinition.CopyAttributeToCollection(DynamicMesh, DebugCollection);
	}

	FindEndPoints2D(
		DynamicMesh,
		InParams.MaxTipAngleSearchDist * InParams.Scale,
		InParams.TipAngleThresholdInDegrees,
		EndPointAttributeDefinition.GetOrAttachAttribute(DynamicMesh),
		PerimeterAttributeDefinition.GetOrAttachAttribute(DynamicMesh)
	);

	const float HypotenuseLength = FMath::Sqrt(InParams.Scale * InParams.Scale * 2);
	const FVector VisualizationOffset = FVector(0, -InParams.Scale / 2, HypotenuseLength);

	// Add end points visualization before applying root points as that transforms the DynamicMesh
	AddDynamicMeshVerticesToCollection(
		Output.VisualizationCollection,
		TEXT("EndPoints"), 
		TEXT("Vertex"), 
		DynamicMesh, 
		EndPointAttributeDefinition.GetOrAttachAttribute(DynamicMesh), 
		VisualizationOffset
	);

	TArray<FPlantMesh> PlantMapping;
	MapPlantSettingsToMeshComponents(
		DynamicMesh,
		InParams.Scale,
		InParams.PlantSettings,
		PlantMapping
	);

	ApplyPlantMappingToDynamicMesh(
		DynamicMesh,
		InParams.PlantSettings,
		PlantMapping,
		RootPointAttributeDefinition.GetOrAttachAttribute(DynamicMesh),
		EndPointAttributeDefinition.GetOrAttachAttribute(DynamicMesh)
	);

	auto& PerimeterAttribute = PerimeterAttributeDefinition.GetOrAttachAttribute(DynamicMesh);
	
	TArray<FMeshBranchHierarchy> DynamicMeshBranchHierarchies;
	ComputeDynamicMeshBranchHierarchies(
		DynamicMesh,
		RootPointAttributeDefinition.GetOrAttachAttribute(DynamicMesh),
		EndPointAttributeDefinition.GetOrAttachAttribute(DynamicMesh),
		VertexScaleAttributeDefinition.GetOrAttachAttribute(DynamicMesh),
		LengthFromRootAttributeDefinition.GetOrAttachAttribute(DynamicMesh),
		NextBranchPointAttributeDefinition.GetOrAttachAttribute(DynamicMesh),
		[&](int32 VertexID) { return !PerimeterAttribute.GetValue(VertexID); },
		DynamicMeshBranchHierarchies
	);

	TArray<FPVBranchHierarchyDescription> BranchHierarchyDescriptions;
	ConvertDynamicMeshBranchHierarchiesToBranchDescription(
		DynamicMesh,
		VertexScaleAttributeDefinition.GetOrAttachAttribute(DynamicMesh),
		EndPointAttributeDefinition.GetOrAttachAttribute(DynamicMesh),
		DynamicMeshBranchHierarchies,
		BranchHierarchyDescriptions
	);

	check(DynamicMeshBranchHierarchies.Num() == BranchHierarchyDescriptions.Num());

	if (InParams.DebugState == EPVImportTexture2DDebugState::ComputeBranchHierarchies)
	{
		FManagedArrayCollection& DebugCollection = Output.DebugCollection.Emplace();
		AddDynamicMeshToCollection(DynamicMesh, DebugCollection);
		AddBranchHierarchiesToCollection(BranchHierarchyDescriptions, DebugCollection);
		RootPointAttributeDefinition.CopyAttributeToCollection(DynamicMesh, DebugCollection);
		EndPointAttributeDefinition.CopyAttributeToCollection(DynamicMesh, DebugCollection);
		VertexScaleAttributeDefinition.CopyAttributeToCollection(DynamicMesh, DebugCollection);
		LengthFromRootAttributeDefinition.CopyAttributeToCollection(DynamicMesh, DebugCollection);
		NextBranchPointAttributeDefinition.CopyAttributeToCollection(DynamicMesh, DebugCollection);
	}

	TArray<int32> BranchHierarchiesToPlantIndices;
	MapPlantIndicesToBranchHierarchies(PlantMapping, DynamicMeshBranchHierarchies, BranchHierarchiesToPlantIndices);

	// TODO: It would probably be faster to combine all the outputs of the PlantCollections
	if (!PV::ImportHelper::GenerateGrowthDataFromBranchHierarchies(Output.CombinedPlantCollection, BranchHierarchyDescriptions))
	{
		return EImportResult::FailedToGenerateGrowthData;
	}

	Output.PlantCollections.SetNum(InParams.PlantSettings.Num());
	for (int32 i = 0; i < BranchHierarchyDescriptions.Num(); ++i)
	{
		const int32 PlantIndex = BranchHierarchiesToPlantIndices[i];
		if (PlantIndex == INDEX_NONE)
		{
			continue;
		}

		if (!PV::ImportHelper::GenerateGrowthDataFromBranchHierarchy(Output.PlantCollections[PlantIndex], BranchHierarchyDescriptions[i]))
		{
			return EImportResult::FailedToGenerateGrowthData;
		}
	}

	// Build visualization output
	{
		Output.CombinedPlantCollection.CopyTo(&Output.VisualizationCollection);
		ArrangePlantsInGrid(Output.VisualizationCollection, BranchHierarchiesToPlantIndices, VisualizationOffset);
		AddTextureQuadToCollection(Output.VisualizationCollection, *InParams.Texture2DAsset, TextureVisualizationMaterial, InParams.Scale, VisualizationOffset);
		AddPerimeterCurvesToCollection(Output.VisualizationCollection, PerimeterCurves, InParams.Scale, VisualizationOffset);
		AddPlantSettingsToCollection(Output.VisualizationCollection, InParams.PlantSettings, InParams.Scale, VisualizationOffset);
	}

	return EImportResult::Success;
}
