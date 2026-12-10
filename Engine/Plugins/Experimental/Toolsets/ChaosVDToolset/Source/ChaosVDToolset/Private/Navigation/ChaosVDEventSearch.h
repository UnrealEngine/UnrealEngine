// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Math/Box.h"
#include "Series/ChaosVDSeriesSources.h"
#include "Templates/SharedPointer.h"

class FJsonObject;
struct FChaosVDCharacterGroundConstraint;
struct FChaosVDRecording;
struct FChaosVDSolverFrameData;

namespace UE::TraceBasedDebuggers
{
	struct FTraceSessionDescriptor;
}

/** Finds the frames where a value changes in a given way, such as a Mover movement mode going from Walking to Falling. */
namespace UE::ChaosVDToolset::Navigation
{
	enum class EEventKind : uint8
	{
		/** The value differs from the previous frame's. FromValue and ToValue narrow it when set. */
		Changes,

		/** A number goes from at or below Threshold to above it. */
		CrossesAbove,

		/** A number goes from at or above Threshold to below it. */
		CrossesBelow
	};

	struct FEventQuery
	{
		/** Full path, as listed by CvdDescribeData. */
		FString Path;

		EEventKind Kind = EEventKind::Changes;

		/** For Changes: the value before the event. Empty matches any value. */
		FString FromValue;

		/** For Changes: the value after the event. Empty matches any value. */
		FString ToValue;

		/** For CrossesAbove and CrossesBelow. */
		double Threshold = 0.0;

		/** Resimulated frames are skipped unless this is set, so events describe forward prediction. */
		bool bIncludeResim = false;

		/** Events returned inline. <= 0 returns all. */
		int32 MaxEvents = 20;
	};

	/**
	 * @return {"bComplete", "Path", "EventCount", "bTruncated", "Events": [{"SolverFrame", "ServerFrame", "bResim", "Before", "After"}]}
	 *         or {"Error"} when the solver does not exist or the path never resolves in the range.
	 */
	TSharedRef<FJsonObject> FindEvents(FChaosVDRecording& Recording, const Series::FWalkRequest& Request, const FEventQuery& Query, bool bComplete);

	/** The ground constraint recorded in a frame for a character particle, or null when it has none. */
	TSharedPtr<FChaosVDCharacterGroundConstraint> FindCharacterGroundConstraint(const FChaosVDSolverFrameData& FrameData, int32 CharacterParticleIndex);

	/** Whether the trace sessions open in a CVD window are exactly the recording file at FilePath. */
	bool SessionsShowFile(TConstArrayView<UE::TraceBasedDebuggers::FTraceSessionDescriptor> Sessions, const FString& FilePath);

	/** Whether the CVD window has loaded enough of a recording to navigate to a solver frame. CVD jumps every track to the
	 * first game frame once one arrives, so navigating before that would be undone.
	 * @param SolverTrackMaxFrames  Frames on the window's solver track, or INDEX_NONE when it has none yet.
	 * @param GameTrackMaxFrames    Frames on the window's game track, or INDEX_NONE when it has none yet. */
	bool IsViewerReadyForFrame(int32 SolverTrackMaxFrames, int32 Frame, int32 GameTrackMaxFrames);

	/** Whether the CVD window can never show a recording's particles: CVD adds solvers to its scene from game frames, so a
	 * fully analyzed recording without game frames shows none. */
	bool RecordingCannotShowInViewer(int32 RecordingGameFrames, bool bAnalysisComplete);

	/** Camera position that looks along ViewDirection at the center of Bounds and keeps all of Bounds in view. */
	FVector ComputeFramingLocation(const FBox& Bounds, const FVector& ViewDirection, double FovDegrees);
}
