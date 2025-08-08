// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Channels/ChannelCurveModel.h"
#include "Channels/MovieSceneChannelData.h"
#include "Channels/MovieSceneChannelHandle.h"
#include "CurveModel.h"
#include "EaseCurveTangents.h"
#include "MovieSceneSection.h"

namespace UE::EaseCurveTool
{

struct FEaseCurveKeyCache
{
public:
	TVariant<TObjectPtr<UMovieSceneSection>, FCurveModel*> ObjectToModify;
	FMovieSceneChannelHandle ChannelHandle;
	TArray<FKeyHandle> KeyHandles;

	template <class InChannelHandleType, class InChannelValueType>
	TMovieSceneChannelData<InChannelValueType> GetChannelData()
	{
		const TMovieSceneChannelHandle<InChannelHandleType> Channel = ChannelHandle.Cast<InChannelHandleType>();
		return Channel.Get()->GetData();
	}

	bool CanEaseCurveKey(const FKeyHandle InKeyHandle) const
	{
		if (!ObjectToModify.TryGet<TObjectPtr<UMovieSceneSection>>() && !ObjectToModify.Get<FCurveModel*>())
		{
			return false;
		}
		
		const FName ChannelTypeName = ChannelHandle.GetChannelTypeName();
		if (ChannelTypeName == FMovieSceneDoubleChannel::StaticStruct()->GetFName())
		{
			if (!HasWeightedBrokenTangents<FMovieSceneDoubleChannel, FMovieSceneDoubleValue>(InKeyHandle, ChannelHandle))
			{
				return false;
			}
		}
		else if (ChannelTypeName == FMovieSceneFloatChannel::StaticStruct()->GetFName())
		{
			if (!HasWeightedBrokenTangents<FMovieSceneFloatChannel, FMovieSceneFloatValue>(InKeyHandle, ChannelHandle))
			{
				return false;
			}
		}

		return true;
	}

	template <class InChannelType, class InValueType>
	static bool HasWeightedBrokenTangents(const FKeyHandle& InKeyHandle, const FMovieSceneChannelHandle& InChannelHandle)
	{
		InChannelType* const Channel = static_cast<InChannelType*>(InChannelHandle.Get());
		if (!Channel)
		{
			return false;
		}

		const int32 KeyIndex = Channel->GetIndex(InKeyHandle);
		if (KeyIndex == INDEX_NONE)
		{
			return false;
		}

		const TArrayView<const InValueType> ChannelValues = Channel->GetValues();

		if (!ChannelValues.IsValidIndex(KeyIndex) || !FEaseCurveTangents::CanEaseCurveKey(ChannelValues[KeyIndex]))
		{
			return false;
		}

		return true;
	}
};

} // namespace UE::EaseCurveTool
