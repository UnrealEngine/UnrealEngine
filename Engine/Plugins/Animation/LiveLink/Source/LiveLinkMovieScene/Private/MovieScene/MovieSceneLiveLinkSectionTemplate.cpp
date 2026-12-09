// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MovieScene/MovieSceneLiveLinkSectionTemplate.h"

#include "Algo/BinarySearch.h"
#include "Algo/Unique.h"
#include "Channels/MovieSceneBoolChannel.h"
#include "LiveLinkCustomVersion.h"
#include "Channels/MovieSceneByteChannel.h"
#include "LiveLinkMovieScenePrivate.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "MovieSceneLiveLinkSource.h"
#include "Channels/MovieSceneIntegerChannel.h"
#include "MovieScene/MovieSceneLiveLinkSection.h"
#include "Channels/MovieSceneStringChannel.h"
#include "MovieScene/MovieSceneLiveLinkSubSection.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "LiveLinkRole.h"
#include "MovieScene/IMovieSceneLiveLinkPropertyHandler.h"
#include "MovieScene/MovieSceneLiveLinkStructProperties.h"
#include "Tracks/MovieScenePropertyTrack.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneLiveLinkSectionTemplate)

static TAutoConsoleVariable<int32> CVarSequencerAlwaysSendInterpolatedLiveLink(
	TEXT("Sequencer.AlwaysSendInterpolatedLiveLink"),
	0,
	TEXT("If nonzero we always interpolate when sending out live link data, if 0 we may send out frames at a higher rate than engine tick, if the data is dense."),
	ECVF_Default);


struct FMovieSceneLiveLinkSectionTemplatePersistentData : IPersistentEvaluationData
{
	TSharedPtr<FMovieSceneLiveLinkSource> LiveLinkSource;
};

namespace LiveLinkSectionTemplateUtils
{
	//Initial LiveLink Track Recorder was not writing out default values in each recorded channel
	//When there is no Keys (either none recorded or everything erased), channel must have a default value to be used
	//Or we could end up with garbage causing NaN behavior down the road.
	template<class ChannelType>
	bool AreChannelsUsable(const TArray<ChannelType>& Channels)
	{
		//If no channels, consider this valid. It will never be used to build the frame data
		if (Channels.Num() <= 0)
		{
			return true;
		}

		for (const ChannelType& Channel : Channels)
		{
			if (Channel.GetTimes().Num() > 0 || Channel.GetDefault().IsSet())
			{
				return true;
			}
		}
	
		return false;
	}
}


FMovieSceneLiveLinkSectionTemplate::FMovieSceneLiveLinkSectionTemplate()
{
	// Direct frames are only valid when every channel has identical key times.
	CacheChannelKeyTimes();
	bIsSectionUsable = CacheIsSectionUsable();
}

FMovieSceneLiveLinkSectionTemplate::FMovieSceneLiveLinkSectionTemplate(const UMovieSceneLiveLinkSection& Section, const UMovieScenePropertyTrack& Track)
	: FMovieScenePropertySectionTemplate(Track.GetPropertyName(), Track.GetPropertyPath().ToString())
	, SubjectPreset(Section.SubjectPreset)
	, ChannelMask(Section.ChannelMask)
	, StaticData(Section.StaticData)
{
	for (const UMovieSceneLiveLinkSubSection* SubSection : Section.SubSections)
	{
		SubSectionsData.Add(SubSection->SubSectionData);
	}

	// Direct frames are only valid when every channel has identical key times.
	CacheChannelKeyTimes();
	
	//Cache whether or not this section is usable. No keys AND no default values would cause this.
	bIsSectionUsable = CacheIsSectionUsable();
	if (SubjectPreset.Key.SubjectName.Name != NAME_None && !bIsSectionUsable)
	{
		UE_LOGF(LogLiveLinkMovieScene, Verbose, "Subject '%ls' LiveLinkSection isn't usable. No samples were recorded.", *SubjectPreset.Key.SubjectName.ToString());
	}

	InitializePropertyHandlers();
}

FMovieSceneLiveLinkSectionTemplate::FMovieSceneLiveLinkSectionTemplate(const FMovieSceneLiveLinkSectionTemplate& InOther)
	: Super(InOther)
	, SubjectPreset(InOther.SubjectPreset)
	, ChannelMask(InOther.ChannelMask)
	, SubSectionsData(InOther.SubSectionsData)
	, bMustDoInterpolation(InOther.bMustDoInterpolation)
	, InterpolatedKeyTimes(InOther.InterpolatedKeyTimes)
	, bIsSectionUsable(InOther.bIsSectionUsable)
	, StaticData(InOther.StaticData)
{
	InitializePropertyHandlers();
}

bool FMovieSceneLiveLinkSectionTemplate::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FLiveLinkCustomVersion::GUID);

	UScriptStruct& Struct = GetScriptStructImpl();

	// Serialize normal tagged data
	if (!Ar.IsCountingMemory())
	{
		Struct.SerializeTaggedProperties(Ar, (uint8*)this, &Struct, nullptr);
	}

	if (Ar.IsLoading())
	{
		if (Ar.CustomVer(FLiveLinkCustomVersion::GUID) >= FLiveLinkCustomVersion::NewLiveLinkRoleSystem)
		{
			StaticData = MakeShared<FLiveLinkStaticDataStruct>();

			bool bValidStaticData = false;
			Ar << bValidStaticData;
			if (bValidStaticData)
			{
				Ar << *StaticData;
			}

			InitializePropertyHandlers();
		}
		CacheChannelKeyTimes();
		bIsSectionUsable = CacheIsSectionUsable();
	}
	else if (Ar.IsSaving())
	{
		bool bValidStaticData = StaticData.IsValid();
		Ar << bValidStaticData;
		if (bValidStaticData)
		{
			Ar << *StaticData;
		}
	}

	//We have handled serialization, return true to let serializer know
	return true;
}

bool FMovieSceneLiveLinkSectionTemplate::GetLiveLinkFrameArray(const FMovieSceneContext& Context, const TRange<FFrameNumber>& SweptRange, TArray<FLiveLinkFrameDataStruct>& LiveLinkFrameDataArray) const
{
	const FFrameTime FrameTime = Context.GetTime();
	//See if we have a valid time code time. 
	//If so we may can possible send raw data if not asked to only send interpolated.
	TOptional<FQualifiedFrameTime> TimeCodeFrameTime = FApp::GetCurrentFrameTime();

	//Send interpolated if told to or no valid timecode synced.
	const bool bAlwaysSendInterpolated = CVarSequencerAlwaysSendInterpolatedLiveLink->GetInt() == 0 ? false : true;

	bool bSendSingleSample = bAlwaysSendInterpolated || !TimeCodeFrameTime.IsSet() || SweptRange.IsEmpty();
	FLiveLinkWorldTime WorldTime = FLiveLinkWorldTime(); //this calls FPlatform::Seconds()

	if (!bSendSingleSample)
	{
		TArrayView<const FFrameNumber> Times;
		if (bMustDoInterpolation)
		{
			Times = InterpolatedKeyTimes;
		}
		else
		{
			GetFirstTimeArray(Times);
		}

		const TRangeBound<FFrameNumber> LowerBound = SweptRange.GetLowerBound();
		const TRangeBound<FFrameNumber> UpperBound = SweptRange.GetUpperBound();
		int32 StartIndex = 0;
		int32 EndIndex = Times.Num();
		if (LowerBound.IsClosed())
		{
			StartIndex = LowerBound.IsInclusive()
				? Algo::LowerBound(Times, LowerBound.GetValue())
				: Algo::UpperBound(Times, LowerBound.GetValue());
		}
		if (UpperBound.IsClosed())
		{
			EndIndex = UpperBound.IsInclusive()
				? Algo::UpperBound(Times, UpperBound.GetValue())
				: Algo::LowerBound(Times, UpperBound.GetValue());
		}

		const bool bBackwards = Context.GetDirection() == EPlayDirection::Backwards;
		const FFrameRate FrameRate = Context.GetFrameRate();
		const FQualifiedFrameTime& CurrentTimecode = TimeCodeFrameTime.GetValue();
		bSendSingleSample = StartIndex >= EndIndex;
		for (int32 SampleIndex = 0; SampleIndex < EndIndex - StartIndex; ++SampleIndex)
		{
			const int32 Index = bBackwards ? EndIndex - 1 - SampleIndex : StartIndex + SampleIndex;
			const FFrameTime KeyTime(Times[Index]);
			// Live Link's clocks advance even when sequence time runs backwards.
			const FFrameTime PlaybackOffset = bBackwards ? FrameTime - KeyTime : KeyTime - FrameTime;
			const FLiveLinkWorldTime LiveLinkWorldTime(WorldTime.GetOffsettedTime() + FrameRate.AsSeconds(PlaybackOffset), 0.0);
			const FFrameTime TimecodeOffset = FFrameRate::TransformTime(PlaybackOffset, FrameRate, CurrentTimecode.Rate);
			// Live Link rejects negative scene times. Keep samples that straddle timecode zero.
			const FFrameTime SampleTimecode = FMath::Max(FFrameTime(0), CurrentTimecode.Time + TimecodeOffset);
			const FQualifiedFrameTime TimecodeTime(SampleTimecode, CurrentTimecode.Rate);
			FLiveLinkFrameDataStruct NewFrameStruct(SubjectPreset.Role.GetDefaultObject()->GetFrameDataStruct());
			if (bMustDoInterpolation)
			{
				FillFrameInterpolated(KeyTime, LiveLinkWorldTime, TimecodeTime, NewFrameStruct);
			}
			else
			{
				FillFrame(Index, LiveLinkWorldTime, TimecodeTime, NewFrameStruct);
			}
			LiveLinkFrameDataArray.Add(MoveTemp(NewFrameStruct));
		}
	}
	if (bSendSingleSample)
	{
		//send both engine time and if we have a synchronized timecode provider the qualified time also
		FLiveLinkFrameDataStruct NewFrameStruct(SubjectPreset.Role.GetDefaultObject()->GetFrameDataStruct());
		FillFrameInterpolated(FrameTime, WorldTime, TimeCodeFrameTime, NewFrameStruct);

		LiveLinkFrameDataArray.Add(MoveTemp(NewFrameStruct));
	}
	return true;
}

void FMovieSceneLiveLinkSectionTemplate::FillFrame(int32 InKeyIndex, const FLiveLinkWorldTime& InWorldTime, const TOptional<FQualifiedFrameTime>& InTimecodeTime, FLiveLinkFrameDataStruct& OutFrame) const
{
	FLiveLinkBaseFrameData* ContainerData = OutFrame.GetBaseData();

	if (InTimecodeTime.IsSet())
	{
		ContainerData->MetaData.SceneTime = InTimecodeTime.GetValue();
	}

	ContainerData->WorldTime = InWorldTime;

	const UScriptStruct* Container = SubjectPreset.Role.GetDefaultObject()->GetFrameDataStruct();
	for (TSharedPtr<IMovieSceneLiveLinkPropertyHandler> PropertyHandler : PropertyHandlers)
	{
		PropertyHandler->FillFrame(InKeyIndex, InWorldTime, InTimecodeTime, *Container, OutFrame.GetBaseData());
	}
}

void FMovieSceneLiveLinkSectionTemplate::FillFrameInterpolated(const FFrameTime& InFrameTime, const FLiveLinkWorldTime& InWorldTime, const TOptional<FQualifiedFrameTime>& InTimecodeTime, FLiveLinkFrameDataStruct& OutFrame) const
{
	FLiveLinkBaseFrameData* ContainerData = OutFrame.GetBaseData();

	if (InTimecodeTime.IsSet())
	{
		ContainerData->MetaData.SceneTime = InTimecodeTime.GetValue();
	}

	ContainerData->WorldTime = InWorldTime;

	const UScriptStruct* Container = SubjectPreset.Role.GetDefaultObject()->GetFrameDataStruct();
	for (TSharedPtr<IMovieSceneLiveLinkPropertyHandler> PropertyHandler : PropertyHandlers)
	{
		PropertyHandler->FillFrameInterpolated(InFrameTime, InWorldTime, InTimecodeTime, *Container, OutFrame.GetBaseData());
	}
}

void FMovieSceneLiveLinkSectionTemplate::EvaluateSwept(const FMovieSceneEvaluationOperand& Operand, const FMovieSceneContext& Context, const TRange<FFrameNumber>& SweptRange, const FPersistentEvaluationData& PersistentData, FMovieSceneExecutionTokens& ExecutionTokens) const
{
	FMovieSceneLiveLinkSectionTemplatePersistentData* Data = PersistentData.FindSectionData<FMovieSceneLiveLinkSectionTemplatePersistentData>();
	if (bIsSectionUsable && Data && Data->LiveLinkSource.IsValid() && Data->LiveLinkSource->IsSourceStillValid() && SubjectPreset.Role)
	{
		TArray<FLiveLinkFrameDataStruct>  LiveLinkFrameDataArray;
		GetLiveLinkFrameArray(Context, SweptRange, LiveLinkFrameDataArray);

		Data->LiveLinkSource->PublishLiveLinkFrameData(LiveLinkFrameDataArray);
	}
}

void FMovieSceneLiveLinkSectionTemplate::Evaluate(const FMovieSceneEvaluationOperand& Operand, const FMovieSceneContext& Context, const FPersistentEvaluationData& PersistentData, FMovieSceneExecutionTokens& ExecutionTokens) const
{
	FMovieSceneLiveLinkSectionTemplatePersistentData* Data = PersistentData.FindSectionData<FMovieSceneLiveLinkSectionTemplatePersistentData>();
	if (bIsSectionUsable && Data && Data->LiveLinkSource.IsValid() && Data->LiveLinkSource->IsSourceStillValid() && SubjectPreset.Role)
	{
		TArray<FLiveLinkFrameDataStruct>  LiveLinkFrameDataArray;
		GetLiveLinkFrameArray(Context, TRange<FFrameNumber>::Empty(), LiveLinkFrameDataArray);

		Data->LiveLinkSource->PublishLiveLinkFrameData(LiveLinkFrameDataArray);
	}
}

void FMovieSceneLiveLinkSectionTemplate::Setup(FPersistentEvaluationData& PersistentData, IMovieScenePlayer& Player) const
{
	if (StaticData)
	{
		FMovieSceneLiveLinkSectionTemplatePersistentData& Data = PersistentData.GetOrAddSectionData<FMovieSceneLiveLinkSectionTemplatePersistentData>();
		Data.LiveLinkSource = FMovieSceneLiveLinkSource::CreateLiveLinkSource(SubjectPreset);
		Data.LiveLinkSource->PublishLiveLinkStaticData(*StaticData);
	}
}

void FMovieSceneLiveLinkSectionTemplate::TearDown(FPersistentEvaluationData& PersistentData, IMovieScenePlayer& Player) const
{
	FMovieSceneLiveLinkSectionTemplatePersistentData* Data = PersistentData.FindSectionData<FMovieSceneLiveLinkSectionTemplatePersistentData>();

	if (Data && Data->LiveLinkSource.IsValid())
	{
		if (Data->LiveLinkSource->IsSourceStillValid())
		{
			FMovieSceneLiveLinkSource::RemoveLiveLinkSource(Data->LiveLinkSource);
		}
		Data->LiveLinkSource.Reset();
	}
}
void FMovieSceneLiveLinkSectionTemplate::InitializePropertyHandlers()
{
	if (SubjectPreset.Role)
	{
		const UScriptStruct* Container = SubjectPreset.Role.GetDefaultObject()->GetFrameDataStruct();
		for (FLiveLinkSubSectionData& SubSection : SubSectionsData)
		{
			for (FLiveLinkPropertyData& PropertyDataElement : SubSection.Properties)
			{
				TSharedPtr<IMovieSceneLiveLinkPropertyHandler> NewHandler = LiveLinkPropertiesUtils::CreatePropertyHandler(*Container, &PropertyDataElement);
				if (NewHandler.IsValid())
				{
					NewHandler->InitializeFromExistingChannels(*Container);
					PropertyHandlers.Add(NewHandler);
				}
			}
		}
	}
}

void FMovieSceneLiveLinkSectionTemplate::CacheChannelKeyTimes()
{
	bMustDoInterpolation = !AreChannelKeyTimesEqual();
	InterpolatedKeyTimes.Reset();
	if (!bMustDoInterpolation)
	{
		return;
	}

	auto AppendTimes = [this](const auto& Channels)
	{
		for (const auto& Channel : Channels)
		{
			InterpolatedKeyTimes.Append(Channel.GetTimes());
		}
	};
	for (const FLiveLinkSubSectionData& SubSectionData : SubSectionsData)
	{
		for (const FLiveLinkPropertyData& Property : SubSectionData.Properties)
		{
			AppendTimes(Property.FloatChannel);
			AppendTimes(Property.BoolChannel);
			AppendTimes(Property.IntegerChannel);
			AppendTimes(Property.ByteChannel);
			AppendTimes(Property.StringChannel);
		}
	}
	InterpolatedKeyTimes.Sort();
	InterpolatedKeyTimes.SetNum(Algo::Unique(InterpolatedKeyTimes), EAllowShrinking::Yes);
}

bool FMovieSceneLiveLinkSectionTemplate::AreChannelKeyTimesEqual() const
{
	TArrayView<const FFrameNumber> ReferenceTimes;
	bool bHasReference = false;
	auto HaveMatchingTimes = [&ReferenceTimes, &bHasReference](const auto& Channels)
	{
		for (const auto& Channel : Channels)
		{
			const TArrayView<const FFrameNumber> Times = Channel.GetTimes();
			if (!bHasReference)
			{
				ReferenceTimes = Times;
				bHasReference = true;
			}
			else
			{
				if (Times.Num() != ReferenceTimes.Num())
				{
					return false;
				}
				for (int32 Index = 0; Index < Times.Num(); ++Index)
				{
					if (Times[Index] != ReferenceTimes[Index])
					{
						return false;
					}
				}
			}
		}
		return true;
	};

	for (const FLiveLinkSubSectionData& SubSectionData : SubSectionsData)
	{
		for (const FLiveLinkPropertyData& SubSectionProperties : SubSectionData.Properties)
		{
			// Independent key reduction can leave equal counts at different times.
			// In that case, evaluate all properties at the requested time instead of by index.
			if (!HaveMatchingTimes(SubSectionProperties.FloatChannel)
				|| !HaveMatchingTimes(SubSectionProperties.BoolChannel)
				|| !HaveMatchingTimes(SubSectionProperties.IntegerChannel)
				|| !HaveMatchingTimes(SubSectionProperties.ByteChannel)
				|| !HaveMatchingTimes(SubSectionProperties.StringChannel))
			{
				return false;
			}
		}
	}

	return true;
}

bool FMovieSceneLiveLinkSectionTemplate::CacheIsSectionUsable() const
{
	for (const FLiveLinkSubSectionData& SubSectionData : SubSectionsData)
	{
		for (const FLiveLinkPropertyData& SubSectionProperties : SubSectionData.Properties)
		{
			if (!LiveLinkSectionTemplateUtils::AreChannelsUsable(SubSectionProperties.FloatChannel))
			{
				return false;
			}

			if (!LiveLinkSectionTemplateUtils::AreChannelsUsable(SubSectionProperties.StringChannel))
			{
				return false;
			}

			if (!LiveLinkSectionTemplateUtils::AreChannelsUsable(SubSectionProperties.IntegerChannel))
			{
				return false;
			}

			if (!LiveLinkSectionTemplateUtils::AreChannelsUsable(SubSectionProperties.BoolChannel))
			{
				return false;
			}

			if (!LiveLinkSectionTemplateUtils::AreChannelsUsable(SubSectionProperties.ByteChannel))
			{
				return false;
			}
		}
	}

	return true;
}

void FMovieSceneLiveLinkSectionTemplate::GetFirstTimeArray(TArrayView<const FFrameNumber>& OutKeyTimes) const
{
	for (const FLiveLinkSubSectionData& SubSectionData : SubSectionsData)
	{
		for (const FLiveLinkPropertyData& SubSectionProperties : SubSectionData.Properties)
		{
			for (const FMovieSceneFloatChannel& Channel : SubSectionProperties.FloatChannel)
			{
				OutKeyTimes = Channel.GetTimes();
			}

			for (const FMovieSceneBoolChannel& Channel : SubSectionProperties.BoolChannel)
			{
				OutKeyTimes = Channel.GetTimes();
			}

			for (const FMovieSceneIntegerChannel& Channel : SubSectionProperties.IntegerChannel)
			{
				OutKeyTimes = Channel.GetTimes();
			}

			for (const FMovieSceneByteChannel& Channel : SubSectionProperties.ByteChannel)
			{
				OutKeyTimes = Channel.GetTimes();
			}

			for (const FMovieSceneStringChannel& Channel : SubSectionProperties.StringChannel)
			{
				OutKeyTimes = Channel.GetTimes();
			}
		}
	}
}


