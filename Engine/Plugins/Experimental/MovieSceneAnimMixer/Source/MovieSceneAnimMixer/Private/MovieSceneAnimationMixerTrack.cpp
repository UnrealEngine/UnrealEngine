// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneAnimationMixerTrack.h"
#include "MovieSceneSection.h"
#include "Sections/MovieSceneSkeletalAnimationSection.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "EntitySystem/BuiltInComponentTypes.h"
#include "Misc/AxisDisplayInfo.h"

UMovieSceneAnimationBaseTransformDecoration::UMovieSceneAnimationBaseTransformDecoration(const FObjectInitializer& ObjInit)
	: Super(ObjInit)
{
	Location[0].SetDefault(0.0);
	Location[1].SetDefault(0.0);
	Location[2].SetDefault(0.0);
	Rotation[0].SetDefault(0.0);
	Rotation[1].SetDefault(0.0);
	Rotation[2].SetDefault(0.0);

	RootMotionSpace.SetEnum(StaticEnum<EMovieSceneRootMotionSpace>());
	RootMotionSpace.SetDefault((uint8)EMovieSceneRootMotionSpace::AnimationSpace);
}

EMovieSceneChannelProxyType UMovieSceneAnimationBaseTransformDecoration::PopulateChannelProxy(FMovieSceneChannelProxyData& OutProxyData)
{
#if WITH_EDITOR

	FText LocationGroup = NSLOCTEXT("BaseTransformDecoration", "RootBaseLocation", "Root Base Location");
	{
		FMovieSceneChannelMetaData ChannelMetaData;
		ChannelMetaData.SetIdentifiers("RootBaseLocation.X", AxisDisplayInfo::GetAxisDisplayName(EAxisList::X), LocationGroup);
		ChannelMetaData.Color = AxisDisplayInfo::GetAxisColor(EAxisList::X);
		ChannelMetaData.WeakOwningObject = this;
		ChannelMetaData.SortOrder = 0;
		OutProxyData.Add(Location[0], ChannelMetaData, TMovieSceneExternalValue<double>());
	}
	{
		FMovieSceneChannelMetaData ChannelMetaData;
		ChannelMetaData.SetIdentifiers("RootBaseLocation.Y", AxisDisplayInfo::GetAxisDisplayName(EAxisList::Y), LocationGroup);
		ChannelMetaData.Color = AxisDisplayInfo::GetAxisColor(EAxisList::Y);
		ChannelMetaData.WeakOwningObject = this;
		ChannelMetaData.SortOrder = 1;
		OutProxyData.Add(Location[1], ChannelMetaData, TMovieSceneExternalValue<double>());
	}
	{
		FMovieSceneChannelMetaData ChannelMetaData;
		ChannelMetaData.SetIdentifiers("RootBaseLocation.Z", AxisDisplayInfo::GetAxisDisplayName(EAxisList::Z), LocationGroup);
		ChannelMetaData.Color = AxisDisplayInfo::GetAxisColor(EAxisList::Z);
		ChannelMetaData.WeakOwningObject = this;
		ChannelMetaData.SortOrder = 2;
		OutProxyData.Add(Location[2], ChannelMetaData, TMovieSceneExternalValue<double>());
	}

	FText RotationGroup = NSLOCTEXT("BaseTransformDecoration", "RootBaseRotation", "Root Base Rotation");
	{
		FMovieSceneChannelMetaData ChannelMetaData;
		ChannelMetaData.SetIdentifiers("RootBaseRotation.X", NSLOCTEXT("BaseTransformDecoration", "RotationX", "Roll"), RotationGroup);
		ChannelMetaData.Color = AxisDisplayInfo::GetAxisColor(EAxisList::X);
		ChannelMetaData.WeakOwningObject = this;
		ChannelMetaData.SortOrder = 3;
		OutProxyData.Add(Rotation[0], ChannelMetaData, TMovieSceneExternalValue<double>());
	}
	{
		FMovieSceneChannelMetaData ChannelMetaData;
		ChannelMetaData.SetIdentifiers("RootBaseRotation.Y", NSLOCTEXT("BaseTransformDecoration", "RotationY", "Pitch"), RotationGroup);
		ChannelMetaData.Color = AxisDisplayInfo::GetAxisColor(EAxisList::Y);
		ChannelMetaData.WeakOwningObject = this;
		ChannelMetaData.SortOrder = 4;
		OutProxyData.Add(Rotation[1], ChannelMetaData, TMovieSceneExternalValue<double>());
	}
	{
		FMovieSceneChannelMetaData ChannelMetaData;
		ChannelMetaData.SetIdentifiers("RootBaseRotation.Z", NSLOCTEXT("BaseTransformDecoration", "RotationZ", "Yaw"), RotationGroup);
		ChannelMetaData.Color = AxisDisplayInfo::GetAxisColor(EAxisList::Z);
		ChannelMetaData.WeakOwningObject = this;
		ChannelMetaData.SortOrder = 5;
		OutProxyData.Add(Rotation[2], ChannelMetaData, TMovieSceneExternalValue<double>());
	}
	{
		FMovieSceneChannelMetaData ChannelMetaData;
		ChannelMetaData.SetIdentifiers("Space", NSLOCTEXT("BaseTransformDecoration", "Space", "Space"));
		ChannelMetaData.WeakOwningObject = this;
		ChannelMetaData.SortOrder = 6;
		OutProxyData.Add(RootMotionSpace, ChannelMetaData, TMovieSceneExternalValue<uint8>());
	}

#else

	OutProxyData.Add(Location[0]);
	OutProxyData.Add(Location[1]);
	OutProxyData.Add(Location[2]);

	OutProxyData.Add(Rotation[0]);
	OutProxyData.Add(Rotation[1]);
	OutProxyData.Add(Rotation[2]);

	OutProxyData.Add(RootMotionSpace);

#endif

	return EMovieSceneChannelProxyType::Static;
}

void UMovieSceneAnimationBaseTransformDecoration::ExtendEntityImpl(UMovieSceneEntitySystemLinker* EntityLinker, const FEntityImportParams& Params, FImportedEntity* OutImportedEntity)
{
	using namespace UE::MovieScene;
	FBuiltInComponentTypes* BuiltInComponents = FBuiltInComponentTypes::Get();

	OutImportedEntity->AddBuilder(
		FEntityBuilder()
		.Add(BuiltInComponents->DoubleChannel[0], &Location[0])
		.Add(BuiltInComponents->DoubleChannel[1], &Location[1])
		.Add(BuiltInComponents->DoubleChannel[2], &Location[2])
		.Add(BuiltInComponents->DoubleChannel[3], &Rotation[0])
		.Add(BuiltInComponents->DoubleChannel[4], &Rotation[1])
		.Add(BuiltInComponents->DoubleChannel[5], &Rotation[2])
		.Add(BuiltInComponents->ByteChannel, &RootMotionSpace)
	);
}


UMovieSceneAnimationMixerTrack::UMovieSceneAnimationMixerTrack(const FObjectInitializer& ObjInit)
	: Super(ObjInit)
{
	SupportedBlendTypes.Add(EMovieSceneBlendType::Absolute);

#if WITH_EDITORONLY_DATA
	TrackTint = FColor(66, 56, 88, 255);
	bSupportsDefaultSections = false;
#endif
}


bool UMovieSceneAnimationMixerTrack::SupportsType(TSubclassOf<UMovieSceneSection> SectionClass) const
{
	SectionClass.Get()->ImplementsInterface(IMovieSceneAnimationSectionInterface::UClassType::StaticClass());
	return true;
}

bool UMovieSceneAnimationMixerTrack::FixRowIndices()
{
	// Group sections by their type on different rows
	TSortedMap<UClass*, TArray<UMovieSceneSection*>> SectionsByType;
	for (UMovieSceneSection* Section : AnimationSections)
	{
		SectionsByType.FindOrAdd(Section->GetClass()).Add(Section);
	}

	bool bMadeChanges = false;
	int32 CurrentRowIndex = 0;

	TArray<UClass*> SortedSectionTypes;
	SectionsByType.GenerateKeyArray(SortedSectionTypes);

	Algo::SortBy(SortedSectionTypes, [](UClass* Class){
		IMovieSceneAnimationSectionInterface* Interface = Cast<IMovieSceneAnimationSectionInterface>(Class->GetDefaultObject());
		return Interface ? Interface->GetRowSortOrder() : 0;
	});

	for (UClass* Key : SortedSectionTypes)
	{
		TArray<UMovieSceneSection*>& SectionsOfType = SectionsByType.FindChecked(Key);

		// Sort the sections
		Algo::SortBy(SectionsOfType, &UMovieSceneSection::GetRowIndex);

		int32 PreviousIndex = SectionsOfType[0]->GetRowIndex();
		for (UMovieSceneSection* Section : SectionsOfType)
		{
			const int32 ThisIndex = Section->GetRowIndex();
			if (PreviousIndex != ThisIndex)
			{
				++CurrentRowIndex;
				PreviousIndex = ThisIndex;
			}

			if (ThisIndex != CurrentRowIndex)
			{
				bMadeChanges = true;
				Section->SetRowIndex(CurrentRowIndex);
			}
		}

		++CurrentRowIndex;
	}

	return bMadeChanges;
}

void UMovieSceneAnimationMixerTrack::OnSectionAddedImpl(UMovieSceneSection* Section)
{
	if (UMovieSceneSkeletalAnimationSection* AnimSection = Cast<UMovieSceneSkeletalAnimationSection>(Section))
	{
		UMovieSceneAnimationSectionDecoration* NewDecoration = NewObject<UMovieSceneAnimationSectionDecoration>(AnimSection, UMovieSceneAnimationSectionDecoration::StaticClass(), NAME_None, RF_Transactional);
		AnimSection->AddDecoration(NewDecoration);

		UMovieSceneAnimationBaseTransformDecoration* BaseTransform = NewObject<UMovieSceneAnimationBaseTransformDecoration>(AnimSection, UMovieSceneAnimationBaseTransformDecoration::StaticClass(), NAME_None, RF_Transactional);
		AnimSection->AddDecoration(BaseTransform);
	}
}


#if WITH_EDITORONLY_DATA

FText UMovieSceneAnimationMixerTrack::GetTrackRowDisplayName(int32 RowIndex) const
{
	// Row display name is defined by the first section in that row
	for (UMovieSceneSection* Section : AnimationSections)
	{
		if (Section->GetRowIndex() == RowIndex)
		{
			return Section->GetClass()->GetDisplayNameText();
		}
	}

	return Super::GetTrackRowDisplayName(RowIndex);
}

FText UMovieSceneAnimationMixerTrack::GetDefaultDisplayName() const
{
	return NSLOCTEXT("AnimMixer", "DefaultTrackName", "Animation Mixer");
}

bool UMovieSceneAnimationMixerTrack::CanRename() const
{
	return true;
}

#endif // WITH_EDITORONLY_DATA
