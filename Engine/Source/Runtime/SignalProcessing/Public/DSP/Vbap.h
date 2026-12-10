// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"

namespace Audio
{
	// Generic panner interface.
	struct IDiscretePanner
	{
		virtual ~IDiscretePanner() = default;
		struct FSpeaker
		{
												// Listener relative in degrees
			float AzimuthDegrees = 0.0f;		// -180 - 180.  (0 forward).
			float ElevationDegrees = 0.0f;		// -180 - 180.  (0 ground).
			FName ChannelID = {};				// Unique id of speaker.
			int32 ChannelIndex = INDEX_NONE;	// Index in the format. 
		};
		struct FInputParams
		{
												// Listener relative in degrees
			float AzimuthDegrees=0.0f;			// -180 - 180.  (0 forward).
			float ElevationDegrees=0.0f;		// -180 - 180.  (0 ground).
			bool bAllowAzimuthMirroring = false;// Optionally mirror the azimuth into the northern hemisphere.
												// in the case where there's no speaker data defined in the south.
		};
		struct FPanResult
		{
			FName ChannelID={};					// Unique ID of the Speaker Name.
			int32 ChannelIndex=INDEX_NONE;		// Index in the speaker in format. 
			float Gain=0.0f;
		};
		struct FOutputParams
		{
			// Pair-wise panners (FVBap2D) only ever fill 2-3 entries, but global-support panners
			// (FSpcap2D) emit a result per active speaker, so size the inline buffer to the speaker
			// worst case to keep ComputeGains heap-allocation-free.
			static constexpr int32 MaxResults = 16;
			TArray<FPanResult, TInlineAllocator<MaxResults>> Results;
			void Reset() { Results.Empty(); }
		};
		virtual bool ComputeGains(const FInputParams& InParams, FOutputParams& OutResults) const = 0;

		static FVector3f SphericalToUnitCartesian(const float InAzimuth, const float InElevation);
	};
	
	class FVBap2D final : public IDiscretePanner
	{
	public:
		SIGNALPROCESSING_API explicit FVBap2D(const TArray<FSpeaker>& InSpeaker);
		virtual ~FVBap2D() override = default;
		virtual bool ComputeGains(const FInputParams& InParams, FOutputParams& OutResults) const override;
	private:

		struct FSpan 
		{
			FSpeaker A;		// Start.
			FSpeaker B;		// End
			FVector2f DirA;
			FVector2f DirB;
		};
		TArray<FSpan> Spans;
		float MaxAzimuth = TNumericLimits<float>::Lowest();
		float MinAzimuth = TNumericLimits<float>::Max();		
		
		void BuildSpans(const TArray<FSpeaker>& InSpeakers);
		int32 FindBestSpan(const float InAzimuthDegrees) const;
	};

	// Triplet-wise VBAP over the speaker directions on the unit sphere, for layouts with height (e.g. 7.1.4).
	// Results list only speakers with a non-zero gain. Layouts with no elevated speaker are panned by FVBap2D.
	class FVBap3D final : public IDiscretePanner
	{
	public:
		SIGNALPROCESSING_API explicit FVBap3D(const TArray<FSpeaker>& InSpeakers);
		virtual ~FVBap3D() override = default;
		SIGNALPROCESSING_API virtual bool ComputeGains(const FInputParams& InParams, FOutputParams& OutResults) const override;

		// Number of speaker triplets the layout was split into; zero when panning falls back to FVBap2D or the nearest speaker.
		int32 NumTriplets() const
		{
			return Triplets.Num();
		}

		// Number of virtual speakers added to close holes in the layout (a floor or ceiling pole counts as one).
		int32 NumGapFillers() const
		{
			return NumHullSpeakers - NumRealSpeakers;
		}

	private:
		struct FTriplet
		{
			int32 Speakers[3] = { INDEX_NONE, INDEX_NONE, INDEX_NONE };

			// Inverse of the matrix whose rows are the three speaker directions: it turns a source direction into gains.
			FMatrix44f Inverse;
		};

		// A gap filler closes a hole in the hull, a pole under a ring for one; a centroid splits a face of four or
		// more coplanar speakers evenly. Neither is output: its power goes to the real speakers it neighbors.
		struct FVirtualSpeaker
		{
			TArray<int32> Neighbors;
			bool bIsGapFiller = false;
		};

		// Real speakers, then gap fillers up to NumHullSpeakers, then the centroids BuildTriplets adds.
		TArray<FSpeaker> Speakers;
		TArray<FVector3f> Directions;
		TArray<FVirtualSpeaker> VirtualSpeakers;
		int32 NumRealSpeakers = 0;
		int32 NumHullSpeakers = 0;

		TArray<FTriplet> Triplets;

		// The triplets each cell of a cube map around the listener overlaps, so a lookup tests a few rather than all of
		// them. Cell C's are CellTriplets[CellStarts[C]] up to CellTriplets[CellStarts[C + 1]].
		TArray<int32> CellStarts;
		TArray<int32> CellTriplets;

		TOptional<FVBap2D> Fallback2D;

		// No speaker behind the listener, so mirroring may fold a rear source onto the front.
		bool bIsFrontOnly = true;

		void AddVirtualSpeaker(const FVector3f& InDirection, const bool bInIsGapFiller);
		void BuildTriplets();
		void BuildLookup();
		void CloseGaps();

		// Index of the first triplet containing InSource, or the one it is least outside of; INDEX_NONE if there are none.
		int32 FindTriplet(const FVector3f& InSource, FVector3f& OutGains) const;
		bool IsInsideAnyTriplet(const FVector3f& InSource) const;
	};
}
