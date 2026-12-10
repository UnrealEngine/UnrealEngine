// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SceneQueryToolset.h"
#include "Engine/World.h"
#include "PlayCheckSceneCompare.h"
#include "PlayCheckSceneRecorder.h"
#include "PlayCheckSceneSnapshot.h"
#include "PlayCheckSceneTrace.h"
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
	const bool bIncludeEnvironment, const bool bBearingFromView, const FString& World, const bool bIncludeEffects, const FString& EffectPattern)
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
	Query.bIncludeEffects = bIncludeEffects;
	Query.EffectPattern = EffectPattern.TrimStartAndEnd();
	return UE::PlayCheckSceneToolset::ValueOrToolError(UE::PlayCheckScene::TakeSnapshot(*Resolved, Query));
}

FPlayCheckSceneComparison USceneQueryToolset::CompareWorlds(TOptional<TArray<TSubclassOf<AActor>>> Classes, TOptional<TArray<FName>> Tags, TOptional<TArray<FString>> Properties,
	TOptional<TArray<FString>> Worlds, TOptional<TArray<FString>> Collections, const FString& NamePattern, const bool bOnlyDifferences, const bool bIncludeEffects,
	const FString& EffectPattern, const bool bIncludeEnvironment, const int32 MaxActors)
{
	FPlayCheckSceneCompareQuery Query;
	Query.Classes = Classes.Get({});
	Query.Tags = Tags.Get({});
	Query.Properties = Properties.Get({});
	Query.Worlds = Worlds.Get({});
	Query.Collections = Collections.Get({});
	Query.NamePattern = NamePattern.TrimStartAndEnd();
	Query.bOnlyDifferences = bOnlyDifferences;
	Query.bIncludeEffects = bIncludeEffects;
	Query.EffectPattern = EffectPattern.TrimStartAndEnd();
	Query.bIncludeEnvironment = bIncludeEnvironment;
	Query.MaxActors = MaxActors;
	return UE::PlayCheckSceneToolset::ValueOrToolError(UE::PlayCheckScene::CompareWorlds(Query));
}

FPlayCheckSceneCollectionValues USceneQueryToolset::GetMaterialCollection(const FString& Collection, const FString& World)
{
	UWorld* const Resolved = UE::PlayCheckSceneToolset::RequireWorld(World);
	return Resolved != nullptr ? UE::PlayCheckSceneToolset::ValueOrToolError(UE::PlayCheckScene::ReadMaterialCollection(*Resolved, Collection)) : FPlayCheckSceneCollectionValues();
}

TArray<FPlayCheckSceneWorldInfo> USceneQueryToolset::ListSceneWorlds()
{
	return UE::PlayCheckScene::DescribeWorlds();
}

FPlayCheckSceneTrace USceneQueryToolset::TraceScene(const FString& From, const FString& To, TOptional<FVector> Direction, const double Distance, const double Radius,
	const ECollisionChannel Channel, const bool bAllHits, const bool bTraceComplex, const int32 MaxHits, const FString& World)
{
	UWorld* const Resolved = UE::PlayCheckSceneToolset::RequireWorld(World);
	if (Resolved == nullptr)
	{
		return FPlayCheckSceneTrace();
	}
	FPlayCheckSceneTraceQuery Query;
	Query.From = From.TrimStartAndEnd().IsEmpty() ? FString(TEXT("player")) : From.TrimStartAndEnd();
	Query.To = To.TrimStartAndEnd();
	Query.Direction = Direction.Get(FVector::ZeroVector);
	Query.Distance = Distance;
	Query.Radius = Radius;
	Query.Channel = Channel;
	Query.bAllHits = bAllHits;
	Query.bTraceComplex = bTraceComplex;
	Query.MaxHits = MaxHits;
	return UE::PlayCheckSceneToolset::ValueOrToolError(UE::PlayCheckScene::TraceScene(*Resolved, Query));
}

FPlayCheckSceneSight USceneQueryToolset::CheckLineOfSight(const FString& From, TOptional<TArray<TSubclassOf<AActor>>> Classes, TOptional<TArray<FName>> Tags,
	const FString& NamePattern, const double Radius, const int32 MaxTargets, const ECollisionChannel Channel, const bool bIncludeEnvironment, const bool bTraceComplex,
	const FString& World, const bool bIgnoreOtherTargets)
{
	UWorld* const Resolved = UE::PlayCheckSceneToolset::RequireWorld(World);
	if (Resolved == nullptr)
	{
		return FPlayCheckSceneSight();
	}
	FPlayCheckSceneSightQuery Query;
	Query.From = From.TrimStartAndEnd().IsEmpty() ? FString(TEXT("player")) : From.TrimStartAndEnd();
	Query.Classes = Classes.Get({});
	Query.Tags = Tags.Get({});
	Query.NamePattern = NamePattern.TrimStartAndEnd();
	Query.Radius = Radius;
	Query.MaxTargets = MaxTargets;
	Query.Channel = Channel;
	Query.bIncludeEnvironment = bIncludeEnvironment;
	Query.bTraceComplex = bTraceComplex;
	Query.bIgnoreOtherTargets = bIgnoreOtherTargets;
	return UE::PlayCheckSceneToolset::ValueOrToolError(UE::PlayCheckScene::CheckLineOfSight(*Resolved, Query));
}

FPlayCheckSceneGround USceneQueryToolset::ProbeGround(const FString& Subject, TOptional<TArray<TSubclassOf<AActor>>> Classes, TOptional<TArray<FName>> Tags,
	const FString& NamePattern, const double MaxDepth, const double GroundedTolerance, const ECollisionChannel Channel, const int32 MaxActors, const FString& World)
{
	UWorld* const Resolved = UE::PlayCheckSceneToolset::RequireWorld(World);
	if (Resolved == nullptr)
	{
		return FPlayCheckSceneGround();
	}
	FPlayCheckSceneGroundQuery Query;
	Query.Subject = Subject.TrimStartAndEnd().IsEmpty() ? FString(TEXT("player")) : Subject.TrimStartAndEnd();
	Query.Classes = Classes.Get({});
	Query.Tags = Tags.Get({});
	Query.NamePattern = NamePattern.TrimStartAndEnd();
	Query.MaxDepth = MaxDepth;
	Query.GroundedTolerance = GroundedTolerance;
	Query.Channel = Channel;
	Query.MaxActors = MaxActors;
	return UE::PlayCheckSceneToolset::ValueOrToolError(UE::PlayCheckScene::ProbeGround(*Resolved, Query));
}

FPlayCheckSceneOverlap USceneQueryToolset::OverlapScene(const FString& Center, const EPlayCheckSceneOverlapShape Shape, const double Radius, TOptional<FVector> Extent,
	const double HalfHeight, TOptional<TArray<TSubclassOf<AActor>>> Classes, TOptional<TArray<FName>> Tags, const FString& NamePattern, const bool bCheckLineOfSight,
	const ECollisionChannel SightChannel, const bool bIncludeCenterActor, const bool bIncludeEnvironment, const int32 MaxActors, const FString& World,
	const bool bIgnoreOtherTargets)
{
	UWorld* const Resolved = UE::PlayCheckSceneToolset::RequireWorld(World);
	if (Resolved == nullptr)
	{
		return FPlayCheckSceneOverlap();
	}
	FPlayCheckSceneOverlapQuery Query;
	Query.Center = Center.TrimStartAndEnd().IsEmpty() ? FString(TEXT("player")) : Center.TrimStartAndEnd();
	Query.Shape = Shape;
	Query.Radius = Radius;
	Query.Extent = Extent.Get(Query.Extent);
	Query.HalfHeight = HalfHeight;
	Query.Classes = Classes.Get({});
	Query.Tags = Tags.Get({});
	Query.NamePattern = NamePattern.TrimStartAndEnd();
	Query.bCheckLineOfSight = bCheckLineOfSight;
	Query.SightChannel = SightChannel;
	Query.bIncludeCenterActor = bIncludeCenterActor;
	Query.bIncludeEnvironment = bIncludeEnvironment;
	Query.MaxActors = MaxActors;
	Query.bIgnoreOtherTargets = bIgnoreOtherTargets;
	return UE::PlayCheckSceneToolset::ValueOrToolError(UE::PlayCheckScene::OverlapScene(*Resolved, Query));
}

FPlayCheckSceneRecordingStatus USceneQueryToolset::StartSceneRecording(TOptional<TArray<TSubclassOf<AActor>>> Classes, TOptional<TArray<FName>> Tags,
	TOptional<TArray<FString>> Properties, const FString& NamePattern, const FString& Subject, const int32 EveryNFrames, const bool bWriteJsonLines, const bool bIncludeEnvironment,
	const FString& Name, const FString& World, const bool bCaptureLogs, const EPlayCheckSceneLogVerbosity LogVerbosity, const FString& LogCategories,
	const bool bRecordEffects)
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
	Options.bRecordEffects = bRecordEffects;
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

FPlayCheckSceneRecordedEffects USceneQueryToolset::GetRecordedEffects(TOptional<int64> FromFrame, TOptional<int64> ToFrame, const FString& AssetPattern,
	const int32 MaxEffects, const FString& World)
{
	UPlayCheckSceneRecorder* const Recorder = UE::PlayCheckSceneToolset::RequireRecorder(World);
	return Recorder != nullptr
		? UE::PlayCheckSceneToolset::ValueOrToolError(Recorder->GetEffects(FromFrame, ToFrame, AssetPattern.TrimStartAndEnd(), MaxEffects))
		: FPlayCheckSceneRecordedEffects();
}

FPlayCheckSceneTimeline USceneQueryToolset::GetSceneTimeline(const TArray<FString>& RecordingPaths, TOptional<int64> FromServerTimeMs,
	TOptional<int64> ToServerTimeMs, const FString& CategoryPattern, const FString& TextPattern, const EPlayCheckSceneLogVerbosity Verbosity, const int32 MaxLines)
{
	return UE::PlayCheckSceneToolset::ValueOrToolError(UE::PlayCheckScene::MergeRecordingLogs(RecordingPaths, FromServerTimeMs, ToServerTimeMs,
		CategoryPattern.TrimStartAndEnd(), TextPattern.TrimStartAndEnd(), Verbosity, MaxLines));
}
