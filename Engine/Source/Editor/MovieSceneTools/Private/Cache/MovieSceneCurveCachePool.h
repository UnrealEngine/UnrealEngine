// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ICurveEditorCurveCachePool.h"

class FCurveEditor;
namespace UE::CurveEditor { struct FCurveDrawParamsHandle; }

namespace UE::MovieSceneTools
{
	/** Interface for a cached curve in the curve cache pool */
	class IMovieSceneCachedCurve
		: public TSharedFromThis<IMovieSceneCachedCurve>
	{
	public:
		IMovieSceneCachedCurve() = default;
		virtual ~IMovieSceneCachedCurve() = default;

		/** Returns the curve model ID that corresponds to this curve */
		virtual const FCurveModelID& GetID() const = 0;

		/** Draws the cached curve */
		virtual void DrawCachedCurve() = 0;

		/** Returns a hash of the currently visible interpolated points */
		virtual uint32 GetInterpolatingPointsHash() const = 0;

		/** Returns a handle to the actual draw params */
		virtual const UE::CurveEditor::FCurveDrawParamsHandle& GetDrawParamsHandle() const = 0;
	};

	/** A pool of cached curves in a curve editor */
	class FMovieSceneCurveCachePool
		: public UE::CurveEditor::ICurveEditorCurveCachePool
		, public TSharedFromThis<FMovieSceneCurveCachePool>
	{
	public:
		virtual ~FMovieSceneCurveCachePool() = default;

		static FMovieSceneCurveCachePool& Get();

		// ICurveEditorCurveCachePool Interface
		virtual void DrawCachedCurves(TWeakPtr<const FCurveEditor> WeakCurveEditor) override;
		//~ICurveEditorCurveCachePool Interface

		/** Lets a cached curve join the cache pool. Curves that joined should also leave */
		void Join(TWeakPtr<const FCurveEditor> WeakCurveEditor, const TSharedRef<IMovieSceneCachedCurve>& CachedCurve);

		/** Lets a cached curve leave the cache pool */
		void Leave(const IMovieSceneCachedCurve& CachedCurve);

	private:
		/** Lets cached curves draw to their draw params */
		void DrawCachedCurves(const TArray<TSharedPtr<IMovieSceneCachedCurve>>& CachedCurves) const;

		/** Culls cached curves */
		void CullCachedCurves(const TArray<TSharedPtr<IMovieSceneCachedCurve>>& CachedCurves) const;

		/** Cached curves per curve editor */
		TMap<TWeakPtr<const FCurveEditor>, TArray<TSharedPtr<IMovieSceneCachedCurve>>> CurveEditorToCachedCurvesMap;
	};
}
