// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/NumericLimits.h"
#include "Misc/FrameNumber.h"
#include "Misc/UEOps.h"
#include "Templates/EnableIf.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"
#include "Evaluation/MovieSceneSegment.h"
#include "MovieSceneEvaluationFieldEntityMetaData.generated.h"

class UMovieSceneCondition;

USTRUCT()
struct FMovieSceneEvaluationFieldEntityMetaData
{
	GENERATED_BODY()

	FMovieSceneEvaluationFieldEntityMetaData()
		: ForcedTime(TNumericLimits<int32>::Lowest())
		, Flags(ESectionEvaluationFlags::None)
		, bEvaluateInSequencePreRoll(false)
		, bEvaluateInSequencePostRoll(false)
	{}

	bool IsRedundant() const
	{
		return *this == FMovieSceneEvaluationFieldEntityMetaData();
	}

	friend bool operator==(const FMovieSceneEvaluationFieldEntityMetaData& A, const FMovieSceneEvaluationFieldEntityMetaData& B)
	{
		return A.ForcedTime == B.ForcedTime && 
			A.Flags == B.Flags && 
			A.bEvaluateInSequencePreRoll == B.bEvaluateInSequencePreRoll && 
			A.bEvaluateInSequencePostRoll == B.bEvaluateInSequencePostRoll &&
			A.OverrideBoundPropertyPath == B.OverrideBoundPropertyPath &&
			A.NotifyFunctionName == B.NotifyFunctionName &&
			A.Condition == B.Condition;
	}

	/* Optional condition that the entity can provide to be checked at runtime before import. If the condition fails, the entity will not be imported. 
	*/
	UPROPERTY()
	TSoftObjectPtr<const UMovieSceneCondition> Condition;

	/** Opt-in - when this value is set, the entity should use this property path instead of the one defined on its generating section */
	UPROPERTY()
	FString OverrideBoundPropertyPath;

	/** Opt-in - when this value is set, the entity should call the specified function on the bound object (if it exists) */
	UPROPERTY()
	FName NotifyFunctionName;

	/** Opt-in - when this value is not MIN_int32, the entity should use this time to evaluate */
	UPROPERTY()
	FFrameNumber ForcedTime;

	UPROPERTY()
	ESectionEvaluationFlags Flags;

	/** Opt-in - when no meta-data is present, or this value is false, this entity cannot be evaluated as part of sub-sequence preroll */
	UPROPERTY()
	uint8 bEvaluateInSequencePreRoll : 1;

	/** Opt-in - when no meta-data is present, or this value is false, this entity cannot be evaluated as part of sub-sequence postroll */
	UPROPERTY()
	uint8 bEvaluateInSequencePostRoll : 1;
};
