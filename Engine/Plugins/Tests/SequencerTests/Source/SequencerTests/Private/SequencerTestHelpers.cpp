// Copyright Epic Games, Inc. All Rights Reserved.

#include "SequencerTestHelpers.h"

#include "Channels/MovieSceneChannelProxy.h"
#include "Channels/MovieSceneDoubleChannel.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "MovieScene.h"
#include "MovieSceneTimeHelpers.h"
#include "Sections/MovieScene3DTransformSection.h"
#include "Tracks/MovieScene3DTransformTrack.h"

namespace UE::SequencerTests
{
	const FString& GetTestContentRoot()
	{
		static const FString ContentRoot = FString::Printf(TEXT("/Game/Automation/SequencerTests/%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
		return ContentRoot;
	}

	const TCHAR* GetTransformChannelName(int32 ChannelIndex)
	{
		static const TCHAR* const ChannelNames[NumTransformChannels] = {
			TEXT("Location.X"), TEXT("Location.Y"), TEXT("Location.Z"),
			TEXT("Rotation.X (Roll)"), TEXT("Rotation.Y (Pitch)"), TEXT("Rotation.Z (Yaw)"),
			TEXT("Scale.X"), TEXT("Scale.Y"), TEXT("Scale.Z") };
		return ChannelNames[ChannelIndex];
	}

	FFrameTime DisplayFrameToTickTime(const UMovieScene& MovieScene, int32 DisplayFrame)
	{
		return FFrameRate::TransformTime(FFrameTime(DisplayFrame), MovieScene.GetDisplayRate(), MovieScene.GetTickResolution());
	}

	FFrameNumber DisplayFrameToTick(const UMovieScene& MovieScene, int32 DisplayFrame)
	{
		return DisplayFrameToTickTime(MovieScene, DisplayFrame).RoundToFrame();
	}

	int32 TickToDisplayFrame(const UMovieScene& MovieScene, FFrameNumber Tick)
	{
		return FFrameRate::TransformTime(FFrameTime(Tick), MovieScene.GetTickResolution(), MovieScene.GetDisplayRate()).RoundToFrame().Value;
	}

	FString DescribeVector(const FVector& Vector)
	{
		return FString::Printf(TEXT("X=%.3f Y=%.3f Z=%.3f"), Vector.X, Vector.Y, Vector.Z);
	}

	AStaticMeshActor* SpawnCubeActor(UWorld& World, const FVector& Location, FName Name)
	{
		UStaticMesh* CubeMesh = LoadObject<UStaticMesh>(nullptr, CubeMeshPath);
		if (!CubeMesh)
		{
			return nullptr;
		}
		FActorSpawnParameters SpawnParams;
		if (!Name.IsNone())
		{
			SpawnParams.Name = MakeUniqueObjectName(World.PersistentLevel, AStaticMeshActor::StaticClass(), Name);
		}
		SpawnParams.ObjectFlags |= RF_Transient;
		AStaticMeshActor* Actor = World.SpawnActor<AStaticMeshActor>(Location, FRotator::ZeroRotator, SpawnParams);
		if (Actor)
		{
			Actor->GetStaticMeshComponent()->SetStaticMesh(CubeMesh);
		}
		return Actor;
	}

	TArrayView<FMovieSceneDoubleChannel* const> GetTransformChannels(const UMovieScene3DTransformSection& Section)
	{
		TArrayView<FMovieSceneDoubleChannel* const> Channels = Section.GetChannelProxy().GetChannels<FMovieSceneDoubleChannel>();
		return Channels.Num() == NumTransformChannels ? Channels : TArrayView<FMovieSceneDoubleChannel* const>();
	}

	UMovieScene3DTransformTrack* AddTransformTrackWithBaseTransform(UMovieScene& MovieScene, const FGuid& BindingId, const FVector& Location, const FRotator& Rotation)
	{
		UMovieScene3DTransformTrack* Track = MovieScene.AddTrack<UMovieScene3DTransformTrack>(BindingId);
		UMovieScene3DTransformSection* BaseSection = Track ? Cast<UMovieScene3DTransformSection>(Track->CreateNewSection()) : nullptr;
		if (!BaseSection)
		{
			return nullptr;
		}
		BaseSection->SetRange(TRange<FFrameNumber>::All());
		BaseSection->SetBlendType(EMovieSceneBlendType::Absolute);
		Track->AddSection(*BaseSection);

		TArrayView<FMovieSceneDoubleChannel* const> Channels = GetTransformChannels(*BaseSection);
		if (Channels.IsEmpty())
		{
			return nullptr;
		}
		const double BaseValues[NumTransformChannels] = {
			Location.X, Location.Y, Location.Z,
			Rotation.Roll, Rotation.Pitch, Rotation.Yaw,
			1.0, 1.0, 1.0 };
		const FFrameNumber FirstTick = DisplayFrameToTick(MovieScene, 0);
		for (int32 Index = 0; Index < NumTransformChannels; ++Index)
		{
			AddKeyToChannel(Channels[Index], FirstTick, BaseValues[Index], EMovieSceneKeyInterpolation::Auto);
		}
		return Track;
	}

	UMovieScene3DTransformSection* AddTransformSection(UMovieScene3DTransformTrack& Track, EMovieSceneBlendType BlendType, int32 StartFrame)
	{
		// The same steps as FSequencerUtilities::PopulateMenu_CreateNewSection.
		UMovieScene3DTransformSection* Section = Cast<UMovieScene3DTransformSection>(Track.CreateNewSection());
		const UMovieScene* MovieScene = Track.GetTypedOuter<UMovieScene>();
		if (!Section || !MovieScene)
		{
			return nullptr;
		}
		int32 OverlapPriority = 0;
		for (const UMovieSceneSection* ExistingSection : Track.GetAllSections())
		{
			OverlapPriority = FMath::Max(ExistingSection->GetOverlapPriority() + 1, OverlapPriority);
		}
		const int32 RowIndex = Track.GetSupportedBlendTypes().Contains(EMovieSceneBlendType::Override) ? Track.GetMaxRowIndex() + 1 : 0;

		Section->SetRange(TRange<FFrameNumber>(DisplayFrameToTick(*MovieScene, StartFrame), UE::MovieScene::DiscreteExclusiveUpper(MovieScene->GetPlaybackRange())));
		Section->SetOverlapPriority(OverlapPriority);
		Section->SetRowIndex(RowIndex);
		Section->SetBlendType(BlendType);
		Track.Modify();
		Track.AddSection(*Section);
		Track.UpdateEasing();
		return Section;
	}

	void KeyAllTransformChannelsAtFrame(UMovieScene3DTransformSection& Section, int32 Frame)
	{
		const FFrameNumber Tick = DisplayFrameToTick(*Section.GetTypedOuter<UMovieScene>(), Frame);
		Section.Modify();
		for (FMovieSceneDoubleChannel* Channel : GetTransformChannels(Section))
		{
			double CurrentValue = 0.0;
			Channel->Evaluate(FFrameTime(Tick), CurrentValue);
			AddKeyToChannel(Channel, Tick, CurrentValue, EMovieSceneKeyInterpolation::Auto);
		}
	}

	void SetTransformChannelKey(UMovieScene3DTransformSection& Section, ETransformChannel Channel, int32 Frame, double Value)
	{
		TArrayView<FMovieSceneDoubleChannel* const> Channels = GetTransformChannels(Section);
		if (!Channels.IsEmpty())
		{
			const FFrameNumber Tick = DisplayFrameToTick(*Section.GetTypedOuter<UMovieScene>(), Frame);
			Section.Modify();
			AddKeyToChannel(Channels[static_cast<int32>(Channel)], Tick, Value, EMovieSceneKeyInterpolation::Auto);
		}
	}
}
