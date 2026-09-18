// Copyright Epic Games, Inc. All Rights Reserved.
#include "Sequencer/ControlRigSequencerHelpers.h"
#include "ControlRig.h"
#include "Rigs/RigHierarchyElements.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Sequencer/MovieSceneControlRigParameterTrack.h"
#include "Channels/MovieSceneIntegerChannel.h"
#include "Channels/MovieSceneByteChannel.h"
#include "Channels/MovieSceneBoolChannel.h"
#include "MovieSceneSequence.h"
#include "MovieScene.h"

TPair<const FChannelMapInfo*, int32> FControlRigSequencerHelpers::GetInfoAndNumFloatChannels(
	const UControlRig* InControlRig,
	const FName& InControlName,
	const UMovieSceneControlRigParameterSection* InSection)
{
	const FRigControlElement* ControlElement = InControlRig ? InControlRig->FindControl(InControlName) : nullptr;

	// A type change writes the new type into the hierarchy first and rebuilds the section later. In between,
	// the hierarchy's type and the section's float channels disagree. Count the channels the section holds,
	// so the count matches the array the caller slices.
	const auto GetNumFloatChannelsInSection =
		[InSection, &InControlName](const ERigControlType InControlType) -> int32
	{
		switch (InControlType)
		{
		case ERigControlType::Position:
		case ERigControlType::Scale:
		case ERigControlType::Rotator:
			return InSection->HasVectorParameter(InControlName) ? 3 : 0;
		case ERigControlType::TransformNoScale:
			return InSection->HasTransformParameter(InControlName) ? 6 : 0;
		case ERigControlType::Transform:
		case ERigControlType::EulerTransform:
			return InSection->HasTransformParameter(InControlName) ? 9 : 0;
		case ERigControlType::Vector2D:
			return InSection->HasVector2DParameter(InControlName) ? 2 : 0;
		case ERigControlType::Float:
		case ERigControlType::ScaleFloat:
			return InSection->HasScalarParameter(InControlName) ? 1 : 0;
		default:
			break;
		}
		return 0;
	};

	const bool bCanCountChannels = ControlElement && InSection;
	const int32 NumFloatChannels = bCanCountChannels
		? GetNumFloatChannelsInSection(InControlRig->GetHierarchy()->GetControlSettingsTopology(ControlElement).ControlType)
		: 0;

	const FChannelMapInfo* ChannelInfo = InSection ? InSection->ControlChannelMap.Find(InControlName) : nullptr;

	return { ChannelInfo, NumFloatChannels };
}


TArrayView<FMovieSceneFloatChannel*>  FControlRigSequencerHelpers::GetFloatChannels(const UControlRig* InControlRig,
	const FName& InControlName, const UMovieSceneSection* InSection)
{
	// no floats for transform sections
	static const TArrayView<FMovieSceneFloatChannel*> EmptyChannelsView;

	const FChannelMapInfo* ChannelInfo = nullptr;
	int32 NumChannels = 0;
	const UMovieSceneControlRigParameterSection* CRSection = Cast<UMovieSceneControlRigParameterSection>(InSection);
	if (CRSection == nullptr)
	{
		return EmptyChannelsView;
	}

	Tie(ChannelInfo, NumChannels) = FControlRigSequencerHelpers::GetInfoAndNumFloatChannels(InControlRig, InControlName, CRSection);

	if (ChannelInfo == nullptr || NumChannels == 0)
	{
		return EmptyChannelsView;
	}

	// return a sub view that just represents the control's channels
	const TArrayView<FMovieSceneFloatChannel*> FloatChannels = InSection->GetChannelProxy().GetChannels<FMovieSceneFloatChannel>();
	const int32 ChannelStartIndex = ChannelInfo->ChannelIndex;
	return FloatChannels.Slice(ChannelStartIndex, NumChannels);
}


TArrayView<FMovieSceneBoolChannel*> FControlRigSequencerHelpers::GetBoolChannels(const UControlRig* InControlRig,
	const FName& InControlName, const UMovieSceneSection* InSection)
{
	static const TArrayView<FMovieSceneBoolChannel*> EmptyChannelsView;
	const UMovieSceneControlRigParameterSection* CRSection = Cast<UMovieSceneControlRigParameterSection>(InSection);
	if (CRSection == nullptr)
	{
		return EmptyChannelsView;
	}
	const FRigControlElement* ControlElement = InControlRig ? InControlRig->FindControl(InControlName) : nullptr;
	if (ControlElement == nullptr)
	{
		return EmptyChannelsView;
	}

	const FControlSettingsTopology& ControlSettings = InControlRig->GetHierarchy()->GetControlSettingsTopology(ControlElement);
	if (ControlSettings.ControlType == ERigControlType::Bool)
	{
		int32 NumChannels = 1;
		const FChannelMapInfo* ChannelInfo = CRSection ? CRSection->ControlChannelMap.Find(InControlName) : nullptr;
		if (ChannelInfo == nullptr || ChannelInfo->ChannelTypeName != FMovieSceneBoolChannel::StaticStruct()->GetFName())
		{
			return EmptyChannelsView;
		}
		const TArrayView<FMovieSceneBoolChannel*> Channels = CRSection->GetChannelProxy().GetChannels<FMovieSceneBoolChannel>();
		const int32 ChannelStartIndex = ChannelInfo->ChannelIndex;
		return Channels.Slice(ChannelStartIndex, NumChannels);

	}
	return EmptyChannelsView;
}



TArrayView<FMovieSceneByteChannel*> FControlRigSequencerHelpers::GetByteChannels(const UControlRig* InControlRig,
	const FName& InControlName, const UMovieSceneSection* InSection)
{
	static const TArrayView<FMovieSceneByteChannel*> EmptyChannelsView;
	const UMovieSceneControlRigParameterSection* CRSection = Cast<UMovieSceneControlRigParameterSection>(InSection);
	if (CRSection == nullptr)
	{
		return EmptyChannelsView;
	}
	const FRigControlElement* ControlElement = InControlRig ? InControlRig->FindControl(InControlName) : nullptr;
	if (ControlElement == nullptr)
	{
		return EmptyChannelsView;
	}
	const FControlSettingsTopology& ControlSettings = InControlRig->GetHierarchy()->GetControlSettingsTopology(ControlElement);
	if (ControlSettings.ControlType == ERigControlType::Integer && ControlSettings.ControlEnum)
	{
		int32 NumChannels = 1;
		const FChannelMapInfo* ChannelInfo = CRSection ? CRSection->ControlChannelMap.Find(InControlName) : nullptr;
		if (ChannelInfo == nullptr || ChannelInfo->ChannelTypeName != FMovieSceneByteChannel::StaticStruct()->GetFName())
		{
			return EmptyChannelsView;
		}
		const TArrayView<FMovieSceneByteChannel*> Channels = CRSection->GetChannelProxy().GetChannels<FMovieSceneByteChannel>();
		const int32 ChannelStartIndex = ChannelInfo->ChannelIndex;
		return Channels.Slice(ChannelStartIndex, NumChannels);

	}
	return EmptyChannelsView;
}

TArrayView<FMovieSceneIntegerChannel*> FControlRigSequencerHelpers::GetIntegerChannels(const UControlRig* InControlRig,
	const FName& InControlName, const UMovieSceneSection* InSection)
{
	static const TArrayView<FMovieSceneIntegerChannel*> EmptyChannelsView;
	const UMovieSceneControlRigParameterSection* CRSection = Cast<UMovieSceneControlRigParameterSection>(InSection);
	if (CRSection == nullptr)
	{
		return EmptyChannelsView;
	}
	const FRigControlElement* ControlElement = InControlRig ? InControlRig->FindControl(InControlName) : nullptr;
	if (ControlElement == nullptr)
	{
		return EmptyChannelsView;
	}
	const FControlSettingsTopology& ControlSettings = InControlRig->GetHierarchy()->GetControlSettingsTopology(ControlElement);
	if (ControlSettings.ControlType == ERigControlType::Integer && ControlSettings.ControlEnum == nullptr)
	{
		int32 NumChannels = 1;
		const FChannelMapInfo* ChannelInfo = CRSection ? CRSection->ControlChannelMap.Find(InControlName) : nullptr;
		if (ChannelInfo == nullptr || ChannelInfo->ChannelTypeName != FMovieSceneIntegerChannel::StaticStruct()->GetFName())
		{
			return EmptyChannelsView;
		}
		const TArrayView<FMovieSceneIntegerChannel*> Channels = CRSection->GetChannelProxy().GetChannels<FMovieSceneIntegerChannel>();
		const int32 ChannelStartIndex = ChannelInfo->ChannelIndex;
		return Channels.Slice(ChannelStartIndex, NumChannels);

	}
	return EmptyChannelsView;
}

UMovieSceneControlRigParameterTrack* FControlRigSequencerHelpers::FindControlRigTrack(UMovieSceneSequence* MovieSceneSequence, const UControlRig* ControlRig)
{
	if (const UMovieScene* MovieScene = (ControlRig && MovieSceneSequence) ? MovieSceneSequence->GetMovieScene() : nullptr)
	{
		for (const FMovieSceneBinding& Binding : MovieScene->GetBindings())
		{
			const TArray<UMovieSceneTrack*> Tracks = MovieScene->FindTracks(UMovieSceneControlRigParameterTrack::StaticClass(), Binding.GetObjectGuid());
			for (UMovieSceneTrack* Track : Tracks)
			{
				UMovieSceneControlRigParameterTrack* ControlRigTrack = Cast<UMovieSceneControlRigParameterTrack>(Track);
				if (ControlRigTrack && ControlRigTrack->GetControlRig() == ControlRig)
				{
					return ControlRigTrack;
				}
			}
		}
	}
	
	return nullptr;
}
