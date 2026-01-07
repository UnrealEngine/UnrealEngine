// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVImporter_Texture2D.h"

#include "IntVectorTypes.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/GeometryCollectionUtility.h"
#include "SpatialAlgo/PCGMarchingSquares.h"

namespace Internal
{
	using FVector2i = UE::Geometry::FVector2i;
	constexpr float DebugQuadSize = 100;

	const static FName PixelsDebugGroupName = TEXT("PixelDebug");
	const static FName PixelPositionsAttributeName = TEXT("Position");
	const static FName PixelValueAttributeName = TEXT("Value");
	const static FName CurveGroupName = TEXT("Curves");
	const static FName CurveAttributeName = TEXT("Curve");
	
	static int32 GetPixelIndex(const FVector2i& PixelCoords, int32 ImageWidth)
	{
		return PixelCoords.X + PixelCoords.Y * ImageWidth;
	}
	
	template<typename T>
	static const T& SampleImageBuffer(const TArray<T>& Buffer, const int32 Stride, const FVector2i& XYCoord)
	{
		const int32 Index = GetPixelIndex(XYCoord, Stride);
		check(Buffer.IsValidIndex(Index));
		return Buffer[Index];
	}

	static FVector2f PixelCoordToUV(const FVector2i& PixelCoord, const FVector2i& ImageSize)
	{
		const float U = PixelCoord.X / static_cast<float>(ImageSize.X - 1);
		const float V = PixelCoord.Y / static_cast<float>(ImageSize.Y - 1);
		return FVector2f(U, V);
	}

	static void AddDebugPixelValuesToCollection(FManagedArrayCollection& InOutCollection, const TArray<bool>& ImageData, const FVector2i& ImageSize)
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
				PixelPositionsAttribute[PixelIndex] = FVector3f(0, UV.X * DebugQuadSize, (1.0 - UV.Y) * DebugQuadSize);
				PixelValueAttribute[PixelIndex] = ImageData[PixelIndex];
			}
		}
	}

	static void AddDebugCurvesToCollection(FManagedArrayCollection& InOutCollection, const TArray<TArray<FVector2f>>& InCurves)
	{	
		InOutCollection.AddGroup(CurveGroupName);
		InOutCollection.AddElements(InCurves.Num(), CurveGroupName);
    	
		auto& CurveAttribute = InOutCollection.AddAttribute<TArray<FVector3f>>(CurveAttributeName, CurveGroupName);
		for (int32 i = 0; i < InCurves.Num(); i++)
		{
			const TArray<FVector2f>& Curve = InCurves[i];
			for (const FVector2f& CurvePos : Curve)
			{
				CurveAttribute[i].Emplace(0, CurvePos.X * DebugQuadSize, DebugQuadSize - (CurvePos.Y * DebugQuadSize));
			}
		}
	}

	static TSharedRef<FGeometryCollection> GenerateDebugQuad(UTexture2D& Texture2D)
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
			FTransform(FRotator::ZeroRotator, FVector::ZeroVector, FVector(Internal::DebugQuadSize)),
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

		return MeshGeomCollection.ToSharedRef();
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
};

PV::Texture2DImport::EImportResult PV::Texture2DImport::ImportGrowthDataFromTexture2D(const TObjectPtr<UTexture2D>& InSourceTexture2D,
	FManagedArrayCollection& OutCollection, const FImportOptions& InOptions)
{
	using namespace Internal;
	
	if (!InSourceTexture2D || !InSourceTexture2D->Source.IsValid())
	{
		return EImportResult::InvalidSourceTexture;
	}

	const auto ReturnWithDebugMesh = [&]()->EImportResult
	{
		const TSharedRef<FGeometryCollection> DebugMeshGeomCollection = GenerateDebugQuad(*InSourceTexture2D);

		FManagedArrayCollection MeshArrayCollection;
		DebugMeshGeomCollection->CopyTo(&OutCollection);
	
		return EImportResult::Success;
	};

	if (InOptions.DebugState == FImportOptions::EDebugState::Texture)
	{
		return ReturnWithDebugMesh();
	}

	FVector2i SampleSize = FVector2i(InOptions.SampleWidth, InOptions.SampleHeight);
	if (SampleSize.X <= 1 || SampleSize.Y <= 1)
	{
		return EImportResult::InvalidSampleSize;
	}
	
	TArray<bool> BlackAndWhiteImageData;

	SampleImage(InSourceTexture2D->Source, SampleSize, BlackAndWhiteImageData, InOptions.bInvertImage, InOptions.WhiteLevel);
	if (SampleSize.X <= 1 || SampleSize.Y <= 1)
	{
		return EImportResult::InvalidTextureSize;
	}
	
	if (InOptions.DebugState == FImportOptions::EDebugState::SampleImage)
	{
		AddDebugPixelValuesToCollection(OutCollection, BlackAndWhiteImageData, SampleSize);
		return ReturnWithDebugMesh();
	}

	TArray<TArray<FVector2f>> Curves;
	TraceImage(BlackAndWhiteImageData, SampleSize, Curves);
	if (InOptions.DebugState == FImportOptions::EDebugState::TraceImage)
	{
		AddDebugCurvesToCollection(OutCollection, Curves);
		return ReturnWithDebugMesh();
	}
	
	RemoveSmallCurves(Curves, InOptions.MinBoundsArea);
	if (InOptions.DebugState == FImportOptions::EDebugState::RemoveSmallCurves)
	{
		AddDebugCurvesToCollection(OutCollection, Curves);
		return ReturnWithDebugMesh();
	}
	
	SmoothCurves(Curves, InOptions.SmoothingIterations);
	if (InOptions.DebugState == FImportOptions::EDebugState::SmoothCurves)
	{
		AddDebugCurvesToCollection(OutCollection, Curves);
		return ReturnWithDebugMesh();
	}
	
	SimplifyCurves(Curves, InOptions.SimplificationEpsilon);
	if (InOptions.DebugState == FImportOptions::EDebugState::SimplifyCurves)
	{
		AddDebugCurvesToCollection(OutCollection, Curves);
		return ReturnWithDebugMesh();
	}
	
	return EImportResult::Success;
}
