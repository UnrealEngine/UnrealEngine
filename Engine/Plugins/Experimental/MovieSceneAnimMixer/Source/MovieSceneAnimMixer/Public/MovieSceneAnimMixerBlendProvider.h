// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/Interface.h"

#include "MovieSceneAnimMixerBlendProvider.generated.h"

struct FAnimNextEvaluationTask;

USTRUCT()
struct FMovieSceneAnimMixerBlendProviderData
{
	GENERATED_BODY()
};

/**
 * Defines a Mixer animation blend.
 */
USTRUCT()
struct FMovieSceneAnimMixerBlendProvider
{
	GENERATED_BODY()
	
	virtual ~FMovieSceneAnimMixerBlendProvider() = default;
	
	TSharedPtr<FAnimNextEvaluationTask> BlendTask = nullptr;

	virtual void RegisterTaskData(const TInstancedStruct<FMovieSceneAnimMixerBlendProviderData>& InData, const double Weight) {}

	virtual TSharedPtr<FAnimNextEvaluationTask> GetBlendTask() { return BlendTask; }
};

UINTERFACE(MinimalAPI)
class UAnimMixerBlendProviderDecoration : public UInterface
{
public:
	GENERATED_BODY()
};

/**
 * Optional interface for movie scene decorations that provide a blend for animation mixer layers.
 */
class IAnimMixerBlendProviderDecoration
{
public:
	GENERATED_BODY()

	virtual FMovieSceneAnimMixerBlendProvider* GetBlendProvider() { return nullptr; }
};