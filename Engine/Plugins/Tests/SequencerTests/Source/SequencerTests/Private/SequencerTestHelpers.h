// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Evaluation/Blending/MovieSceneBlendType.h"
#include "MovieSceneSection.h"
#include "MovieSceneTrack.h"

class AStaticMeshActor;
class UMovieScene;
class UMovieScene3DTransformSection;
class UMovieScene3DTransformTrack;
class UWorld;
struct FMovieSceneDoubleChannel;

/**
 * Helpers shared by the Sequencer specs in this plugin, independent of the world or suite a spec runs in.
 * Frames are display-rate frames, as Sequencer shows them; ticks are the movie scene's tick resolution.
 */
namespace UE::SequencerTests
{
	/** The engine cube the specs animate. */
	inline const TCHAR* const CubeMeshPath = TEXT("/Engine/BasicShapes/Cube.Cube");

	/**
	 * The one content folder every asset the specs create goes under: /Game/Automation/SequencerTests/<guid>, with one guid
	 * per editor session. Specs never build asset paths of their own, so the root can move (for example to a UEFN project's
	 * writable mount) without touching them.
	 */
	const FString& GetTestContentRoot();

	/** Index of each double channel of a UMovieScene3DTransformSection. Rotation.X is Roll, Y is Pitch, Z is Yaw. */
	enum class ETransformChannel : int32
	{
		LocationX,
		LocationY,
		LocationZ,
		RotationX,
		RotationY,
		RotationZ,
		ScaleX,
		ScaleY,
		ScaleZ,
		Num
	};

	constexpr int32 NumTransformChannels = static_cast<int32>(ETransformChannel::Num);

	/** Channel name as the Sequencer tree view shows it, for assertion messages. */
	const TCHAR* GetTransformChannelName(int32 ChannelIndex);

	/** Converts a display-rate frame to the movie scene's tick resolution, without rounding. */
	FFrameTime DisplayFrameToTickTime(const UMovieScene& MovieScene, int32 DisplayFrame);

	/** Converts a display-rate frame to the nearest tick. */
	FFrameNumber DisplayFrameToTick(const UMovieScene& MovieScene, int32 DisplayFrame);

	/** Converts a tick to the nearest display-rate frame. */
	int32 TickToDisplayFrame(const UMovieScene& MovieScene, FFrameNumber Tick);

	/** "X=1.000 Y=2.000 Z=3.000", for messages. */
	FString DescribeVector(const FVector& Vector);

	/** The display frames a channel is keyed at, as "0, 149", for assertion messages. */
	template<typename ChannelType>
	FString DescribeKeyFrames(const UMovieScene& MovieScene, const ChannelType& Channel)
	{
		TArray<FString> Frames;
		for (const FFrameNumber& Tick : Channel.GetData().GetTimes())
		{
			Frames.Add(FString::FromInt(TickToDisplayFrame(MovieScene, Tick)));
		}
		return FString::Join(Frames, TEXT(", "));
	}

	/** The track's first section cast to SectionType, or null if it has no section of that type first. */
	template<typename SectionType>
	SectionType* GetFirstSection(const UMovieSceneTrack& Track)
	{
		const TArray<UMovieSceneSection*>& Sections = Track.GetAllSections();
		return Sections.Num() > 0 ? Cast<SectionType>(Sections[0]) : nullptr;
	}

	/**
	 * Spawns a transient Static Mesh Actor showing the engine cube (CubeMeshPath) in World, as dragging the mesh into the
	 * level does. Name is the actor's object name base (made unique), or NAME_None for the default. Returns null if the
	 * mesh doesn't load or the actor can't be spawned.
	 */
	AStaticMeshActor* SpawnCubeActor(UWorld& World, const FVector& Location, FName Name = NAME_None);

	/** The section's Location, Rotation and Scale channels in ETransformChannel order; empty if the section does not expose all of them. */
	TArrayView<FMovieSceneDoubleChannel* const> GetTransformChannels(const UMovieScene3DTransformSection& Section);

	/**
	 * Adds a Transform track to the binding with one infinite Absolute section keyed to the given transform at frame 0,
	 * like a Transform track that already animates the actor. Returns nullptr if the track or section can't be made.
	 */
	UMovieScene3DTransformTrack* AddTransformTrackWithBaseTransform(UMovieScene& MovieScene, const FGuid& BindingId, const FVector& Location, const FRotator& Rotation);

	/**
	 * Adds a section the way Sequencer's "+Section > <blend type>" menu does with the play head at StartFrame: on a new
	 * row, above every other section's overlap priority, from StartFrame to the end of the playback range. Modifies the
	 * track as the menu does, which dirties the sequence's package.
	 */
	UMovieScene3DTransformSection* AddTransformSection(UMovieScene3DTransformTrack& Track, EMovieSceneBlendType BlendType, int32 StartFrame);

	/** "Add a new key at the current frame": keys every Transform channel at Frame with the value it has there. */
	void KeyAllTransformChannelsAtFrame(UMovieScene3DTransformSection& Section, int32 Frame);

	/** Sets a key on one channel, as typing a value into the Sequencer tree view at Frame does. */
	void SetTransformChannelKey(UMovieScene3DTransformSection& Section, ETransformChannel Channel, int32 Frame, double Value);
}
