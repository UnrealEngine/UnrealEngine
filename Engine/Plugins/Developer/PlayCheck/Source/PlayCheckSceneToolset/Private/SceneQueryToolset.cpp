// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneQueryToolset.h"
#include "Engine/World.h"
#include "PlayCheckSceneRecorder.h"
#include "PlayCheckSceneSnapshot.h"
#include "PlayCheckToolError.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SceneQueryToolset)

namespace UE::PlayCheckSceneToolset
{
namespace
{
	UWorld* RequireWorld(const FString& World)
	{
		TValueOrError<UWorld*, FString> Resolved = UE::PlayCheckScene::ResolveWorld(World);
		if (Resolved.HasError())
		{
			RaiseToolError(Resolved.GetError());
			return nullptr;
		}
		return Resolved.GetValue();
	}

	UPlayCheckSceneRecorder* RequireRecorder(const FString& World)
	{
		UWorld* const Resolved = RequireWorld(World);
		if (Resolved == nullptr)
		{
			return nullptr;
		}
		UPlayCheckSceneRecorder* const Recorder = Resolved->GetSubsystem<UPlayCheckSceneRecorder>();
		if (Recorder == nullptr)
		{
			RaiseToolError(FString::Printf(TEXT("World '%s' cannot record: only PIE and game worlds can. Start play first."), *Resolved->GetName()));
		}
		return Recorder;
	}

	template <typename ValueType>
	ValueType ValueOrToolError(TValueOrError<ValueType, FString>&& Result)
	{
		if (Result.HasError())
		{
			RaiseToolError(Result.GetError());
			return ValueType();
		}
		return Result.StealValue();
	}
}
}

FPlayCheckSceneSnapshot USceneQueryToolset::GetSceneSnapshot(TOptional<TArray<TSubclassOf<AActor>>> Classes, TOptional<TArray<FName>> Tags,
	TOptional<TArray<FString>> Properties, const EPlayCheckSceneDetail Detail, const FString& Subject, const double Radius, const FString& NamePattern, const int32 MaxActors,
	const bool bIncludeEnvironment, const bool bBearingFromView, const FString& World)
{
	UWorld* const Resolved = UE::PlayCheckSceneToolset::RequireWorld(World);
	if (Resolved == nullptr)
	{
		return FPlayCheckSceneSnapshot();
	}
	FPlayCheckSceneQuery Query;
	Query.Detail = Detail;
	Query.Subject = Subject;
	Query.Radius = Radius;
	Query.Classes = Classes.Get({});
	Query.Tags = Tags.Get({});
	Query.Properties = Properties.Get({});
	Query.NamePattern = NamePattern.TrimStartAndEnd();
	Query.MaxActors = MaxActors;
	Query.bIncludeEnvironment = bIncludeEnvironment;
	Query.bBearingFromView = bBearingFromView;
	return UE::PlayCheckSceneToolset::ValueOrToolError(UE::PlayCheckScene::TakeSnapshot(*Resolved, Query));
}

TArray<FPlayCheckSceneWorldInfo> USceneQueryToolset::ListSceneWorlds()
{
	return UE::PlayCheckScene::DescribeWorlds();
}

FPlayCheckSceneRecordingStatus USceneQueryToolset::StartSceneRecording(TOptional<TArray<TSubclassOf<AActor>>> Classes, TOptional<TArray<FName>> Tags,
	TOptional<TArray<FString>> Properties, const FString& NamePattern, const FString& Subject, const int32 EveryNFrames, const bool bWriteJsonLines, const bool bIncludeEnvironment,
	const FString& Name, const FString& World, const bool bCaptureLogs, const EPlayCheckSceneLogVerbosity LogVerbosity, const FString& LogCategories)
{
	UPlayCheckSceneRecorder* const Recorder = UE::PlayCheckSceneToolset::RequireRecorder(World);
	if (Recorder == nullptr)
	{
		return FPlayCheckSceneRecordingStatus();
	}
	FPlayCheckSceneRecordOptions Options;
	Options.Classes = Classes.Get({});
	Options.Tags = Tags.Get({});
	Options.Properties = Properties.Get({});
	Options.NamePattern = NamePattern.TrimStartAndEnd();
	Options.Subject = Subject;
	Options.EveryNFrames = EveryNFrames;
	Options.bWriteJsonLines = bWriteJsonLines;
	Options.bIncludeEnvironment = bIncludeEnvironment;
	Options.bCaptureLogs = bCaptureLogs;
	Options.LogVerbosity = LogVerbosity;
	Options.LogCategories = LogCategories.TrimStartAndEnd();
	Options.Name = Name;
	return UE::PlayCheckSceneToolset::ValueOrToolError(Recorder->StartRecording(Options));
}

FPlayCheckSceneRecordingStatus USceneQueryToolset::StopSceneRecording(const FString& World)
{
	UPlayCheckSceneRecorder* const Recorder = UE::PlayCheckSceneToolset::RequireRecorder(World);
	return Recorder != nullptr ? UE::PlayCheckSceneToolset::ValueOrToolError(Recorder->StopRecording()) : FPlayCheckSceneRecordingStatus();
}

FPlayCheckSceneRecordingStatus USceneQueryToolset::GetSceneRecordingStatus(const FString& World)
{
	UPlayCheckSceneRecorder* const Recorder = UE::PlayCheckSceneToolset::RequireRecorder(World);
	return Recorder != nullptr ? Recorder->GetStatus() : FPlayCheckSceneRecordingStatus();
}

FPlayCheckSceneFrames USceneQueryToolset::GetRecordedFrames(TOptional<int64> FromFrame, TOptional<int64> ToFrame, const int32 Every,
	const FString& NamePattern, const int32 MaxFrames, const FString& World)
{
	UPlayCheckSceneRecorder* const Recorder = UE::PlayCheckSceneToolset::RequireRecorder(World);
	return Recorder != nullptr
		? UE::PlayCheckSceneToolset::ValueOrToolError(Recorder->GetFrames(FromFrame, ToFrame, Every, NamePattern.TrimStartAndEnd(), MaxFrames))
		: FPlayCheckSceneFrames();
}

FPlayCheckSceneLogs USceneQueryToolset::GetRecordedLogs(TOptional<int64> FromFrame, TOptional<int64> ToFrame, const FString& CategoryPattern,
	const FString& TextPattern, const EPlayCheckSceneLogVerbosity Verbosity, const int32 MaxLines, const FString& World)
{
	UPlayCheckSceneRecorder* const Recorder = UE::PlayCheckSceneToolset::RequireRecorder(World);
	return Recorder != nullptr
		? UE::PlayCheckSceneToolset::ValueOrToolError(Recorder->GetLogs(FromFrame, ToFrame, CategoryPattern.TrimStartAndEnd(), TextPattern.TrimStartAndEnd(), Verbosity, MaxLines))
		: FPlayCheckSceneLogs();
}

FPlayCheckSceneTimeline USceneQueryToolset::GetSceneTimeline(const TArray<FString>& RecordingPaths, TOptional<int64> FromServerTimeMs,
	TOptional<int64> ToServerTimeMs, const FString& CategoryPattern, const FString& TextPattern, const EPlayCheckSceneLogVerbosity Verbosity, const int32 MaxLines)
{
	return UE::PlayCheckSceneToolset::ValueOrToolError(UE::PlayCheckScene::MergeRecordingLogs(RecordingPaths, FromServerTimeMs, ToServerTimeMs,
		CategoryPattern.TrimStartAndEnd(), TextPattern.TrimStartAndEnd(), Verbosity, MaxLines));
}
