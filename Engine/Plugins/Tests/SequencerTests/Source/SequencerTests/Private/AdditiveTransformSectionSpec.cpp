// Copyright Epic Games, Inc. All Rights Reserved.

#include "AdditiveTransformSectionSpec.h"

#include "Channels/MovieSceneDoubleChannel.h"
#include "Internationalization/Text.h"
#include "Engine/StaticMeshActor.h"
#include "LevelSequence.h"
#include "LevelSequenceActor.h"
#include "LevelSequencePlayer.h"
#include "MovieScene.h"
#include "MovieSceneObjectBindingID.h"
#include "Sections/MovieScene3DTransformSection.h"
#include "SequencerTestHelpers.h"
#include "SequencerTransientWorldTestSuite.h"
#include "Tracks/MovieScene3DTransformTrack.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AdditiveTransformSectionSpec)

/*
 * QMetry UE-TC-12444 steps -> Its (all under "UE-TC-12444 Additive Transform section"):
 *   Step 1 (precondition: +Section > Additive, key at the current frame, frame 120 values)
 *       -> "keys every channel of a new Additive section to zero at the current frame": the keys "Add a new key at the
 *          current frame" makes hold the Additive section's zero defaults. The section's row, priority, range and the
 *          frame-120 values are set by the test, so they are not asserted; that the section adds on top of the base and
 *          reaches the frame-120 values is proven by the blended playback below.
 *          (the nested BeforeEach and the reload It repeat these actions where they need the animated section)
 *   Step 2 (play from the beginning; Additive blends with the base; Details values after frame 120)
 *       -> "with the Additive section animated from frame 0 to 120.blends the Additive section with the base transform
 *          during playback"
 *   Step 3 (postcondition: Asset Actions > Reload discards the edits)
 *       -> "with the level sequence saved as an asset.discards the Additive section and its keys when the sequence is
 *          reloaded": the sequence with the cube's base Transform track is saved under the test content root, the step-1
 *          edits are made, then Asset Actions > Reload; the reloaded sequence has only the saved base section and plays
 *          the base transform at frames 120 and 140.
 *
 * The QMetry level isn't available, so the cube's base transform is derived from the expected values: base Location
 * (-850, 1170, 330) and Rotation (0, 0, 0) plus the Additive offset (X -300, Z 100, Roll 90) gives (-1150, 1170, 430)
 * and Roll 90. Every It plays the sequence in the suite's transient game world.
 */
namespace UE::SequencerTests::AdditiveTransformSection
{
	constexpr int32 FirstFrame = 0;
	constexpr int32 MiddleFrame = 60;
	constexpr int32 AdditiveKeyFrame = 120;
	constexpr int32 AfterAdditiveKeyFrame = 140;
	constexpr int32 PlaybackEndFrame = 150;

	const FVector BaseLocation(-850.0, 1170.0, 330.0);
	const FRotator BaseRotation(0.0, 0.0, 0.0);

	// Values typed into the Additive section at frame 120.
	constexpr double AdditiveLocationX = -300.0;
	constexpr double AdditiveLocationZ = 100.0;
	constexpr double AdditiveRotationRoll = 90.0;

	// Details panel values QMetry expects from frame 120 on.
	const FVector ExpectedBlendedLocation(-1150.0, 1170.0, 430.0);
	const FRotator ExpectedBlendedRotation(/*Pitch (Y)*/ 0.0, /*Yaw (Z)*/ 0.0, /*Roll (X)*/ 90.0);

	constexpr float Tolerance = 0.01f;
}

TSubclassOf<UModularTestSuite> UAdditiveTransformSectionSpec::GetTestSuite_Implementation() const
{
	return USequencerTransientWorldTestSuite::StaticClass();
}

FString UAdditiveTransformSectionSpec::GetTags_Implementation() const
{
	return TEXT("[Sequencer][TransformTrack][Blending][UE-TC-12444]");
}

void UAdditiveTransformSectionSpec::Setup_Implementation(UModularTestSuite* Suite)
{
	ActiveSuite = Cast<USequencerTransientWorldTestSuite>(Suite);
}

void UAdditiveTransformSectionSpec::Teardown_Implementation(UModularTestSuite* Suite)
{
	ActiveSuite.Reset();
}

USequencerTransientWorldTestSuite* UAdditiveTransformSectionSpec::RequireSuite()
{
	USequencerTransientWorldTestSuite* Suite = ActiveSuite.Get();
	RequireIsValid(TEXT("The spec runs in a SequencerTransientWorld suite"), Suite);
	return Suite;
}

bool UAdditiveTransformSectionSpec::AddAnimatedAdditiveSection(USequencerTransientWorldTestSuite& Suite) const
{
	using namespace UE::SequencerTests;
	using namespace UE::SequencerTests::AdditiveTransformSection;

	if (!Suite.TransformTrack)
	{
		return false;
	}
	Suite.AddedTransformSection = AddTransformSection(*Suite.TransformTrack, EMovieSceneBlendType::Additive, FirstFrame);
	if (!Suite.AddedTransformSection || GetTransformChannels(*Suite.AddedTransformSection).IsEmpty())
	{
		return false;
	}
	KeyAllTransformChannelsAtFrame(*Suite.AddedTransformSection, FirstFrame);
	SetTransformChannelKey(*Suite.AddedTransformSection, ETransformChannel::LocationX, AdditiveKeyFrame, AdditiveLocationX);
	SetTransformChannelKey(*Suite.AddedTransformSection, ETransformChannel::LocationZ, AdditiveKeyFrame, AdditiveLocationZ);
	SetTransformChannelKey(*Suite.AddedTransformSection, ETransformChannel::RotationX, AdditiveKeyFrame, AdditiveRotationRoll);
	return true;
}

void UAdditiveTransformSectionSpec::Define()
{
	using namespace UE::SequencerTests;
	using namespace UE::SequencerTests::AdditiveTransformSection;

	Describe(TEXT("UE-TC-12444 Additive Transform section"), [this]
	{
		BeforeEach([this]
		{
			USequencerTransientWorldTestSuite* Suite = RequireSuite();
			if (!Suite)
			{
				return;
			}
			RequireTrue(TEXT("A cube and a level sequence that possesses it were created"),
				Suite->CreateLevelSequenceWithCube(TEXT("AnimateAdditive"), TEXT("AnimateTransformSections_LS"), PlaybackEndFrame));
			if (HasFatalFailure())
			{
				return;
			}
			Suite->TransformTrack = AddTransformTrackWithBaseTransform(*Suite->Sequence->GetMovieScene(), Suite->CubeBindingId, BaseLocation, BaseRotation);
			RequireIsValid(TEXT("The cube's Transform track with its base section"), Suite->TransformTrack);
		});

		AfterEach([this]
		{
			if (USequencerTransientWorldTestSuite* Suite = ActiveSuite.Get())
			{
				Suite->DestroyTestContent();
			}
		});

		It(TEXT("keys every channel of a new Additive section to zero at the current frame"), [this]
		{
			USequencerTransientWorldTestSuite* Suite = RequireSuite();
			if (!Suite)
			{
				return;
			}
			RequireTrue(TEXT("+Section > Additive created a keyed Transform section"), AddAnimatedAdditiveSection(*Suite));
			if (HasFatalFailure())
			{
				return;
			}
			// "Add a new key at the current frame" keys each channel with the value the section evaluates to there. Making
			// the section Additive sets its channel defaults (UMovieScene3DTransformSection::SetBlendType), so every channel,
			// Scale included, is keyed to 0 at frame 0: the Additive section starts by adding nothing to the base transform.
			const UMovieScene& MovieScene = *Suite->Sequence->GetMovieScene();
			const FFrameNumber FirstTick = DisplayFrameToTick(MovieScene, FirstFrame);
			const TArrayView<FMovieSceneDoubleChannel* const> Channels = GetTransformChannels(*Suite->AddedTransformSection);
			for (int32 Index = 0; Index < NumTransformChannels; ++Index)
			{
				const TCHAR* ChannelName = GetTransformChannelName(Index);
				const TArrayView<const FFrameNumber> KeyTimes = Channels[Index]->GetTimes();
				const int32 FirstFrameKeyIndex = KeyTimes.Find(FirstTick);
				RequireTrue(FString::Printf(TEXT("Additive %s has a key at frame 0 (keys at %s)"), ChannelName, *DescribeKeyFrames(MovieScene, *Channels[Index])), FirstFrameKeyIndex != INDEX_NONE);
				if (HasFatalFailure())
				{
					return;
				}
				AssertEqual_Float(FString::Printf(TEXT("Additive %s key value at frame 0"), ChannelName), (float)Channels[Index]->GetValues()[FirstFrameKeyIndex].Value, 0.f, Tolerance);
			}
		});

		Describe(TEXT("with the Additive section animated from frame 0 to 120"), [this]
		{
			BeforeEach([this]
			{
				USequencerTransientWorldTestSuite* Suite = RequireSuite();
				if (!Suite)
				{
					return;
				}
				RequireTrue(TEXT("+Section > Additive created a keyed Transform section"), AddAnimatedAdditiveSection(*Suite));
				if (!HasFatalFailure())
				{
					RequireTrue(TEXT("A level sequence player and its actor were created"), Suite->CreateSequencePlayer());
				}
			});

			It(TEXT("blends the Additive section with the base transform during playback"), [this]
			{
				USequencerTransientWorldTestSuite* Suite = RequireSuite();
				if (!Suite)
				{
					return;
				}

				// The binding resolves to the cube, so the evaluated transform below is the cube's.
				const TArray<UObject*> BoundObjects = Suite->SequenceActor->GetSequencePlayer()->GetBoundObjects(
					FMovieSceneObjectBindingID(UE::MovieScene::FRelativeObjectBindingID(Suite->CubeBindingId)));
				AssertEqual_Int(TEXT("Objects bound to the AnimateAdditive binding"), BoundObjects.Num(), 1);
				AssertTrue(TEXT("The AnimateAdditive binding resolves to the cube"), BoundObjects.Contains(Suite->Cube));

				// "Play the sequence from the beginning": jump to frame 0, then play forward one frame at a time.
				TArray<FVector> Locations;
				TArray<FRotator> Rotations;
				Locations.SetNum(AfterAdditiveKeyFrame + 1);
				Rotations.SetNum(AfterAdditiveKeyFrame + 1);
				for (int32 Frame = FirstFrame; Frame <= AfterAdditiveKeyFrame; ++Frame)
				{
					const EUpdatePositionMethod UpdateMethod = Frame == FirstFrame ? EUpdatePositionMethod::Jump : EUpdatePositionMethod::Play;
					RequireTrue(FString::Printf(TEXT("The cube's transform is evaluated at frame %d"), Frame),
						Suite->EvaluateCubeTransformAtFrame(Frame, UpdateMethod, Locations[Frame], Rotations[Frame]));
					if (HasFatalFailure())
					{
						return;
					}
				}
				AddMessage(FString::Printf(TEXT("Evaluated cube transform: frame 0 L=%s R=%s; frame 60 L=%s R=%s; frame 120 L=%s R=%s; frame 140 L=%s R=%s"),
					*Locations[FirstFrame].ToString(), *Rotations[FirstFrame].ToString(),
					*Locations[MiddleFrame].ToString(), *Rotations[MiddleFrame].ToString(),
					*Locations[AdditiveKeyFrame].ToString(), *Rotations[AdditiveKeyFrame].ToString(),
					*Locations[AfterAdditiveKeyFrame].ToString(), *Rotations[AfterAdditiveKeyFrame].ToString()));

				// Frame 0: the Additive section adds nothing yet, so the cube has the base section's values.
				AssertEqual_Float(TEXT("Frame 0 Location.X (base)"), Locations[FirstFrame].X, BaseLocation.X, Tolerance);
				AssertEqual_Float(TEXT("Frame 0 Location.Y (base)"), Locations[FirstFrame].Y, BaseLocation.Y, Tolerance);
				AssertEqual_Float(TEXT("Frame 0 Location.Z (base)"), Locations[FirstFrame].Z, BaseLocation.Z, Tolerance);
				AssertEqual_Float(TEXT("Frame 0 Rotation.X (Roll)"), Rotations[FirstFrame].Roll, BaseRotation.Roll, Tolerance);
				AssertEqual_Float(TEXT("Frame 0 Rotation.Y (Pitch)"), Rotations[FirstFrame].Pitch, BaseRotation.Pitch, Tolerance);
				AssertEqual_Float(TEXT("Frame 0 Rotation.Z (Yaw)"), Rotations[FirstFrame].Yaw, BaseRotation.Yaw, Tolerance);

				// Frame 60: the blend is in progress, strictly between the base and the final values on X, Z and Roll.
				const FVector& MiddleLocation = Locations[MiddleFrame];
				const FRotator& MiddleRotation = Rotations[MiddleFrame];
				AssertTrue(FString::Printf(TEXT("Frame 60 Location.X %.3f is strictly between %.1f and %.1f"), MiddleLocation.X, ExpectedBlendedLocation.X, BaseLocation.X),
					MiddleLocation.X < BaseLocation.X - Tolerance && MiddleLocation.X > ExpectedBlendedLocation.X + Tolerance);
				AssertTrue(FString::Printf(TEXT("Frame 60 Location.Z %.3f is strictly between %.1f and %.1f"), MiddleLocation.Z, BaseLocation.Z, ExpectedBlendedLocation.Z),
					MiddleLocation.Z > BaseLocation.Z + Tolerance && MiddleLocation.Z < ExpectedBlendedLocation.Z - Tolerance);
				AssertTrue(FString::Printf(TEXT("Frame 60 Rotation.X (Roll) %.3f is strictly between %.1f and %.1f"), MiddleRotation.Roll, BaseRotation.Roll, ExpectedBlendedRotation.Roll),
					MiddleRotation.Roll > BaseRotation.Roll + Tolerance && MiddleRotation.Roll < ExpectedBlendedRotation.Roll - Tolerance);
				AssertEqual_Float(TEXT("Frame 60 Location.Y is unchanged"), MiddleLocation.Y, ExpectedBlendedLocation.Y, Tolerance);

				// Frames 0..120: translates on X and Z and rotates on X (Roll) only, moving towards the final values every frame.
				bool bMovesTowardsFinalValues = true;
				bool bOtherAxesFixed = true;
				FString FirstViolation;
				for (int32 Frame = FirstFrame + 1; Frame <= AdditiveKeyFrame; ++Frame)
				{
					const bool bFrameMovesTowardsFinalValues = Locations[Frame].X <= Locations[Frame - 1].X + Tolerance
						&& Locations[Frame].Z >= Locations[Frame - 1].Z - Tolerance
						&& Rotations[Frame].Roll >= Rotations[Frame - 1].Roll - Tolerance;
					const bool bFrameOtherAxesFixed = FMath::IsNearlyEqual(Locations[Frame].Y, ExpectedBlendedLocation.Y, (double)Tolerance)
						&& FMath::IsNearlyEqual(Rotations[Frame].Pitch, 0.0, (double)Tolerance)
						&& FMath::IsNearlyEqual(Rotations[Frame].Yaw, 0.0, (double)Tolerance);
					if ((!bFrameMovesTowardsFinalValues || !bFrameOtherAxesFixed) && FirstViolation.IsEmpty())
					{
						FirstViolation = FString::Printf(TEXT("frame %d L=%s R=%s (previous L=%s R=%s)"), Frame,
							*Locations[Frame].ToString(), *Rotations[Frame].ToString(), *Locations[Frame - 1].ToString(), *Rotations[Frame - 1].ToString());
					}
					bMovesTowardsFinalValues &= bFrameMovesTowardsFinalValues;
					bOtherAxesFixed &= bFrameOtherAxesFixed;
				}
				AssertTrue(FString::Printf(TEXT("From frame 0 to 120 X decreases, Z and Roll increase every frame%s%s"), FirstViolation.IsEmpty() ? TEXT("") : TEXT("; first violation at "), *FirstViolation), bMovesTowardsFinalValues);
				AssertTrue(TEXT("From frame 0 to 120 Location.Y, Pitch and Yaw stay at their base values"), bOtherAxesFixed);

				// Frame 120 and after: the QMetry expected Details panel values.
				for (const int32 Frame : { AdditiveKeyFrame, AfterAdditiveKeyFrame })
				{
					AssertEqual_Float(FString::Printf(TEXT("Frame %d Location.X"), Frame), Locations[Frame].X, ExpectedBlendedLocation.X, Tolerance);
					AssertEqual_Float(FString::Printf(TEXT("Frame %d Location.Y"), Frame), Locations[Frame].Y, ExpectedBlendedLocation.Y, Tolerance);
					AssertEqual_Float(FString::Printf(TEXT("Frame %d Location.Z"), Frame), Locations[Frame].Z, ExpectedBlendedLocation.Z, Tolerance);
					AssertEqual_Float(FString::Printf(TEXT("Frame %d Rotation.X (Roll)"), Frame), Rotations[Frame].Roll, ExpectedBlendedRotation.Roll, Tolerance);
					AssertEqual_Float(FString::Printf(TEXT("Frame %d Rotation.Y (Pitch)"), Frame), Rotations[Frame].Pitch, ExpectedBlendedRotation.Pitch, Tolerance);
					AssertEqual_Float(FString::Printf(TEXT("Frame %d Rotation.Z (Yaw)"), Frame), Rotations[Frame].Yaw, ExpectedBlendedRotation.Yaw, Tolerance);
				}
			});
		});

		Describe(TEXT("with the level sequence saved as an asset"), [this]
		{
			BeforeEach([this]
			{
				USequencerTransientWorldTestSuite* Suite = RequireSuite();
				if (Suite)
				{
					RequireTrue(FString::Printf(TEXT("The level sequence with the cube's base Transform track is saved under %s"), *GetTestContentRoot()),
						Suite->SaveSequenceAsAsset(GetTestContentRoot()));
				}
			});

			AfterEach([this]
			{
				if (USequencerTransientWorldTestSuite* Suite = ActiveSuite.Get())
				{
					Suite->DeleteSavedSequenceAsset();
				}
			});

			It(TEXT("discards the Additive section and its keys when the sequence is reloaded"), [this]
			{
				USequencerTransientWorldTestSuite* Suite = RequireSuite();
				if (!Suite)
				{
					return;
				}

				// The step-1 edits on the saved sequence: +Section > Additive, keys at frame 0 and frame 120.
				RequireTrue(TEXT("+Section > Additive created a keyed Transform section"), AddAnimatedAdditiveSection(*Suite));
				if (HasFatalFailure())
				{
					return;
				}
				RequireTrue(TEXT("Editing the saved sequence leaves its package with unsaved changes"), Suite->Sequence->GetPackage()->IsDirty());
				RequireTrue(TEXT("A level sequence player and its actor were created for the edited sequence"), Suite->CreateSequencePlayer());
				if (HasFatalFailure())
				{
					return;
				}
				FVector EditedLocation;
				FRotator EditedRotation;
				RequireTrue(TEXT("The edited sequence is evaluated at frame 120"), Suite->EvaluateCubeTransformAtFrame(AdditiveKeyFrame, EUpdatePositionMethod::Jump, EditedLocation, EditedRotation));
				RequireEqual_Float(TEXT("Before the reload, the edits are in effect: frame 120 Location.X is blended"), EditedLocation.X, ExpectedBlendedLocation.X, Tolerance);
				if (HasFatalFailure())
				{
					return;
				}
				const TWeakObjectPtr<ULevelSequence> EditedSequence = Suite->Sequence;

				// Content Browser > Asset Actions > Reload, discarding the unsaved changes.
				FText ReloadError;
				const bool bReloaded = Suite->ReloadSequenceAsset(ReloadError);
				RequireTrue(FString::Printf(TEXT("Asset Actions > Reload reloads the saved sequence%s%s"), ReloadError.IsEmpty() ? TEXT("") : TEXT(": "), *ReloadError.ToString()), bReloaded);
				if (HasFatalFailure())
				{
					return;
				}
				ULevelSequence* ReloadedSequence = Suite->Sequence;
				AssertTrue(TEXT("Reload replaced the edited sequence object with the one loaded from disk"), ReloadedSequence != EditedSequence.Get());
				AssertFalse(TEXT("The reloaded sequence has no unsaved changes"), ReloadedSequence->GetPackage()->IsDirty());

				UMovieScene3DTransformTrack* ReloadedTrack = ReloadedSequence->GetMovieScene()->FindTrack<UMovieScene3DTransformTrack>(Suite->CubeBindingId);
				RequireIsValid(TEXT("The reloaded sequence has the cube's saved Transform track"), ReloadedTrack);
				if (!ReloadedTrack)
				{
					return;
				}
				const TArray<UMovieSceneSection*>& ReloadedSections = ReloadedTrack->GetAllSections();
				const bool bHasAdditiveSection = ReloadedSections.ContainsByPredicate([](const UMovieSceneSection* Section)
				{
					return Section && Section->GetBlendType().IsValid() && Section->GetBlendType().Get() == EMovieSceneBlendType::Additive;
				});
				AssertEqual_Int(TEXT("The reloaded Transform track has only the saved base section"), ReloadedSections.Num(), 1);
				AssertFalse(TEXT("The reloaded Transform track has no Additive section"), bHasAdditiveSection);

				// Played back, the reloaded sequence holds the saved base transform where the Additive keys were.
				RequireTrue(TEXT("A level sequence player and its actor were created for the reloaded sequence"), Suite->CreateSequencePlayer());
				if (HasFatalFailure())
				{
					return;
				}
				const TArray<UObject*> BoundObjects = Suite->SequenceActor->GetSequencePlayer()->GetBoundObjects(
					FMovieSceneObjectBindingID(UE::MovieScene::FRelativeObjectBindingID(Suite->CubeBindingId)));
				RequireTrue(TEXT("The reloaded sequence's binding resolves to the cube"), BoundObjects.Num() == 1 && BoundObjects[0] == Suite->Cube);
				for (const int32 Frame : { AdditiveKeyFrame, AfterAdditiveKeyFrame })
				{
					FVector Location;
					FRotator Rotation;
					RequireTrue(FString::Printf(TEXT("The reloaded sequence is evaluated at frame %d"), Frame), Suite->EvaluateCubeTransformAtFrame(Frame, EUpdatePositionMethod::Jump, Location, Rotation));
					if (HasFatalFailure())
					{
						return;
					}
					AddMessage(FString::Printf(TEXT("Reloaded sequence, frame %d: L=%s R=%s"), Frame, *Location.ToString(), *Rotation.ToString()));
					AssertEqual_Float(FString::Printf(TEXT("After the reload, frame %d Location.X is the saved base"), Frame), Location.X, BaseLocation.X, Tolerance);
					AssertEqual_Float(FString::Printf(TEXT("After the reload, frame %d Location.Y is the saved base"), Frame), Location.Y, BaseLocation.Y, Tolerance);
					AssertEqual_Float(FString::Printf(TEXT("After the reload, frame %d Location.Z is the saved base"), Frame), Location.Z, BaseLocation.Z, Tolerance);
					AssertEqual_Float(FString::Printf(TEXT("After the reload, frame %d Rotation.X (Roll) is the saved base"), Frame), Rotation.Roll, BaseRotation.Roll, Tolerance);
					AssertEqual_Float(FString::Printf(TEXT("After the reload, frame %d Rotation.Y (Pitch) is the saved base"), Frame), Rotation.Pitch, BaseRotation.Pitch, Tolerance);
					AssertEqual_Float(FString::Printf(TEXT("After the reload, frame %d Rotation.Z (Yaw) is the saved base"), Frame), Rotation.Yaw, BaseRotation.Yaw, Tolerance);
				}
			});
		});
	});
}
