// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "GameplayCameras.h"

#if UE_GAMEPLAY_CAMERAS_TRACE

#include "TraceServices/Containers/Timelines.h"

struct FGameplayCameraRecordedEvaluation;

namespace UE::Cameras
{
	class FCameraDebugBlock;
	struct FCameraSystemTraceFrameData;
}

/**
 * The recorded camera evaluation helpers of UGameplayCamerasEditorSubsystem, which work on a timeline rather than the
 * Rewind Debugger's session so that tests can give them one.
 */
namespace UE::Cameras::Private
{
	/** The evaluations of a camera evaluation timeline whose recording time is in [StartTime, EndTime], in trace order. Raises for an empty timeline. */
	TArray<FGameplayCameraRecordedEvaluation> GetCameraEvaluations(const TraceServices::ITimeline<FCameraSystemTraceFrameData>& Timeline, const double StartTime, const double EndTime);

	/**
	 * The evaluation of a camera system traced at TraceTime, or null after raising a scripting error. The result points into
	 * the timeline's storage, as TPointTimeline hands out, so it is valid while the session's read scope is held.
	 */
	const FCameraSystemTraceFrameData* FindCameraEvaluation(const TraceServices::ITimeline<FCameraSystemTraceFrameData>& Timeline, const double TraceTime, const int32 CameraSystemId);

	/**
	 * The text a tree of camera debug blocks shows in the camera debug view, for the given debug categories (all known ones when
	 * empty). Raises, and returns an empty string, for an unknown category.
	 */
	FString GetCameraDebugBlockText(FCameraDebugBlock& RootBlock, const TArray<FString>& Categories);
}

#endif  // UE_GAMEPLAY_CAMERAS_TRACE
