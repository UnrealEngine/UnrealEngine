// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GameplayCamerasEditorSubsystem.h"

#include "Misc/EngineVersionComparison.h"

// Matches the header: script access needs ToolsetCore and AssetScriptingUtils, which are new in 6.0.
#if UE_VERSION_NEWER_THAN_OR_EQUAL(6,0,0)

#include "GameplayCameras.h"
#include "GameplayCamerasEditorSubsystemScripting.h"

#if UE_GAMEPLAY_CAMERAS_TRACE

#include "Algo/Sort.h"
#include "Containers/Set.h"
#include "Debug/CameraDebugBlock.h"
#include "Debug/CameraDebugBlockStorage.h"
#include "Debug/CameraDebugRenderer.h"
#include "Debug/CameraSystemTrace.h"
#include "Debug/CategoryTitleDebugBlock.h"
#include "GameplayCamerasEditorRecordingHelpers.h"
#include "IGameplayCamerasEditorModule.h"
#include "IRewindDebugger.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/StringBuilder.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Trace/CameraSystemTraceProvider.h"
#include "TraceServices/Model/AnalysisSession.h"

namespace UE::Cameras::Private::Recordings
{
	/** The Rewind Debugger's analysis session, or null after raising a scripting error. */
	TSharedPtr<const TraceServices::IAnalysisSession> GetRewindDebuggerSession()
	{
		IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();
		TSharedPtr<const TraceServices::IAnalysisSession> Session = RewindDebugger ? RewindDebugger->GetAnalysisSessionAsShared() : nullptr;
		if (!Session)
		{
			RaiseScriptingError(TEXT("The Rewind Debugger has no recording or opened trace; record one first"));
		}
		return Session;
	}

	/** The session's camera evaluation timeline, or null after raising a scripting error. Hold a read scope on the session. */
	const FCameraSystemTraceTimeline* GetCameraSystemTimeline(const TraceServices::IAnalysisSession& Session)
	{
		const FCameraSystemTraceProvider* Provider = Session.ReadProvider<FCameraSystemTraceProvider>(FCameraSystemTraceProvider::ProviderName);
		const FCameraSystemTraceTimeline* Timeline = Provider ? Provider->GetTimeline() : nullptr;
		if (!Timeline)
		{
			RaiseScriptingError(TEXT("The Rewind Debugger's recording has no camera system trace"));
			return nullptr;
		}
		return Timeline;
	}

	bool CheckTimelineHasEvaluations(const FCameraSystemTraceTimeline& Timeline)
	{
		if (Timeline.GetEventCount() == 0)
		{
			RaiseScriptingError(TEXT("The Rewind Debugger's recording has no camera evaluations. Camera systems are only recorded "
				"while they are drawn in a viewport, and only when the trace has the CameraSystem channel"));
			return false;
		}
		return true;
	}

	void GatherDebugCategories(FCameraDebugBlock& Block, TSet<FString>& OutCategories)
	{
		const FCategoryTitleDebugBlock* CategoryBlock = Block.CastThis<FCategoryTitleDebugBlock>();
		if (CategoryBlock && !CategoryBlock->Category.IsEmpty())
		{
			OutCategories.Add(CategoryBlock->Category);
		}
		for (FCameraDebugBlock* Attachment : Block.GetAttachments())
		{
			GatherDebugCategories(*Attachment, OutCategories);
		}
		for (FCameraDebugBlock* Child : Block.GetChildren())
		{
			GatherDebugCategories(*Child, OutCategories);
		}
	}
}

namespace UE::Cameras::Private
{
	TArray<FGameplayCameraRecordedEvaluation> GetCameraEvaluations(const FCameraSystemTraceTimeline& Timeline, const double StartTime, const double EndTime)
	{
		TArray<FGameplayCameraRecordedEvaluation> Evaluations;
		if (!Recordings::CheckTimelineHasEvaluations(Timeline))
		{
			return Evaluations;
		}

		// RecordingTime is not the timeline's key, so every event is visited.
		Timeline.EnumerateEvents(TNumericLimits<double>::Lowest(), TNumericLimits<double>::Max(),
			[StartTime, EndTime, &Evaluations](const double TraceTime, const double InEndTime, const uint32 InDepth, const FCameraSystemTraceFrameData& FrameData)
			{
				if (FrameData.RecordingTime >= StartTime && FrameData.RecordingTime <= EndTime)
				{
					FGameplayCameraRecordedEvaluation& Evaluation = Evaluations.AddDefaulted_GetRef();
					Evaluation.RecordingTime = FrameData.RecordingTime;
					Evaluation.TraceTime = TraceTime;
					Evaluation.CameraSystemId = FrameData.CameraSystemID;
					Evaluation.Location = FrameData.EvaluatedLocation;
					Evaluation.Rotation = FrameData.EvaluatedRotation;
					Evaluation.FieldOfView = FrameData.EvaluatedFieldOfView;
				}
				return TraceServices::EEventEnumerate::Continue;
			});
		return Evaluations;
	}

	const FCameraSystemTraceFrameData* FindCameraEvaluation(const FCameraSystemTraceTimeline& Timeline, const double TraceTime, const int32 CameraSystemId)
	{
		if (!Recordings::CheckTimelineHasEvaluations(Timeline))
		{
			return nullptr;
		}

		// The timeline can also enumerate the events next to the range, so the time is matched exactly here.
		const FCameraSystemTraceFrameData* FoundFrameData = nullptr;
		Timeline.EnumerateEvents(TraceTime, TraceTime,
			[TraceTime, CameraSystemId, &FoundFrameData](const double InStartTime, const double InEndTime, const uint32 InDepth, const FCameraSystemTraceFrameData& FrameData)
			{
				if (InStartTime == TraceTime && FrameData.CameraSystemID == CameraSystemId)
				{
					FoundFrameData = &FrameData;
					return TraceServices::EEventEnumerate::Stop;
				}
				return TraceServices::EEventEnumerate::Continue;
			});

		if (!FoundFrameData)
		{
			RaiseScriptingError(FString::Printf(TEXT("The recording has no evaluation of camera system %d at trace time %f; "
				"use a TraceTime and CameraSystemId from GetRecordedCameraEvaluations"), CameraSystemId, TraceTime));
		}
		return FoundFrameData;
	}

	FString GetCameraDebugBlockText(FCameraDebugBlock& RootBlock, const TArray<FString>& Categories)
	{
		// The categories the camera debugger offers, and any other category a title block of this evaluation names.
		TSet<FString> KnownCategories;
		TArray<FCameraDebugCategoryInfo> RegisteredCategories;
		IGameplayCamerasEditorModule::Get().GetRegisteredDebugCategories(RegisteredCategories);
		for (const FCameraDebugCategoryInfo& RegisteredCategory : RegisteredCategories)
		{
			KnownCategories.Add(RegisteredCategory.Name);
		}
		Recordings::GatherDebugCategories(RootBlock, KnownCategories);

		FCameraDebugBlockDrawParams DrawParams;
		for (const FString& Category : Categories)
		{
			if (!KnownCategories.Contains(Category))
			{
				TArray<FString> SortedCategories = KnownCategories.Array();
				Algo::Sort(SortedCategories);
				RaiseScriptingError(FString::Printf(TEXT("'%s' is not a camera debug category; use one of: %s"),
					*Category, *FString::Join(SortedCategories, TEXT(", "))));
				return FString();
			}
			DrawParams.ActiveCategories.Add(Category);
		}
		if (Categories.IsEmpty())
		{
			DrawParams.ActiveCategories = MoveTemp(KnownCategories);
		}

		// FRootCameraDebugBlock::RootDebugDraw would apply the debug view's console variables, which a script call ignores.
		// The root block draws nothing itself, so drawing its children is all the debug view draws.
		TStringBuilder<4096> Text;
		{
			FCameraDebugRenderer Renderer(Text);
			RootBlock.DebugDraw(DrawParams, Renderer);
		}
		return FString(Text.ToView());
	}
}

#endif  // UE_GAMEPLAY_CAMERAS_TRACE

TArray<FGameplayCameraRecordedEvaluation> UGameplayCamerasEditorSubsystem::GetRecordedCameraEvaluations(const double StartTime, const double EndTime)
{
	using namespace UE::Cameras::Private;

#if UE_GAMEPLAY_CAMERAS_TRACE
	if (FMath::IsNaN(StartTime) || FMath::IsNaN(EndTime))
	{
		RaiseScriptingError(TEXT("StartTime and EndTime must be numbers, not NaN"));
		return {};
	}
	if (StartTime > EndTime)
	{
		RaiseScriptingError(FString::Printf(TEXT("StartTime (%f) is after EndTime (%f)"), StartTime, EndTime));
		return {};
	}

	const TSharedPtr<const TraceServices::IAnalysisSession> Session = Recordings::GetRewindDebuggerSession();
	if (!Session)
	{
		return {};
	}

	TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session);
	const UE::Cameras::FCameraSystemTraceTimeline* Timeline = Recordings::GetCameraSystemTimeline(*Session);
	if (!Timeline)
	{
		return {};
	}
	return GetCameraEvaluations(*Timeline, StartTime, EndTime);
#else
	RaiseScriptingError(TEXT("Camera system tracing is compiled out of this build"));
	return {};
#endif  // UE_GAMEPLAY_CAMERAS_TRACE
}

FString UGameplayCamerasEditorSubsystem::GetRecordedCameraEvaluationDetails(const double TraceTime, const int32 CameraSystemId, const TArray<FString>& Categories)
{
	using namespace UE::Cameras::Private;

#if UE_GAMEPLAY_CAMERAS_TRACE
	const TSharedPtr<const TraceServices::IAnalysisSession> Session = Recordings::GetRewindDebuggerSession();
	if (!Session)
	{
		return FString();
	}

	TArray<uint8> SerializedBlocks;
	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session);
		const UE::Cameras::FCameraSystemTraceTimeline* Timeline = Recordings::GetCameraSystemTimeline(*Session);
		if (!Timeline)
		{
			return FString();
		}
		const UE::Cameras::FCameraSystemTraceFrameData* FrameData = FindCameraEvaluation(*Timeline, TraceTime, CameraSystemId);
		if (!FrameData)
		{
			return FString();
		}
		SerializedBlocks = FrameData->SerializedBlocks;
	}

	UE::Cameras::FCameraDebugBlockStorage DebugBlockStorage;
	UE::Cameras::FCameraDebugBlock* RootBlock = UE::Cameras::FCameraSystemTrace::ReadEvaluationTrace(MoveTemp(SerializedBlocks), DebugBlockStorage);
	if (!RootBlock)
	{
		RaiseScriptingError(TEXT("The recorded camera evaluation could not be read; it may come from a build with camera debug "
			"block types this editor doesn't have. The output log says why"));
		return FString();
	}
	return GetCameraDebugBlockText(*RootBlock, Categories);
#else
	RaiseScriptingError(TEXT("Camera system tracing is compiled out of this build"));
	return FString();
#endif  // UE_GAMEPLAY_CAMERAS_TRACE
}

#endif  // >=6.0.0
