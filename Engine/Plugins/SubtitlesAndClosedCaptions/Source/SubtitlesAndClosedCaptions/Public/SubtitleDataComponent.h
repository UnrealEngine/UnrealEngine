// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EntitySystem/MovieSceneEntityIDs.h"
#include "UObject/ObjectPtr.h"

#include "SubtitleDataComponent.generated.h"

class UMovieSceneSubtitleSection;

/** Component data for subtitles tracks */
USTRUCT()
struct FSubtitleDataComponent
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<const UMovieSceneSubtitleSection> SubtitleSection;
};
