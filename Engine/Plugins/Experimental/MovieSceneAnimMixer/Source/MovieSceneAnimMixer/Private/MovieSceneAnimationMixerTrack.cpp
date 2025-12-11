// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneAnimationMixerTrack.h"
#include "MovieSceneSection.h"
#include "Sections/MovieSceneSkeletalAnimationSection.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "EntitySystem/BuiltInComponentTypes.h"
#include "MovieSceneTracksComponentTypes.h"
#include "AnimMixerComponentTypes.h"
#include "Misc/AxisDisplayInfo.h"
#include "Systems/MovieSceneRootMotionSystem.h"
#include "MovieSceneAnimationTrackDecoration.h"
#include "MovieSceneAnimationMixerLayer.h"
#include "MovieScene.h"
#include "MovieSceneSequence.h"
#include "MovieSceneTrack.h"

#define LOCTEXT_NAMESPACE "MovieSceneAnimationMixerTrack"

bool FMovieSceneByteChannelDefaultOnly::SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot)
{
	static const FName MovieSceneByteChannel("MovieSceneByteChannel");
	if (Tag.GetType().IsStruct(MovieSceneByteChannel))
	{
		StaticStruct()->SerializeItem(Slot, this, nullptr);
		return true;
	}

	return false;
}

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

	TransformMode.SetEnum(StaticEnum<EMovieSceneRootMotionTransformMode>());
	TransformMode.SetDefault((uint8)EMovieSceneRootMotionTransformMode::Offset);
}

EMovieSceneRootMotionTransformMode UMovieSceneAnimationBaseTransformDecoration::GetRootTransformMode() const
{
	return (EMovieSceneRootMotionTransformMode)TransformMode.GetDefault().Get((uint8)EMovieSceneRootMotionTransformMode::Offset);
}

EMovieSceneChannelProxyType UMovieSceneAnimationBaseTransformDecoration::PopulateChannelProxy(FMovieSceneChannelProxyData& OutProxyData)
{
	EMovieSceneRootMotionTransformMode CurrentTransformMode = GetRootTransformMode();

#if WITH_EDITOR
	FText Group = LOCTEXT("RootMotion", "Root Motion");
	{
		FMovieSceneChannelMetaData ChannelMetaData;
		ChannelMetaData.SetIdentifiers("Space", LOCTEXT("Space", "Space"), Group);
		ChannelMetaData.WeakOwningObject = this;
		ChannelMetaData.SortOrder = 0;
		OutProxyData.Add(RootMotionSpace, ChannelMetaData, TMovieSceneExternalValue<uint8>());
	}
	{
		FMovieSceneChannelMetaData ChannelMetaData;
		ChannelMetaData.SetIdentifiers("Root Mode", LOCTEXT("Mode", "Mode"), Group);
		ChannelMetaData.WeakOwningObject = this;
		ChannelMetaData.SortOrder = 1;
		OutProxyData.Add(TransformMode, ChannelMetaData, TMovieSceneExternalValue<uint8>());
	}

	if (CurrentTransformMode != EMovieSceneRootMotionTransformMode::Asset)
	{
		FName SliderExponent("SliderExponent");

		{
			FMovieSceneChannelMetaData ChannelMetaData;
			ChannelMetaData.SetIdentifiers("RootBaseLocation.X", AxisDisplayInfo::GetAxisDisplayName(EAxisList::X), Group);
			ChannelMetaData.Color = AxisDisplayInfo::GetAxisColor(EAxisList::X);
			ChannelMetaData.WeakOwningObject = this;
			ChannelMetaData.SortOrder = 2;
			ChannelMetaData.PropertyMetaData.Add(SliderExponent, TEXT("0.2"));
			OutProxyData.Add(Location[0], ChannelMetaData, TMovieSceneExternalValue<double>());
		}
		{
			FMovieSceneChannelMetaData ChannelMetaData;
			ChannelMetaData.SetIdentifiers("RootBaseLocation.Y", AxisDisplayInfo::GetAxisDisplayName(EAxisList::Y), Group);
			ChannelMetaData.Color = AxisDisplayInfo::GetAxisColor(EAxisList::Y);
			ChannelMetaData.WeakOwningObject = this;
			ChannelMetaData.SortOrder = 3;
			ChannelMetaData.PropertyMetaData.Add(SliderExponent, TEXT("0.2"));
			OutProxyData.Add(Location[1], ChannelMetaData, TMovieSceneExternalValue<double>());
		}
		{
			FMovieSceneChannelMetaData ChannelMetaData;
			ChannelMetaData.SetIdentifiers("RootBaseLocation.Z", AxisDisplayInfo::GetAxisDisplayName(EAxisList::Z), Group);
			ChannelMetaData.Color = AxisDisplayInfo::GetAxisColor(EAxisList::Z);
			ChannelMetaData.WeakOwningObject = this;
			ChannelMetaData.SortOrder = 4;
			ChannelMetaData.PropertyMetaData.Add(SliderExponent, TEXT("0.2"));
			OutProxyData.Add(Location[2], ChannelMetaData, TMovieSceneExternalValue<double>());
		}
		{
			FMovieSceneChannelMetaData ChannelMetaData;
			ChannelMetaData.SetIdentifiers("RootBaseRotation.X", LOCTEXT("RotationX", "Roll"), Group);
			ChannelMetaData.Color = AxisDisplayInfo::GetAxisColor(EAxisList::X);
			ChannelMetaData.WeakOwningObject = this;
			ChannelMetaData.SortOrder = 5;
			ChannelMetaData.PropertyMetaData.Add(SliderExponent, TEXT("0.2"));
			OutProxyData.Add(Rotation[0], ChannelMetaData, TMovieSceneExternalValue<double>());
		}
		{
			FMovieSceneChannelMetaData ChannelMetaData;
			ChannelMetaData.SetIdentifiers("RootBaseRotation.Y", LOCTEXT("RotationY", "Pitch"), Group);
			ChannelMetaData.Color = AxisDisplayInfo::GetAxisColor(EAxisList::Y);
			ChannelMetaData.WeakOwningObject = this;
			ChannelMetaData.SortOrder = 6;
			ChannelMetaData.PropertyMetaData.Add(SliderExponent, TEXT("0.2"));
			OutProxyData.Add(Rotation[1], ChannelMetaData, TMovieSceneExternalValue<double>());
		}
		{
			FMovieSceneChannelMetaData ChannelMetaData;
			ChannelMetaData.SetIdentifiers("RootBaseRotation.Z", LOCTEXT("RotationZ", "Yaw"), Group);
			ChannelMetaData.Color = AxisDisplayInfo::GetAxisColor(EAxisList::Z);
			ChannelMetaData.WeakOwningObject = this;
			ChannelMetaData.SortOrder = 7;
			ChannelMetaData.PropertyMetaData.Add(SliderExponent, TEXT("0.2"));
			OutProxyData.Add(Rotation[2], ChannelMetaData, TMovieSceneExternalValue<double>());
		}
	}

#else

	if (CurrentTransformMode != EMovieSceneRootMotionTransformMode::Asset)
	{
		OutProxyData.Add(RootMotionSpace);
		OutProxyData.Add(TransformMode);
	}

	OutProxyData.Add(Location[0]);
	OutProxyData.Add(Location[1]);
	OutProxyData.Add(Location[2]);

	OutProxyData.Add(Rotation[0]);
	OutProxyData.Add(Rotation[1]);
	OutProxyData.Add(Rotation[2]);

#endif

	return EMovieSceneChannelProxyType::Dynamic;
}

void UMovieSceneAnimationBaseTransformDecoration::ExtendEntityImpl(UMovieSceneEntitySystemLinker* EntityLinker, const FEntityImportParams& Params, FImportedEntity* OutImportedEntity)
{
	using namespace UE::MovieScene;
	FBuiltInComponentTypes* BuiltInComponents = FBuiltInComponentTypes::Get();
	FAnimMixerComponentTypes* AnimMixerComponents = FAnimMixerComponentTypes::Get();

	FMovieSceneRootMotionSettings RootMotionSettings;
	{
		RootMotionSettings.RootMotionSpace = (EMovieSceneRootMotionSpace)RootMotionSpace.GetDefault().Get((uint8)EMovieSceneRootMotionSpace::AnimationSpace);
		RootMotionSettings.TransformMode   = GetRootTransformMode();

		UMovieSceneSkeletalAnimationSection* AnimSection = GetTypedOuter<UMovieSceneSkeletalAnimationSection>();
		if (AnimSection)
		{
			RootMotionSettings.LegacySwapRootBone = AnimSection->Params.SwapRootBone;
		}
	}

	RootMotionSettings.RootOriginLocation = RootOriginLocation;

	const bool bAddTransform = RootMotionSettings.TransformMode != EMovieSceneRootMotionTransformMode::Asset;
	OutImportedEntity->AddBuilder(
		FEntityBuilder()
		.AddConditional(BuiltInComponents->DoubleChannel[0], &Location[0], bAddTransform)
		.AddConditional(BuiltInComponents->DoubleChannel[1], &Location[1], bAddTransform)
		.AddConditional(BuiltInComponents->DoubleChannel[2], &Location[2], bAddTransform)
		.AddConditional(BuiltInComponents->DoubleChannel[3], &Rotation[0], bAddTransform)
		.AddConditional(BuiltInComponents->DoubleChannel[4], &Rotation[1], bAddTransform)
		.AddConditional(BuiltInComponents->DoubleChannel[5], &Rotation[2], bAddTransform)
		.Add(AnimMixerComponents->RootMotionSettings, RootMotionSettings)
	);
}

void UMovieSceneAnimationSectionDecoration::ExtendEntityImpl(UMovieSceneEntitySystemLinker* EntityLinker, const FEntityImportParams& Params, FImportedEntity* OutImportedEntity)
{
	using namespace UE::MovieScene;
	FAnimMixerComponentTypes* AnimMixerComponents = FAnimMixerComponentTypes::Get();

	UMovieSceneSection* Section = GetTypedOuter<UMovieSceneSection>();
	UMovieSceneAnimationMixerLayer* MixerLayer = MixerTrack ? MixerTrack->GetLayerForSection(Section) : nullptr;

	TInstancedStruct<FMovieSceneMixedAnimationTarget> Target;
	if (MixerTrack != nullptr && MixerTrack->MixedAnimationTarget.IsValid())
	{
		Target = MixerTrack->MixedAnimationTarget;
	}
	else
	{
		Target = TInstancedStruct<FMovieSceneMixedAnimationTarget>::Make();
	}

	OutImportedEntity->AddBuilder(
		FEntityBuilder()
		.AddTag(FMovieSceneTracksComponentTypes::Get()->Tags.AnimMixerPoseProducer)
		.Add(AnimMixerComponents->Target, Target)
		.Add(AnimMixerComponents->Priority, MixerLayer ? MixerLayer->GetLayerIndex() : 0)
		.Add(AnimMixerComponents->MixerLayer, MixerLayer)
		.AddMutualComponents()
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

	MixedAnimationTarget = TInstancedStruct<FMovieSceneMixedAnimationTarget>::Make();
}


bool UMovieSceneAnimationMixerTrack::SupportsType(TSubclassOf<UMovieSceneSection> SectionClass) const
{
	return SectionClass.Get()->ImplementsInterface(UMovieSceneAnimationMixerItemInterface::StaticClass());
}

bool UMovieSceneAnimationMixerTrack::FixRowIndices()
{
	// Do nothing with row indices here- our rows are layers and we can have empty ones.
	return false;
}

void UMovieSceneAnimationMixerTrack::OnSectionAddedImpl(UMovieSceneSection* Section)
{
	if (Section)
	{
		UMovieSceneAnimationSectionDecoration* NewDecoration = NewObject<UMovieSceneAnimationSectionDecoration>(Section, UMovieSceneAnimationSectionDecoration::StaticClass(), NAME_None, RF_Transactional);
		NewDecoration->MixerTrack = this;
		Section->AddDecoration(NewDecoration);

		if (UMovieSceneSkeletalAnimationSection* AnimSection = Cast<UMovieSceneSkeletalAnimationSection>(Section))
		{
			UMovieSceneAnimationBaseTransformDecoration* BaseTransform = NewObject<UMovieSceneAnimationBaseTransformDecoration>(AnimSection, UMovieSceneAnimationBaseTransformDecoration::StaticClass(), NAME_None, RF_Transactional);
			AnimSection->AddDecoration(BaseTransform);
		}

#if WITH_EDITOR
		if (IMovieSceneAnimationMixerItemInterface* AnimationItemInterface = Cast<IMovieSceneAnimationMixerItemInterface>(Section))
		{
			Section->SetColorTint(AnimationItemInterface->GetMixerItemTint());
		}
#endif

		// Create/update layer for this section
		int32 RowIndex = Section->GetRowIndex();
		UMovieSceneAnimationMixerLayer* Layer = GetOrCreateLayer(RowIndex);
		if (Layer)
		{
			Layer->AddSection(Section);
		}
	}
}

void UMovieSceneAnimationMixerTrack::OnSectionRemovedImpl(UMovieSceneSection* Section)
{
	// Remove section from its layer
	if (Section)
	{
		UMovieSceneAnimationMixerLayer* Layer = GetLayerForSection(Section);
		if (Layer)
		{
			Layer->RemoveSection(Section);
		}
	}
}


#if WITH_EDITORONLY_DATA

FText UMovieSceneAnimationMixerTrack::GetTrackRowDisplayName(int32 RowIndex) const
{
	return FText::Format(LOCTEXT("AnimMixer", "Mix Layer {0}"), RowIndex);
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


UMovieSceneTrack* UMovieSceneAnimationMixerTrack::AddChildTrack(FGuid ObjectBinding, TSubclassOf<UMovieSceneTrack> TrackClass, int32 RowIndex)
{
	if (UMovieSceneSequence* OuterSequence = GetTypedOuter<UMovieSceneSequence>())
	{
		if (UMovieScene* MovieScene = OuterSequence->GetMovieScene())
		{
			if (ObjectBinding.IsValid())
			{
				Modify();
				UMovieSceneTrack* NewTrack = NewObject<UMovieSceneTrack>(this, TrackClass, NAME_None, RF_Transactional);
				// Set that this is a child track. This ensures it will be not be listed with the main tracks of the sequence
				NewTrack->ParentTrack = this;
				if (MovieScene->AddGivenTrack(NewTrack, ObjectBinding))
				{
					ChildTracks.Add(NewTrack, RowIndex);

					// Add track decoration to the child track- this handles adding required components to entities the track manages
					UMovieSceneAnimationTrackDecoration* Decoration = NewObject<UMovieSceneAnimationTrackDecoration>(NewTrack, NAME_None, RF_Transactional);
					Decoration->MixerTrack = this;
					NewTrack->AddDecoration(Decoration);

					// Create/update layer for this child track
					UMovieSceneAnimationMixerLayer* Layer = GetOrCreateLayer(RowIndex);
					if (Layer)
					{
						Layer->SetChildTrack(NewTrack);
					}

					return NewTrack;
				}
			}
		}
	}
	return nullptr;
}

int32 UMovieSceneAnimationMixerTrack::GetNextChildTrackRowIndex() const
{
	int32 MaxRowIndex = -1;
	for (const auto& Pair : ChildTracks)
	{
		MaxRowIndex = FMath::Max(MaxRowIndex, Pair.Value);
	}
	return MaxRowIndex + 1;
}

void UMovieSceneAnimationMixerTrack::AddSectionWithAutoRow(UMovieSceneSection* Section)
{
	if (!Section)
	{
		return;
	}

	// Rename the section to have this track as the outer
	Section->Rename(nullptr, this);

	// Compute next available row considering both sections and child tracks
	int32 NextRowIndex = ComputeNextAvailableRowIndex();

	// Assign next available row
	Section->SetRowIndex(NextRowIndex);

	// Add the section
	AddSection(*Section);
}

int32 UMovieSceneAnimationMixerTrack::ComputeNextAvailableRowIndex() const
{
	return Layers.Num();
}

void UMovieSceneAnimationMixerTrack::GetAllChildTracks(TArray<TObjectPtr<UMovieSceneTrack>>& OutChildTracks) const
{
	ChildTracks.GenerateKeyArray(OutChildTracks);
}

void UMovieSceneAnimationMixerTrack::RemoveChildTrack(UMovieSceneTrack* Track)
{
	if (!Track)
	{
		return;
	}

	Modify();


	// Remove child track reference from its layer
	UMovieSceneAnimationMixerLayer* Layer = GetLayerForChildTrack(Track);
	if (Layer)
	{
		Layer->SetChildTrack(nullptr);
	}

	ChildTracks.Remove(Track);

	// Remove track decoration (if it exists)
	Track->RemoveDecoration(UMovieSceneAnimationTrackDecoration::StaticClass());

	if (UMovieSceneSequence* OuterSequence = GetTypedOuter<UMovieSceneSequence>())
	{
		if (UMovieScene* MovieScene = OuterSequence->GetMovieScene())
		{
			MovieScene->RemoveTrack(*Track);
		}
	}
}

UMovieSceneTrack* UMovieSceneAnimationMixerTrack::GetChildTrackAtRow(int32 RowIndex) const
{
	for (const auto& Pair : ChildTracks)
	{
		if (Pair.Value == RowIndex)
		{
			return Pair.Key;
		}
	}
	return nullptr;
}

bool UMovieSceneAnimationMixerTrack::IsChildTrack(UMovieSceneTrack* Track) const
{
	return ChildTracks.Contains(Track);
}

int32 UMovieSceneAnimationMixerTrack::GetChildTrackRow(UMovieSceneTrack* Track) const
{
	const int32* RowPtr = ChildTracks.Find(Track);

	return RowPtr ? *RowPtr : INDEX_NONE;
}

void UMovieSceneAnimationMixerTrack::SetChildTrackRow(UMovieSceneTrack* Track, int32 NewRowIndex)
{
	if (!Track || !IsChildTrack(Track))
	{
		return;
	}

	int32 OldRowIndex = GetChildTrackRow(Track);
	if (OldRowIndex == NewRowIndex)
	{
		return;
	}

	Modify();

	ChildTracks[Track] = NewRowIndex;
}

UMovieSceneAnimationMixerLayer* UMovieSceneAnimationMixerTrack::GetOrCreateLayer(int32 RowIndex)
{
	// Find existing layer at this row index
	for (UMovieSceneAnimationMixerLayer* Layer : Layers)
	{
		if (Layer)
		{
			int32 LayerIndex = Layers.IndexOfByKey(Layer);
			if (LayerIndex == RowIndex)
			{
				return Layer;
			}
		}
	}

	// Create new layer
	Modify();
	UMovieSceneAnimationMixerLayer* NewLayer = NewObject<UMovieSceneAnimationMixerLayer>(this, NAME_None, RF_Transactional);

	// Insert at correct position to keep array sorted by row index
	if (RowIndex >= Layers.Num())
	{
		// Expand array if needed
		Layers.SetNum(RowIndex + 1);
	}

	Layers[RowIndex] = NewLayer;
	return NewLayer;
}

UMovieSceneAnimationMixerLayer* UMovieSceneAnimationMixerTrack::GetLayer(int32 RowIndex) const
{
	if (Layers.IsValidIndex(RowIndex))
	{
		return Layers[RowIndex];
	}
	return nullptr;
}

UMovieSceneAnimationMixerLayer* UMovieSceneAnimationMixerTrack::GetLayerForSection(UMovieSceneSection* Section) const
{
	if (!Section)
	{
		return nullptr;
	}

	int32 RowIndex = Section->GetRowIndex();
	return GetLayer(RowIndex);
}

UMovieSceneAnimationMixerLayer* UMovieSceneAnimationMixerTrack::GetLayerForChildTrack(UMovieSceneTrack* Track) const
{
	if (!Track)
	{
		return nullptr;
	}

	const int32* RowIndex = ChildTracks.Find(Track);
	if (RowIndex)
	{
		return GetLayer(*RowIndex);
	}
	return nullptr;
}

UMovieSceneAnimationMixerLayer* UMovieSceneAnimationMixerTrack::InsertLayer(int32 InsertIndex)
{
	// Clamp insert index to valid range
	InsertIndex = FMath::Clamp(InsertIndex, 0, Layers.Num());

	// Create the new layer
	UMovieSceneAnimationMixerLayer* NewLayer = NewObject<UMovieSceneAnimationMixerLayer>(this, NAME_None, RF_Transactional);

	// Insert at the specified position
	Layers.Insert(NewLayer, InsertIndex);

	// Update row indices for all layers from InsertIndex onwards
	for (int32 LayerIndex = InsertIndex; LayerIndex < Layers.Num(); ++LayerIndex)
	{
		UMovieSceneAnimationMixerLayer* Layer = Layers[LayerIndex];
		if (!Layer)
		{
			continue;
		}

		// Update sections in this layer
		for (UMovieSceneSection* Section : Layer->GetSections())
		{
			if (Section)
			{
				Section->Modify();
				Section->SetRowIndex(LayerIndex);
			}
		}

		// Update child track row index if this layer has one
		if (UMovieSceneTrack* ChildTrack = Layer->GetChildTrack())
		{
			if (int32* TrackRowIndex = ChildTracks.Find(ChildTrack))
			{
				*TrackRowIndex = LayerIndex;
			}
		}
	}

	return NewLayer;
}

#undef LOCTEXT_NAMESPACE