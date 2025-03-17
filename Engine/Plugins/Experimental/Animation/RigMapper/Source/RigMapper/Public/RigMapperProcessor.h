// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RigMapper.h"
#include "Misc/FrameTime.h"
#include "RigMapperProcessor.generated.h"

/**
 * A helper struct to gain performance when doing some batch remapping with the Rig Mapper pipeline
 * Useful when remapping frames every tick, or numerous frames at once, or when using chained definitions...
 * EvaluateFrame(s) methods work best if given the same set of CurveNames at every call 
 * Also provides a static utility to load rig mappers from definitions
 */
USTRUCT()
struct RIGMAPPER_API FRigMapperProcessor
{
	GENERATED_BODY()
		
	using FPose = TMap<FString, float>;
	using FPoseValues = TArray<TOptional<float>>;
	using FSparseBakedCurves = TMap<FFrameTime, FPoseValues>;

	FRigMapperProcessor() = default;
	explicit FRigMapperProcessor(const TArray<URigMapperDefinition*>& InDefinitions);
	explicit FRigMapperProcessor(URigMapperDefinition* InDefinition);
	explicit FRigMapperProcessor(TSharedPtr<FacialRigMapping::FRigMapper> InRigMapper);
	explicit FRigMapperProcessor(const TArray<TSharedPtr<FacialRigMapping::FRigMapper>>& InRigMappers);

	/** Loads a set of rig mappers from a set of definition assets */
	static bool LoadDefinitions(const TArray<URigMapperDefinition*>& Definitions, TArray<TSharedPtr<FacialRigMapping::FRigMapper>>& RigMappers);

	/** @returns whether we have at least one rig mapper initialized, and all rig mappers are valid */
	bool IsValid() const;

	/** @returns the input names expected by the first rig mapper */
	const TArray<FString>& GetInputNames() const;

	/** @returns the output names given by the last rig mapper */
	const TArray<FString>& GetOutputNames() const;

	/** Evaluates a set of frames all at once - retrieve and/or cache curve names using @GetOutputNames for performance */
	bool EvaluateFrames(const TArray<FString>& CurveNames, const TArray<FPoseValues>& InFrameValues, TArray<FPoseValues>& OutFrameValues);

	/** Evaluates a set of frames all at once */
	bool EvaluateFrames(const TArray<FString>& CurveNames, const TArray<FPoseValues>& InFrameValues, TArray<FString>& OutCurveNames, TArray<FPoseValues>& OutFrameValues);

	/** Evaluates a set of frames all at once, interpolating between them using the given frame times */
	bool EvaluateFrames_Interp(const TArray<FString>& CurveNames, const TArray<FPoseValues>& InFrameValues, TArray<FPoseValues>& OutFrameValues, const TArray<FFrameTime>& FrameTimes);

	/** Evaluates a single frame - retrieve and/or cache curve names using @GetOutputNames for performance */
	bool EvaluateFrame(const TArray<FString>& CurveNames, const FPoseValues& InCurveValues, FPoseValues& OutCurveValues);

	/** Evaluates a single frame */
	bool EvaluateFrame(const TArray<FString>& CurveNames, const FPoseValues& InCurveValues, TArray<FString>& OutCurveNames, FPoseValues& OutCurveValues);

private:
	/** Evaluates a single frame for a single rig mapper */
	bool EvaluateFrame_Internal(const TArray<FString>& CurveNames, const FPoseValues& InCurveValues, FPoseValues& OutCurveValues, int32 RigIndex);
	
private:
	using FIndexCache = TArray<int32>;

	/** The rig mappers loaded from definitions */
	TArray<TSharedPtr<FacialRigMapping::FRigMapper>> RigMappers;

	/** An index map for each rig mapper's input - if the input curve names change between two calls, it will be rebuilt */
	TArray<FIndexCache> IndexCache;
};
