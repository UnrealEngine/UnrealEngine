// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVImporter_Texture2D.h"
#include "PVImportHelpers.h"
#include "PVPlantDescription.h"
#include "PVDynamicMeshVertexAttribute.h"

#include "IntVectorTypes.h"
#include "PCGSettings.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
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
	using FFloatVertexAttribute = PV::DynamicMeshHelper::FFloatVertexAttribute; using FIndex2i = UE::Geometry::FIndex2i;

	using FIndex3i = UE::Geometry::FIndex3i;
	using FVector2i = UE::Geometry::FVector2i;
	using FMeshConnectedComponents = UE::Geometry::FMeshConnectedComponents;
	using FDynamicMeshAABBTree3 = UE::Geometry::FDynamicMeshAABBTree3;
	using FDynamicMesh3 = UE::Geometry::FDynamicMesh3;
	using FDynamicMeshQueries3 = UE::Geometry::TMeshQueries<FDynamicMesh3>;

	const static FName PixelsDebugGroupName = TEXT("PixelDebug");
	const static FName PixelPositionsAttributeName = TEXT("Position");
	const static FName PixelValueAttributeName = TEXT("Value");
	const static FName CurveGroupName = TEXT("Curves");
	const static FName CurveAttributeName = TEXT("Curve");
	const static FName InputRootPointsGroupName = TEXT("InputRootPoints");
	const static FName RootPointsGroupName = TEXT("RootPoints");
	const static FName RootPointsAttributeName = TEXT("Point");

	const static PV::TDynamicMeshVertexAttributeDefinition<bool> PerimiterAttributeDefinition(TEXT("Perimiter"));
	
	static int32 GetPixelIndex(const FVector2i& PixelCoords, int32 ImageWidth)
	{
		return PixelCoords.X + PixelCoords.Y * ImageWidth;
	}

	static FVector2f PixelCoordToUV(const FVector2i& PixelCoord, const FVector2i& ImageSize)
	{
		const float U = PixelCoord.X / static_cast<float>(ImageSize.X - 1);
		const float V = PixelCoord.Y / static_cast<float>(ImageSize.Y - 1);
		return FVector2f(U, V);
	}
	
	template<typename Vector3dType = float, typename Vector2dType = float>
	UE::Math::TVector<Vector3dType> ToVector3(const UE::Math::TVector2<Vector2dType>& Vec2D, float Scale)
	{
		return UE::Math::TVector<Vector3dType>(0, Vec2D.X * Scale, (1.0 - Vec2D.Y) * Scale);
	}

	static void AddDebugRootPointsToCollection(FManagedArrayCollection& InOutCollection, const TArray<FPVImportTexture2DRootPoint>& InRootPoints, float Scale)
	{
		InOutCollection.AddGroup(InputRootPointsGroupName);
		InOutCollection.AddElements(InRootPoints.Num(), InputRootPointsGroupName);
	 
		auto& InputRootPointAttribute = InOutCollection.AddAttribute<FVector3f>(RootPointsAttributeName, InputRootPointsGroupName);
		for (int32 i = 0; i < InRootPoints.Num(); i++)
		{
			InputRootPointAttribute[i] = ToVector3(InRootPoints[i].Position, Scale);
		}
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

	static void AddDebugCurvesToCollection(FManagedArrayCollection& InOutCollection, const TArray<TArray<FVector2f>>& InCurves, float Scale)
	{
		InOutCollection.AddGroup(CurveGroupName);
		InOutCollection.AddElements(InCurves.Num(), CurveGroupName);
    	
		auto& CurveAttribute = InOutCollection.AddAttribute<TArray<FVector3f>>(CurveAttributeName, CurveGroupName);
		for (int32 i = 0; i < InCurves.Num(); i++)
		{
			const TArray<FVector2f>& Curve = InCurves[i];
			for (const FVector2f& CurvePos : Curve)
			{
				CurveAttribute[i].Add(ToVector3(CurvePos, Scale));
			}
		}
	}

	static void AddDebugTextureQuadToCollection(FManagedArrayCollection& InOutCollection, UTexture2D& Texture2D, float Scale)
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
			FTransform(FRotator::ZeroRotator, FVector::ZeroVector, FVector(Scale)),
			FTransform::Identity,
			1
		);

		const FSoftObjectPath ParentMaterialPath = FSoftObjectPath(TEXT("/Script/Engine.Material'/Engine/Engine_MI_Shaders/M_Shader_SimpleTranslucent.M_Shader_SimpleTranslucent'"));
		const TSoftObjectPtr<UMaterialInterface> ParentMaterialRef(ParentMaterialPath);
		UMaterialInterface* ParentMaterial = ParentMaterialRef.LoadSynchronous();
		if (ParentMaterial)
		{
			UMaterialInstanceDynamic* MaterialInstance = UMaterialInstanceDynamic::Create(ParentMaterial, nullptr);
			MaterialInstance->SetFlags(RF_Transient);
			FTaskTagScope Scope(ETaskTag::EParallelGameThread); // Needed for SetTextureParameterValue
			MaterialInstance->SetTextureParameterValue(TEXT("Diffuse"), &Texture2D);
			MaterialInstance->SetTextureParameterValue(TEXT("OpacityMask"), &Texture2D);

			const static FName MaterialPathAttributeName("MaterialPath");
			auto& MaterialArray = MeshGeomCollection->AddAttribute<FString>(MaterialPathAttributeName, FGeometryCollection::MaterialGroup);
			MaterialArray[0] = MaterialInstance->GetPathName();
		}

		MeshGeomCollection->CopyTo(&InOutCollection);
	}

	static void SampleImage(FTextureSource& InTextureSource, FVector2i& InOutSampleSize, TArray<bool>& OutBlackAndWhiteImageData, bool bInvertImage, float WhiteLevel)
	{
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
	}
	
	static void TraceImage(const TArray<bool>& ImageData, const FVector2i& ImageSize, TArray<TArray<FVector2f>>& OutCurves)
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
		
		OutCurves.Reserve(Results.Num());
		for (const PCGSpatialAlgo::FPCGMarchingSquareResult& Result : Results)
		{
			if (!Result.bClosed)
			{
				continue;
			}
			
			TArray<FVector2f>& OutCurve = OutCurves.AddDefaulted_GetRef();
			OutCurve.Reserve(Result.LinkedGridCoordinates.Num());
			for (const FVector2D& Coordinate : Result.LinkedGridCoordinates)
			{
				OutCurve.Add(FVector2f(Coordinate.X / (ImageSize.X - 1), Coordinate.Y / (ImageSize.Y - 1)));
			}
		}
	}
	
	static void RemoveSmallCurves(TArray<TArray<FVector2f>>& InOutCurves, float Threshold)
	{
		const float ThresholdSqr = Threshold * Threshold;
		for (int32 i = InOutCurves.Num() - 1; i >= 0; i--)
		{
			const TArray<FVector2f>& Curve = InOutCurves[i];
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
				InOutCurves.RemoveAtSwap(i);
			}
		}
	}
	
	static void SmoothCurves(TArray<TArray<FVector2f>>& InOutCurves, int32 SmoothingIterations)
	{
		while (SmoothingIterations != 0)
		{
			for (TArray<FVector2f>& Curve : InOutCurves)
			{
				TArray<FVector2f> SmoothedCurve;
				SmoothedCurve.SetNum(Curve.Num());
			
				for (int32 i = 0; i < Curve.Num(); i++)
				{
					const FVector2f& Pos1 = i == 0 ? Curve.Last() : Curve[i - 1];
					const FVector2f& Pos2 = Curve[i];
					const FVector2f& Pos3 = i == Curve.Num() - 1 ? Curve[0] : Curve[i + 1];
				
					const FVector2f AvgPos = (Pos1 + Pos2 + Pos3) / 3; 
					SmoothedCurve[i] = AvgPos;
				}
			
				Curve = MoveTemp(SmoothedCurve);
			}
			
			SmoothingIterations -= 1;
		}
	}
	
	static void SimplifyCurves(TArray<TArray<FVector2f>>& InOutCurves, float SimplificationEpsilon)
	{
		// TODO: We should probably be using TPolygon2::Simplify for this algorithm, however, it seems to produce slightly different results so more 
		// thorough testing is required.
		
		/*
		 * Non-recursive version of Ramer-Douglas-Peucker algorithm (https://en.wikipedia.org/wiki/Ramer%E2%80%93Douglas%E2%80%93Peucker_algorithm)
		 *
		 * Given the following curve, the algorithm will take the start and end point (d,e) and find the point furthest away (a) from the line segment
		 * made up from d->e. It then takes the points (d,a) and (e,a), and finds the point between d->a and e->a that are furthest away from the line
		 * segments made up from d->a and e->a respectively. In this case that would be the points b and c. This is repeated until the point found is
		 * closer to the line than the SimplificationEpsilon, at which point the subdivision stops for that segment.
		 *
		 *    a
		 *   /\
		 * b/  \c
		 *  \  / 
		 *  d  e
		 */
	
		const static auto FindFarPoint = [](const TArray<FVector2f>& CurvePoints, int32 StartPointIndex, int32 EndPointIndex, float Epsilon)->int32
		{
			const FVector2f& StartPos = CurvePoints[StartPointIndex];
			const FVector2f& EndPos = CurvePoints[EndPointIndex];
			float MaxDistSqr = Epsilon * Epsilon;
			int32 FarPointIndex = INDEX_NONE;
			for (int32 i = StartPointIndex + 1; i < EndPointIndex - 1; i++)
			{
				const FVector2f& Pos = CurvePoints[i];
				const FVector2f ClosestPoint = FMath::ClosestPointOnSegment2D(Pos, StartPos, EndPos);
				const float DistSqr = (Pos - ClosestPoint).SizeSquared();
				if (DistSqr >= MaxDistSqr)
				{ 
					MaxDistSqr = DistSqr;
					FarPointIndex = i;
				}
			}
			return FarPointIndex;
		};
		
		if (SimplificationEpsilon < 0.000001)
		{
			return; 
		}
		
		TArray<int32> DouglasPeuckerQueue;
		TArray<int32> NewDouglasPeuckerQueue;
		TArray<int32> KeepPoints;
		for (TArray<FVector2f>& Curve : InOutCurves)
		{
			DouglasPeuckerQueue.Reset(Curve.Num() * 2);
			NewDouglasPeuckerQueue.Reset(Curve.Num() * 2);
			KeepPoints.Reset(Curve.Num());
			
			DouglasPeuckerQueue.Append({ 0, Curve.Num() - 1 });
			KeepPoints.Append(DouglasPeuckerQueue);
			
			while (DouglasPeuckerQueue.Num() > 0)
			{
				NewDouglasPeuckerQueue.Reset();
				for (int32 i = 0; i < DouglasPeuckerQueue.Num(); i += 2)
				{
					const int32 StartPointIndex = DouglasPeuckerQueue[i];
					const int32 EndPointIndex = DouglasPeuckerQueue[i + 1];
					const int32 FarPointIndex = FindFarPoint(Curve, StartPointIndex, EndPointIndex, SimplificationEpsilon);
					if (FarPointIndex != INDEX_NONE)
					{ 
						KeepPoints.Add(FarPointIndex);
						NewDouglasPeuckerQueue.Append({ StartPointIndex, FarPointIndex, FarPointIndex, EndPointIndex });
					}
				}
				Swap(DouglasPeuckerQueue, NewDouglasPeuckerQueue);
			}
			
			KeepPoints.Sort();
			for (int32 i = 0; i < KeepPoints.Num(); i++)
			{
				const int32 PointIndex = KeepPoints[i];
				Curve[i] = Curve[PointIndex]; // It's safe to overwrite the Curve array with itself since KeepPoints is sorted, so i can never be larger than PointIndex
			}
			Curve.SetNum(KeepPoints.Num());
		}
	}
	
	static void TriangulateCurvesAndSplitEdges(const TArray<TArray<FVector2f>>& InCurves, UE::Geometry::FDynamicMesh3& OutMesh, float Scale)
	{
		/*
		* This function convertes the perimiter curves into a DynamicMesh and adds a vertex at the center of each edge spanning two perimiter points.
		* 
		* It does this by first triangulating the curve using FDelaunay2, it then looks at each edge and if said edge has two perimiter points, it inserts a new vertex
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

		PerimiterAttributeDefinition.AttachAttribute(OutMesh);

		for (int32 CurveIndex = 0; CurveIndex < InCurves.Num(); CurveIndex++)
		{
			const TArray<FVector2f>& Curve = InCurves[CurveIndex];
			
			const TArray<FIndex2i> OriginalCurveEdges = Invoke([&]() 
			{
				TArray<FIndex2i> Edges;
				Edges.Reserve(Curve.Num());
				for (int32 i = 0; i < Curve.Num() - 1; i++)
				{
					Edges.Emplace(i, i + 1);
				}
				Edges.Emplace(0, Curve.Num() - 1);
				return Edges;
			});
			
			UE::Geometry::FDelaunay2 Delaunay;
			bool bTriangulateSucess = Delaunay.Triangulate(Curve, OriginalCurveEdges);
			if (!bTriangulateSucess)
			{
				continue;
			}
			
			const TArray<FIndex3i> OriginalCurveTriangles = Delaunay.GetFilledTriangles(OriginalCurveEdges, UE::Geometry::FDelaunay2::EFillMode::Solid);
			
			TArray<FVector2f> SubdividedMeshPoints;
			SubdividedMeshPoints.Reserve(Curve.Num() + OriginalCurveTriangles.Num());
			SubdividedMeshPoints.Append(Curve);
			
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
						const FVector2f& Pos1 = Curve[PointIndex1];
						const FVector2f& Pos2 = Curve[PointIndex2];
						const int32 NewPointIndex = SubdividedMeshPoints.Add((Pos1 + Pos2) / 2);
						
						const FIndex2i NewEdge1(PointIndex1, NewPointIndex);
						const FIndex2i NewEdge2(PointIndex2, NewPointIndex);
						
						SubdividedMeshEdges.Add(NewEdge1);
						SubdividedMeshEdges.Add(NewEdge2);
					}
				}
			}
			
			bTriangulateSucess = Delaunay.Triangulate(SubdividedMeshPoints, SubdividedMeshEdges);
			if (!bTriangulateSucess)
			{
				continue;
			}
			
			UE::Geometry::FDynamicMesh3 NewDynamicMesh;
			PerimiterAttributeDefinition.AttachAttribute(NewDynamicMesh);
			auto& PerimiterAttribute = PerimiterAttributeDefinition.GetAttributeChecked(NewDynamicMesh);
			
			const TArray<FIndex3i> Triangles = Delaunay.GetFilledTriangles(OriginalCurveEdges, UE::Geometry::FDelaunay2::EFillMode::Solid);
			const TArray<FVector2f>& Vertices = SubdividedMeshPoints;
			
			for (int32 i = 0; i < Vertices.Num(); ++i)
			{
				const FVector2f& Vertex = Vertices[i];
				UE::Geometry::FVertexInfo VertexInfo(
					ToVector3<double, float>(Vertex, Scale),
					FVector3f(-1, 0, 0)
				);
				
				const int32 VertexID = NewDynamicMesh.AppendVertex(VertexInfo);
				PerimiterAttribute.SetValue(VertexID, i < Curve.Num());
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
		const FBooleanVertexAttribute& PerimiterAttribute,
		FFloatVertexAttribute& VertexScaleAttribute
	)
	{
		/*
		* This function computes the vertex scale for each vertex in the mesh by finding the nearest point on the perimiter curve.
		*/

		const auto FindDistToPerimiter = [&](const FVector3d& Point, const TArray<int32>& PerimiterVertices)
		{
			// TODO: This algorithm is N^2, we can probably reduce that by using FSparseDynamicOctree3

			double ClosestDistSqr = MAX_flt;

			for (int32 i = 0; i < PerimiterVertices.Num(); ++i)
			{
				const int32 PointIndex0 = PerimiterVertices[i];
				const int32 PointIndex1 = PerimiterVertices[FMath::WrapExclusive(i + 1, 0, PerimiterVertices.Num())];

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
			TArray<int32> PerimiterVertices = PerimiterAttribute.FindAllNonZero(Component.Indices);
			PerimiterVertices.Sort(); // This assumes perimiter vertices are ordered sequentially, which is currently the case.

			for (int32 VertexID : Component.Indices)
			{
				if (!PerimiterAttribute.GetValue(VertexID))
				{
					const float VertexScale = FindDistToPerimiter(DynamicMesh.GetVertex(VertexID), PerimiterVertices);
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
		const FBooleanVertexAttribute& PerimiterAttribute
	)
	{
		/*
		* This function finds the end points (or "tips") on a 2D mesh by walking the perimiter vertices and checking the angle between itself and its nearest 
		* two neighbours on the perimiter. To allow for curved (or flat-tipped) end points to be detected, the function takes a second pass where it walks outwards along the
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
			const TArray<int32>& PerimiterVertices, 
			int32 PerimeterIndex, 
			int32 LeftPerimeterIndex, 
			int32 RightPerimeterIndex)->float
		{
			check(PerimiterVertices.IsValidIndex(PerimeterIndex));
			check(Mesh.IsVertex(PerimiterVertices[PerimeterIndex]));

			LeftPerimeterIndex = FMath::WrapExclusive(LeftPerimeterIndex, 0, PerimiterVertices.Num());
			RightPerimeterIndex = FMath::WrapExclusive(RightPerimeterIndex, 0, PerimiterVertices.Num());

			const int32 VertexIndex = PerimiterVertices[PerimeterIndex];
			const int32 NeighbourVertexIndex1 = PerimiterVertices[LeftPerimeterIndex];
			const int32 NeighbourVertexIndex2 = PerimiterVertices[RightPerimeterIndex];

			const FVector3d& PointPos = Mesh.GetVertex(VertexIndex);
			const FVector3d& PerimeterNeighbour1Pos = Mesh.GetVertex(NeighbourVertexIndex1);
			const FVector3d& PerimeterNeighbour2Pos = Mesh.GetVertex(NeighbourVertexIndex2);

			const FVector3d Normal1 = (PointPos - PerimeterNeighbour1Pos).GetSafeNormal();
			const FVector3d Normal2 = (PointPos - PerimeterNeighbour2Pos).GetSafeNormal();

			const double Dot = FVector3d::DotProduct(Normal1, Normal2);
			return (Dot + 1) / 2 * 180.0;
		};

		UE::Geometry::FMeshConnectedComponents ConnectedComponents(&DynamicMesh);
		ConnectedComponents.FindConnectedVertices();

		for (const auto& Component : ConnectedComponents)
		{
			const TArray<int32> PerimiterVertices = PerimiterAttribute.FindAllNonZero(Component.Indices);
			 	
			TArray<int32> ExcludedPerimiterVertices;
			ExcludedPerimiterVertices.Reserve(PerimiterVertices.Num());
			 	
			TArray<float> PerimiterAngles;
			PerimiterAngles.SetNumZeroed(PerimiterVertices.Num());
			 	
			for (int32 PerimiterIndex = 0; PerimiterIndex < PerimiterVertices.Num(); ++PerimiterIndex)
			{
				const int32 PointIndex = PerimiterVertices[PerimiterIndex];
			 	check(DynamicMesh.IsVertex(PointIndex));
			 		
			 	int32 NumInternalNeighbours = 0;
				const TArray<int32> PointNeighbours = PV::DynamicMeshHelper::GetVertexNeighbours(DynamicMesh, PointIndex);
			 	for (int32 NeighbourIndex : PointNeighbours)
			 	{
			 		if (!PerimiterAttribute.GetValue(NeighbourIndex))
			 		{
			 			NumInternalNeighbours += 1;
			 		}
			 	}
			 	
				// TODO: Since we do not know whether the tip is pointing inwards or outwards, we use the fact that most outward pointing tips only have one
				// internal connection (e.g. a connection to a vertec which is not a perimiter vertex). This is however not a very reliable method of
				// determining the direction of the tip. A better alternative would be to calculate the normal for each vertex in the perimiter curve
				// and use said normal to determine whether the tip is pointing outwads.
			 	if (NumInternalNeighbours == 1)
			 	{
			 		const double TipAngle = ComputeAngleDeg(DynamicMesh, PerimiterVertices, PerimiterIndex, PerimiterIndex - 1, PerimiterIndex + 1);
			 		if (TipAngle >= TipAngleThresholdDeg)
			 		{
						EndPointAttribute.SetValue(PointIndex, true);
						PerimiterAngles[PerimiterIndex] = TipAngle;
			 		}
			 		else 
			 		{
						ExcludedPerimiterVertices.Add(PerimiterIndex);
			 		}
			 	}
			}
			 	
			const float MaxTipAngleSearchDistSqr = MaxTipAngleSearchDist * MaxTipAngleSearchDist;
			for (int32 PerimiterIndex : ExcludedPerimiterVertices)
			{
				const int32 PointIndex = PerimiterVertices[PerimiterIndex];

			 	float LeftDistSqr = 0.f;
			 	float RightDistSqr = 0.f;
			 		
			 	int32 LeftPerimiterIndex = PerimiterIndex;
			 	int32 RightPerimiterIndex = PerimiterIndex;
			 		
			 	while (LeftDistSqr < MaxTipAngleSearchDistSqr || RightDistSqr < MaxTipAngleSearchDistSqr)
			 	{
			 		if (LeftDistSqr < MaxTipAngleSearchDistSqr)
			 		{
						LeftPerimiterIndex = FMath::WrapExclusive(LeftPerimiterIndex - 1, 0, PerimiterVertices.Num());
			 				
			 			if (LeftPerimiterIndex == PerimiterIndex)
			 			{
			 				break;
			 			}
			 			
						const int32 LeftVertexIndex = PerimiterVertices[LeftPerimiterIndex];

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
						RightPerimiterIndex = FMath::WrapExclusive(RightPerimiterIndex + 1, 0, PerimiterVertices.Num());
			 			
			 			if (RightPerimiterIndex == PerimiterIndex)
			 			{
			 				break;
			 			}

						const int32 RightPointIndex = PerimiterVertices[RightPerimiterIndex];
			 				
			 			if (EndPointAttribute.GetValue(RightPointIndex))
			 			{
			 				RightDistSqr = MaxTipAngleSearchDistSqr;
			 			}
			 			else
			 			{
							RightDistSqr = (DynamicMesh.GetVertex(PointIndex) - DynamicMesh.GetVertex(RightPointIndex)).SizeSquared();
			 			}
			 		}
			 			
			 		const float TipAngle = ComputeAngleDeg(DynamicMesh, PerimiterVertices, PerimiterIndex, LeftPerimiterIndex, RightPerimiterIndex);
			 		if (TipAngle >= TipAngleThresholdDeg)
			 		{
						EndPointAttribute.SetValue(PointIndex, true);
						PerimiterAngles[PerimiterIndex] = TipAngle;
			 			break;
			 		}
			 	}
			}
			 	
			// When we have 2 neighbouring end points (e.g. when the tip is a plane with 2 45* corners that can both be considered end points),
			// then select the one with the steepest angle
			for (int32 PerimiterIndex = 0; PerimiterIndex < PerimiterVertices.Num(); ++PerimiterIndex)
			{
				const int32 PointIndex = PerimiterVertices[PerimiterIndex];
				if (!EndPointAttribute.GetValue(PointIndex))
				{
					continue;
				}

			 	const int32 NextPerimiterIndex = FMath::WrapExclusive(PerimiterIndex + 1, 0, PerimiterVertices.Num());
				const int32 NextPointIndex = PerimiterVertices[NextPerimiterIndex];

			 	if (EndPointAttribute.GetValue(NextPointIndex))
			 	{
			 		const int32 EndPointToRemove = PerimiterAngles[NextPerimiterIndex] >= PerimiterAngles[PerimiterIndex] ? PointIndex : NextPointIndex;
					EndPointAttribute.SetValue(EndPointToRemove, false);
			 	}
			}
		}
	}

	static void ApplyRootPoints2D(
		UE::Geometry::FDynamicMesh3& DynamicMesh, 
		float Scale,
		const TArray<FPVImportTexture2DRootPoint>& InRootPoints,
		FBooleanVertexAttribute& RootPointAttribute,
		FBooleanVertexAttribute& EndPointAttribute
	)
	{
		// Finds the closest mesh component, and vertex in said mesh component, for each point in InRootPoints

		using namespace PV::DynamicMeshHelper;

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
	
		struct FMeshIndexDistPair
		{
			int32 ComponentIndex = INDEX_NONE;
			double DistSqr = TNumericLimits<double>::Max();
			int32 ClosestTriangle = INDEX_NONE;
		};
		TArray<FMeshIndexDistPair> RootPositionsClosestMesh;
		RootPositionsClosestMesh.SetNum(InRootPoints.Num());
		
		for (int32 i = 0; i < InRootPoints.Num(); i++)
		{
			FMeshIndexDistPair& ClosestMesh = RootPositionsClosestMesh[i];
		
			for (int32 ComponentIndex = 0; ComponentIndex < Components.Num(); ComponentIndex++)
			{
				const FDynamicMeshAABBTree3& AABBTree = AABBTrees[ComponentIndex];
				
				double DistSqr = 0;
				const FVector3d RootPoint = ToVector3<double, float>(InRootPoints[i].Position, Scale);
				const int32 NearTriID = AABBTree.FindNearestTriangle(RootPoint, DistSqr);
				if (NearTriID != INDEX_NONE)
				{
					UE::Geometry::FDistPoint3Triangle3d Query = FDynamicMeshQueries3::TriangleDistance(DynamicMesh, NearTriID, RootPoint);
					DistSqr = Query.GetSquared();
					if (DistSqr < ClosestMesh.DistSqr)
					{
						ClosestMesh.ComponentIndex = ComponentIndex;
						ClosestMesh.DistSqr = DistSqr;
						ClosestMesh.ClosestTriangle = NearTriID;
					}
				}
			}
		}
		
		struct FRootPositionIndexDistPair
		{
			int32 RootPositionIndex = INDEX_NONE;
			double DistSqr = TNumericLimits<double>::Max();
		};
		TArray<FRootPositionIndexDistPair> MeshClosestRootPosition;
		MeshClosestRootPosition.SetNum(Components.Num());
		
		for (int32 i = 0; i < RootPositionsClosestMesh.Num(); i++)
		{
			const int32 ComponentIndex = RootPositionsClosestMesh[i].ComponentIndex;
			if (ComponentIndex == INDEX_NONE)
			{
				// Unable to find a closest mesh (mesh generation has most likely failed).
				continue;
			}
			
			const double DistSqr = RootPositionsClosestMesh[i].DistSqr;
			
			if (DistSqr < MeshClosestRootPosition[ComponentIndex].DistSqr)
			{
				MeshClosestRootPosition[ComponentIndex].RootPositionIndex = i;
				MeshClosestRootPosition[ComponentIndex].DistSqr = DistSqr;
			}
		}
		
		for (int32 ComponentIndex = 0; ComponentIndex < Components.Num(); ComponentIndex++)
		{
			if (MeshClosestRootPosition[ComponentIndex].RootPositionIndex == INDEX_NONE)
			{
				// Unable to find a root position for this mesh
				continue;
			}
			
			const int32 RootPositionIndex = MeshClosestRootPosition[ComponentIndex].RootPositionIndex;
			
			const FVector3d& RootPosition = ToVector3<double, float>(InRootPoints[RootPositionIndex].Position, Scale);
			const int32 TriangleID = RootPositionsClosestMesh[RootPositionIndex].ClosestTriangle;
			const FIndex3i& Triangle = DynamicMesh.GetTriangle(TriangleID);
			const int32 ClosestTriangleVertex = FMath::Min3Index(
				(RootPosition - DynamicMesh.GetVertex(Triangle[0])).SizeSquared(),
				(RootPosition - DynamicMesh.GetVertex(Triangle[1])).SizeSquared(),
				(RootPosition - DynamicMesh.GetVertex(Triangle[2])).SizeSquared()
			);
			
			const int32 RootVertexID = Triangle[ClosestTriangleVertex];

			RootPointAttribute.SetValue(RootVertexID, true);
			EndPointAttribute.SetValue(RootVertexID, false);

			const FVector VertexTranslation = DynamicMesh.GetVertex(RootVertexID);
			const FQuat VertexRotation = FQuat(FVector::ForwardVector, FMath::DegreesToRadians(InRootPoints[RootPositionIndex].Rotation));

			for (int32 VertexIndex : PV::DynamicMeshHelper::GetUniqueVertexIndices(DynamicMesh, Components[ComponentIndex].Indices))
			{
				FVector Vertex = DynamicMesh.GetVertex(VertexIndex);
				Vertex -= VertexTranslation;
				Vertex = VertexRotation.UnrotateVector(Vertex);
				DynamicMesh.SetVertex(VertexIndex, Vertex);
			}
		}
	}
};

PV::Texture2DImport::EImportResult PV::Texture2DImport::ImportGrowthDataFromTexture2D(const FPVImportTexture2DParams& InParams, FManagedArrayCollection& OutCollection)
{
	using namespace PV::DynamicMeshHelper;
	using namespace Internal;
	
	if (!InParams.Texture2DAsset || !InParams.Texture2DAsset->Source.IsValid())
	{
		return EImportResult::InvalidSourceTexture;
	}

	if (InParams.DebugState == EPVImportTexture2DDebugState::Texture)
	{
		AddDebugTextureQuadToCollection(OutCollection, *InParams.Texture2DAsset, InParams.Scale);
		return EImportResult::Success;
	}

	FVector2i SampleSize = FVector2i(InParams.SampleWidth, InParams.SampleHeight);
	if (SampleSize.X <= 1 || SampleSize.Y <= 1)
	{
		return EImportResult::InvalidSampleSize;
	}
	
	TArray<bool> BlackAndWhiteImageData;

	SampleImage(InParams.Texture2DAsset->Source, SampleSize, BlackAndWhiteImageData, InParams.bInvertImage, InParams.WhiteLevel);
	if (SampleSize.X <= 1 || SampleSize.Y <= 1)
	{
		return EImportResult::InvalidTextureSize;
	}
	
	if (InParams.DebugState == EPVImportTexture2DDebugState::SampleImage)
	{
		AddDebugPixelValuesToCollection(OutCollection, BlackAndWhiteImageData, SampleSize, InParams.Scale);
		AddDebugTextureQuadToCollection(OutCollection, *InParams.Texture2DAsset, InParams.Scale);
		return EImportResult::Success;
	}

	TArray<TArray<FVector2f>> Curves;
	TraceImage(BlackAndWhiteImageData, SampleSize, Curves);
	if (InParams.DebugState == EPVImportTexture2DDebugState::TraceImage)
	{
		AddDebugCurvesToCollection(OutCollection, Curves, InParams.Scale);
		AddDebugTextureQuadToCollection(OutCollection, *InParams.Texture2DAsset, InParams.Scale);
		return EImportResult::Success;
	}
	
	RemoveSmallCurves(Curves, InParams.MinBoundsArea);
	if (InParams.DebugState == EPVImportTexture2DDebugState::RemoveSmallCurves)
	{
		AddDebugCurvesToCollection(OutCollection, Curves, InParams.Scale);
		AddDebugTextureQuadToCollection(OutCollection, *InParams.Texture2DAsset, InParams.Scale);
		return EImportResult::Success;
	}
	
	SmoothCurves(Curves, InParams.SmoothingIterations);
	if (InParams.DebugState == EPVImportTexture2DDebugState::SmoothCurves)
	{
		AddDebugCurvesToCollection(OutCollection, Curves, InParams.Scale);
		AddDebugTextureQuadToCollection(OutCollection, *InParams.Texture2DAsset, InParams.Scale);
		return EImportResult::Success;
	}
	
	SimplifyCurves(Curves, InParams.SimplificationEpsilon);
	if (InParams.DebugState == EPVImportTexture2DDebugState::SimplifyCurves)
	{
		AddDebugCurvesToCollection(OutCollection, Curves, InParams.Scale);
		AddDebugTextureQuadToCollection(OutCollection, *InParams.Texture2DAsset, InParams.Scale);
		return EImportResult::Success;
	}
	
	UE::Geometry::FDynamicMesh3 DynamicMesh;
	TriangulateCurvesAndSplitEdges(Curves, DynamicMesh, InParams.Scale);
	if (InParams.DebugState == EPVImportTexture2DDebugState::TriangulateCurves)
	{
		AddDynamicMeshToCollection(DynamicMesh, OutCollection);
		PerimiterAttributeDefinition.CopyAttributeToCollection(DynamicMesh, OutCollection);
		return EImportResult::Success;
	}

	ComputeVertexScale2D(
		DynamicMesh, 
		PerimiterAttributeDefinition.GetOrAttachAttribute(DynamicMesh),
		VertexScaleAttributeDefinition->GetOrAttachAttribute(DynamicMesh)
	);
	if (InParams.DebugState == EPVImportTexture2DDebugState::ComputeVertexScale)
	{
		AddDynamicMeshToCollection(DynamicMesh, OutCollection);
		VertexScaleAttributeDefinition->CopyAttributeToCollection(DynamicMesh, OutCollection);
		return EImportResult::Success;
	}

	FindEndPoints2D(
		DynamicMesh,
		InParams.MaxTipAngleSearchDist * InParams.Scale,
		InParams.TipAngleThresholdInDegrees,
		EndPointAttributeDefinition->GetOrAttachAttribute(DynamicMesh),
		PerimiterAttributeDefinition.GetOrAttachAttribute(DynamicMesh)
	);
	if (InParams.DebugState == EPVImportTexture2DDebugState::FindTips)
	{
		AddDynamicMeshToCollection(DynamicMesh, OutCollection);
		EndPointAttributeDefinition->CopyAttributeToCollection(DynamicMesh, OutCollection);
 		return EImportResult::Success;
	}

	ApplyRootPoints2D(
		DynamicMesh, 
		InParams.Scale,
		InParams.RootPoints,
		RootPointAttributeDefinition->GetOrAttachAttribute(DynamicMesh),
		EndPointAttributeDefinition->GetOrAttachAttribute(DynamicMesh)
	);
	if (InParams.DebugState == EPVImportTexture2DDebugState::ApplyRootPoints)
	{
		AddDebugTextureQuadToCollection(OutCollection, *InParams.Texture2DAsset, InParams.Scale);
		AddDynamicMeshToCollection(DynamicMesh, OutCollection);
		AddDebugRootPointsToCollection(OutCollection, InParams.RootPoints, InParams.Scale);
		EndPointAttributeDefinition->CopyAttributeToCollection(DynamicMesh, OutCollection);
		RootPointAttributeDefinition->CopyAttributeToCollection(DynamicMesh, OutCollection);
 		return EImportResult::Success;
	}

	auto& PerimiterAttribute = PerimiterAttributeDefinition.GetOrAttachAttribute(DynamicMesh);
	TArray<FPVBranchHierarchyDescription> BranchHierarchyDescriptions;
	ComputeBranchHierarchies(
		DynamicMesh,
		RootPointAttributeDefinition->GetOrAttachAttribute(DynamicMesh),
		EndPointAttributeDefinition->GetOrAttachAttribute(DynamicMesh),
		VertexScaleAttributeDefinition->GetOrAttachAttribute(DynamicMesh),
		LengthFromRootAttributeDefinition->GetOrAttachAttribute(DynamicMesh),
		NextBranchPointAttributeDefinition->GetOrAttachAttribute(DynamicMesh),
		[&](int32 VertexID) { return !PerimiterAttribute.GetValue(VertexID); },
		BranchHierarchyDescriptions
	);
	if (InParams.DebugState == EPVImportTexture2DDebugState::ComputeBranchHierarchies)
	{
		AddDynamicMeshToCollection(DynamicMesh, OutCollection);
		AddBranchHierarchiesToCollection(BranchHierarchyDescriptions, OutCollection);
		RootPointAttributeDefinition->CopyAttributeToCollection(DynamicMesh, OutCollection);
		EndPointAttributeDefinition->CopyAttributeToCollection(DynamicMesh, OutCollection);
		VertexScaleAttributeDefinition->CopyAttributeToCollection(DynamicMesh, OutCollection);
		LengthFromRootAttributeDefinition->CopyAttributeToCollection(DynamicMesh, OutCollection);
		NextBranchPointAttributeDefinition->CopyAttributeToCollection(DynamicMesh, OutCollection);

		return EImportResult::Success;
	}

	FPVPlantDescription PlantDescription;
	PlantDescription.BranchHierarchies = MoveTemp(BranchHierarchyDescriptions);

	if (!PV::Import::Helper::GenerateGrowthDataFromPlantDescription(OutCollection, PlantDescription))
	{
		return EImportResult::FailedToGenerateGrowthData;
	}

	return EImportResult::Success;
}