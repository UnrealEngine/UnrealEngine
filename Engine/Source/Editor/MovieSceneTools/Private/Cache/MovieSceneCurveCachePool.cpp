// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneCurveCachePool.h"

#include "Algo/Find.h"
#include "Algo/RemoveIf.h"
#include "Async/ParallelFor.h"
#include "Cache/MovieSceneCachedCurve.h"

namespace UE::MovieSceneTools 
{ 	
	int32 GCullCachedCurves = 1; 

	static FAutoConsoleVariableRef CCullCachedCurves(
		TEXT("MovieSceneTools.CullCachedCurves"),
		UE::MovieSceneTools::GCullCachedCurves,
		TEXT("When set to true, movie scene cached curves cull draw params"),
		ECVF_Default);

	FMovieSceneCurveCachePool& FMovieSceneCurveCachePool::Get()
	{
		static TSharedRef<FMovieSceneCurveCachePool> Instance = MakeShared<FMovieSceneCurveCachePool>();
		return *Instance;
	}

	void FMovieSceneCurveCachePool::DrawCachedCurves(TWeakPtr<const FCurveEditor> WeakCurveEditor)
	{
		const TArray<TWeakPtr<IMovieSceneCachedCurve>>* CachedCurvesPtr = CurveEditorToCachedCurvesMap.Find(WeakCurveEditor);
		if (CachedCurvesPtr)
		{
			DrawCachedCurves(*CachedCurvesPtr);
			CullCachedCurves(*CachedCurvesPtr);
		}
	}

	void FMovieSceneCurveCachePool::Join(TWeakPtr<const FCurveEditor> WeakCurveEditor, const TSharedRef<IMovieSceneCachedCurve>& CachedCurve)
	{
		CurveEditorToCachedCurvesMap.FindOrAdd(WeakCurveEditor).AddUnique(CachedCurve);
	}

	void FMovieSceneCurveCachePool::Leave(const IMovieSceneCachedCurve& CachedCurve)
	{
		// Find where the curve was added
		TTuple<TWeakPtr<const FCurveEditor>, TArray<TWeakPtr<IMovieSceneCachedCurve>>>* CurveEditorToCachedCurvesPairPtr =
			Algo::FindByPredicate(CurveEditorToCachedCurvesMap, 
				[&CachedCurve](const TTuple<TWeakPtr<const FCurveEditor>, TArray<TWeakPtr<IMovieSceneCachedCurve>>>& CurveEditorToCachedCurvesPair)
				{
					return Algo::FindByPredicate(CurveEditorToCachedCurvesPair.Value,
						[&CachedCurve](const TWeakPtr<IMovieSceneCachedCurve>& OtherCachedCurve)
						{
							return 
								!OtherCachedCurve.IsValid() ||
								OtherCachedCurve.Pin().Get() == &CachedCurve;
						}) != nullptr;
				});
	
		if (CurveEditorToCachedCurvesPairPtr)
		{
			for (auto MapIt = CurveEditorToCachedCurvesMap.CreateIterator(); MapIt; ++MapIt)
			{
				// Remove the curve
				const int32 OldSize = (*CurveEditorToCachedCurvesPairPtr).Value.Num();
				const int32 NewSize = Algo::RemoveIf((*CurveEditorToCachedCurvesPairPtr).Value,
					[&CachedCurve](const TWeakPtr<IMovieSceneCachedCurve>& OtherCachedCurve)
					{
						return 
							!OtherCachedCurve.IsValid() || 
							OtherCachedCurve.Pin().Get() == &CachedCurve;
					});

				if (OldSize != NewSize)
				{
					(*CurveEditorToCachedCurvesPairPtr).Value.SetNum(NewSize);

					// Remove the curve editor if its there's no related curves anymore
					if ((*CurveEditorToCachedCurvesPairPtr).Value.IsEmpty())
					{
						MapIt.RemoveCurrent();
					}

					break;
				}
			}
		}
	}

	void FMovieSceneCurveCachePool::DrawCachedCurves(const TArray<TWeakPtr<IMovieSceneCachedCurve>>& CachedCurves) const
	{
		ParallelFor(CachedCurves.Num(),
			[CachedCurves](int32 Index)
			{
				if (const TSharedPtr<IMovieSceneCachedCurve>& CachedCurve = CachedCurves[Index].Pin())
				{
					CachedCurve->DrawCachedCurve();
				}

			}, EParallelForFlags::Unbalanced);
	}

	void FMovieSceneCurveCachePool::CullCachedCurves(const TArray<TWeakPtr<IMovieSceneCachedCurve>>& CachedCurves) const
	{
		if (GCullCachedCurves <= 0)
		{
			return;
		}

		TMap<uint32, const FCurvePointInfo*> HashToKeyMap;
		TMap<uint32, const FCurveDrawParams*> InterpolatingPointsHashToDrawParamsMap;

		// Reverse to avoid culling those curves that are drawn last resp. top-most
		TArray<TWeakPtr<IMovieSceneCachedCurve>> InverseCachedCurves = CachedCurves;
		Algo::Reverse(InverseCachedCurves);

		for (const TWeakPtr<IMovieSceneCachedCurve>& WeakCachedCurve : InverseCachedCurves)
		{
			if (!WeakCachedCurve.IsValid())
			{
				continue;
			}
			const TSharedRef<IMovieSceneCachedCurve> CachedCurve = WeakCachedCurve.Pin().ToSharedRef();

			FCurveDrawParams* DrawParamsPtr = CachedCurve->GetDrawParamsHandle().Get();
			if (!DrawParamsPtr)
			{
				continue;
			}

			for (FCurvePointInfo& Point : (*DrawParamsPtr).Points)
			{
				const uint32 PointHash = HashCombine(FMath::RoundToInt32(Point.ScreenPosition.X), FMath::RoundToInt32(Point.ScreenPosition.Y));

				// Cull keys but not tangents
				if (Point.Type == ECurvePointType::Key)
				{
					const FCurvePointInfo* const* OtherKeyPtr = HashToKeyMap.Find(PointHash);
					if (OtherKeyPtr && (*OtherKeyPtr)->LayerBias <= Point.LayerBias)
					{
						Point.bDraw = false;
					}
					else
					{
						HashToKeyMap.Add(PointHash, &Point);
					}
				}
			}

			const uint32 InterpolatingPointsHash = CachedCurve->GetInterpolatingPointsHash();
			const FCurveDrawParams** OtherDrawParamsPtrPtr = InterpolatingPointsHashToDrawParamsMap.Find(InterpolatingPointsHash);

			bool bCull = false;
			if (OtherDrawParamsPtrPtr && (*OtherDrawParamsPtrPtr)->InterpolatingPoints.Num() == (*DrawParamsPtr).InterpolatingPoints.Num())
			{
				bCull = true;

				// Test for hash collisions
				for (int32 PointIndex = 0; PointIndex < (*DrawParamsPtr).InterpolatingPoints.Num(); PointIndex++)
				{
					if (FMath::RoundToInt((*OtherDrawParamsPtrPtr)->InterpolatingPoints[PointIndex].X) != FMath::RoundToInt((*DrawParamsPtr).InterpolatingPoints[PointIndex].X) ||
						FMath::RoundToInt((*OtherDrawParamsPtrPtr)->InterpolatingPoints[PointIndex].Y) != FMath::RoundToInt((*DrawParamsPtr).InterpolatingPoints[PointIndex].Y))
					{
						bCull = false;
						break;
					}
				}
			}

			if (bCull)
			{
				(*DrawParamsPtr).bDrawInterpolatingPoints = false;
			}
			else
			{
				InterpolatingPointsHashToDrawParamsMap.Add(InterpolatingPointsHash, DrawParamsPtr);
				(*DrawParamsPtr).bDrawInterpolatingPoints = true;
			}
		}
	}
}
