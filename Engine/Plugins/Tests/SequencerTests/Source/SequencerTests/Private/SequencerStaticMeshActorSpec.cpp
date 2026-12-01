// Copyright Epic Games, Inc. All Rights Reserved.

#include "SequencerStaticMeshActorSpec.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Channels/MovieSceneBoolChannel.h"
#include "Channels/MovieSceneDoubleChannel.h"
#include "Channels/MovieSceneObjectPathChannel.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "ISequencer.h"
#include "LevelSequence.h"
#include "LevelSequenceEditorBlueprintLibrary.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "MovieScene.h"
#include "MovieScenePossessable.h"
#include "Sections/MovieScene3DTransformSection.h"
#include "Sections/MovieSceneBoolSection.h"
#include "Sections/MovieSceneObjectPropertySection.h"
#include "SequencerCommands.h"
#include "SequencerEditorTestSuite.h"
#include "SequencerTestHelpers.h"
#include "Tracks/MovieScene3DTransformTrack.h"
#include "Tracks/MovieSceneObjectPropertyTrack.h"
#include "Tracks/MovieSceneVisibilityTrack.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SequencerStaticMeshActorSpec)

/*
 * QMetry UE-TC-12654 steps -> Its (paths below the Describe "UE-TC-12654 Sequencer - Static Mesh - Basics"):
 *   Step 1 (preconditions: create and open a Level Sequence, SM_Cube in the level) -> outer BeforeEach; that the new
 *          sequence takes the project's default display rate, tick resolution and playback range is asserted in
 *          "binds a Static Mesh Actor with a Transform track when it is added to a new sequence". QMetry's "frame 149" is the
 *          last frame of that default range (5 s at 30 fps in a stock project); the Its derive it from the project settings.
 *   Step 2 (Add Actor > SM_Cube adds a binding with a Transform track) -> "binds a Static Mesh Actor with a Transform
 *          track when it is added to a new sequence".
 *   Step 3 (key, To End, gizmo move/rotate/scale, 's', play) -> "with SM_Cube bound.animates the cube's location,
 *          rotation and scale from the first to the last frame".
 *   Step 4 (Actor Hidden In Game track keyed at 60 and 90, play) -> "with SM_Cube bound.hides the cube from frame 90 when
 *          Actor Hidden In Game is keyed visible at frame 60 and hidden at frame 90".
 *   Step 5 (+Track > StaticMeshComponent0) -> "with SM_Cube bound.adds StaticMeshComponent0 as a binding under the cube".
 *   Step 6 (Static Mesh track keyed Cube at 0 and Cone at 60, play) -> "with SM_Cube bound.with StaticMeshComponent0
 *          bound.switches the cube's mesh to Cone at frame 60 when Static Mesh is keyed Cube at the first frame and Cone at
 *          frame 60".
 *   Step 7 (postcondition: delete the Level Sequence) -> "with SM_Cube bound.deletes the level sequence asset and closes
 *          Sequencer on it": Content Browser > Delete with Sequencer still open; the delete itself must close Sequencer.
 *          Every other It deletes the sequence in the outer AfterEach.
 *   Steps 3, 4 and 6 scrub with ISequencer::SetLocalTime; the playhead frame is not read back (the test set it), the
 *   frames of the keys the key commands create are asserted instead.
 */

namespace UE::SequencerTests::StaticMeshActor
{
	const TCHAR* const ConeMeshPath = TEXT("/Engine/BasicShapes/Cone.Cone");
	const TCHAR* const CubeComponentName = TEXT("StaticMeshComponent0");
	const FName HiddenPropertyName(TEXT("bHidden"));
	const FName StaticMeshPropertyName(TEXT("StaticMesh"));

	// Frames QMetry steps 4 and 6 key at; the project's default playback range must contain them.
	constexpr int32 VisibleKeyFrame = 60;
	constexpr int32 HiddenKeyFrame = 90;
	constexpr int32 ConeKeyFrame = 60;

	// The gizmo edit applied to the cube at the last frame.
	const FVector GizmoTranslation(300.0, 200.0, 100.0);
	const FRotator GizmoRotation(0.0, 45.0, 0.0);
	const FVector GizmoScale(1.0, 1.0, 1.0);

	constexpr float LocationTolerance = 0.01f;
	constexpr float AngleTolerance = 0.01f;
	constexpr float ScaleTolerance = 0.001f;

	/** "X=1.000 Y=2.000 Z=3.000", for messages. */
	FString DescribeVector(const FVector& Vector)
	{
		return FString::Printf(TEXT("X=%.3f Y=%.3f Z=%.3f"), Vector.X, Vector.Y, Vector.Z);
	}

	int32 CountBindings(const UMovieScene* MovieScene)
	{
		return MovieScene->GetBindings().Num();
	}

	/** Moves, rotates or scales an actor the way the viewport gizmo does; the gizmo pivot sits on the selected actor and follows it. */
	void ApplyGizmoDelta(AActor* Actor, const FVector* Translation, const FRotator* Rotation, const FVector* Scale)
	{
		GLevelEditorModeTools().SetPivotLocation(Actor->GetActorLocation(), /*bIncGridBase*/ false);
		GEditor->ApplyDeltaToActor(Actor, /*bDelta*/ true, Translation, Rotation, Scale);
	}
}

using namespace UE::SequencerTests;

TSubclassOf<UModularTestSuite> USequencerStaticMeshActorSpec::GetTestSuite_Implementation() const
{
	return USequencerEditorTestSuite::StaticClass();
}

FString USequencerStaticMeshActorSpec::GetTags_Implementation() const
{
	return TEXT("[Sequencer][StaticMesh][UE-TC-12654]");
}

float USequencerStaticMeshActorSpec::GetPhaseTimeout_Implementation() const
{
	return 120.f;
}

void USequencerStaticMeshActorSpec::Setup_Implementation(UModularTestSuite* Suite)
{
	ActiveSuite = Cast<USequencerEditorTestSuite>(Suite);
}

void USequencerStaticMeshActorSpec::Teardown_Implementation(UModularTestSuite* Suite)
{
	ActiveSuite.Reset();
}

USequencerEditorTestSuite* USequencerStaticMeshActorSpec::RequireSuite()
{
	USequencerEditorTestSuite* Suite = ActiveSuite.Get();
	RequireIsValid(TEXT("The spec runs bound to a USequencerEditorTestSuite"), Suite);
	if (Suite)
	{
		RequireTrue(TEXT("The suite holds the test's Level Sequence and SM_Cube"), Suite->GetMovieScene() != nullptr && Suite->GetCube() != nullptr);
	}
	return HasFatalFailure() ? nullptr : Suite;
}

void USequencerStaticMeshActorSpec::Define()
{
	using namespace UE::SequencerTests::StaticMeshActor;

	Describe(TEXT("UE-TC-12654 Sequencer - Static Mesh - Basics"), [this]()
	{
		BeforeEach([this]()
		{
			USequencerEditorTestSuite* Suite = ActiveSuite.Get();
			RequireIsValid(TEXT("The spec runs bound to a USequencerEditorTestSuite"), Suite);
			if (Suite)
			{
				Suite->CreateLevelSequenceWithCube(*this);
			}
		});

		AfterEach([this]()
		{
			if (USequencerEditorTestSuite* Suite = ActiveSuite.Get())
			{
				Suite->DeleteCreatedContent(*this);
			}
		});

		It(TEXT("binds a Static Mesh Actor with a Transform track when it is added to a new sequence"), [this]()
		{
			USequencerEditorTestSuite* Suite = RequireSuite();
			if (!Suite)
			{
				return;
			}
			UMovieScene* MovieScene = Suite->GetMovieScene();

			// The Level Sequence factory and ULevelSequence::Initialize apply the project's defaults; the other Its key at
			// the first and last frames of that range.
			const FNewLevelSequenceDefaults& Defaults = Suite->GetNewLevelSequenceDefaults();
			AddMessage(FString::Printf(TEXT("Project defaults for a new Level Sequence: %s, tick resolution %s, display frames %d..%d"),
				*Defaults.DisplayRate.ToPrettyText().ToString(), *Defaults.TickResolution.ToPrettyText().ToString(), Defaults.FirstFrame, Defaults.LastFrame));
			AssertTrue(FString::Printf(TEXT("A new Level Sequence uses the project's default display rate %s (got %s)"), *Defaults.DisplayRate.ToPrettyText().ToString(), *MovieScene->GetDisplayRate().ToPrettyText().ToString()),
				MovieScene->GetDisplayRate() == Defaults.DisplayRate);
			AssertTrue(FString::Printf(TEXT("A new Level Sequence uses the project's default tick resolution %s (got %s)"), *Defaults.TickResolution.ToPrettyText().ToString(), *MovieScene->GetTickResolution().ToPrettyText().ToString()),
				MovieScene->GetTickResolution() == Defaults.TickResolution);
			const TRange<FFrameNumber> PlaybackRange = MovieScene->GetPlaybackRange();
			AssertEqual_Int(TEXT("A new Level Sequence's playback starts at the project's default start time (ticks)"),
				UE::MovieScene::DiscreteInclusiveLower(PlaybackRange).Value, UE::MovieScene::DiscreteInclusiveLower(Defaults.PlaybackRange).Value);
			AssertEqual_Int(TEXT("A new Level Sequence's playback ends after the project's default duration (ticks)"),
				UE::MovieScene::DiscreteExclusiveUpper(PlaybackRange).Value, UE::MovieScene::DiscreteExclusiveUpper(Defaults.PlaybackRange).Value);
			AssertEqual_Int(TEXT("A new Level Sequence has no bindings"), CountBindings(MovieScene), 0);

			// +Add > Actor To Sequencer > SM_Cube.
			const FGuid Binding = Suite->AddCubeToSequencer(*this);
			if (!Binding.IsValid())
			{
				return;
			}
			AssertEqual_Int(TEXT("Adding SM_Cube gives the sequence one binding"), CountBindings(MovieScene), 1);

			const FMovieScenePossessable* Possessable = MovieScene->FindPossessable(Binding);
			RequireTrue(TEXT("The SM_Cube binding is a possessable"), Possessable != nullptr);
			if (!Possessable)
			{
				return;
			}
			AssertEqual_String(TEXT("The binding is named SM_Cube"), Possessable->GetName(), CubeActorLabel);
			AssertTrue(TEXT("The binding is for a StaticMeshActor"), Possessable->GetPossessedObjectClass() == AStaticMeshActor::StaticClass());

			ISequencer* Sequencer = Suite->RequireSequencer(*this);
			if (!Sequencer)
			{
				return;
			}
			const TArrayView<TWeakObjectPtr<>> BoundObjects = Sequencer->FindObjectsInCurrentSequence(Binding);
			AssertEqual_Int(TEXT("The SM_Cube binding resolves to one object"), BoundObjects.Num(), 1);
			AssertTrue(TEXT("The SM_Cube binding resolves to SM_Cube"), BoundObjects.Num() == 1 && BoundObjects[0].Get() == Suite->GetCube());

			const FMovieSceneBinding* SceneBinding = MovieScene->FindBinding(Binding);
			RequireTrue(TEXT("The movie scene has the SM_Cube binding"), SceneBinding != nullptr);
			if (!SceneBinding)
			{
				return;
			}
			int32 NumTransformTracks = 0;
			for (const UMovieSceneTrack* Track : SceneBinding->GetTracks())
			{
				NumTransformTracks += Track && Track->IsA<UMovieScene3DTransformTrack>() ? 1 : 0;
			}
			AssertEqual_Int(TEXT("Adding the Static Mesh Actor creates one Transform track"), NumTransformTracks, 1);
			AddMessage(FString::Printf(TEXT("SM_Cube binding %s has %d track(s)"), *Binding.ToString(), SceneBinding->GetTracks().Num()));
		});

		Describe(TEXT("with SM_Cube bound"), [this]()
		{
			BeforeEach([this]()
			{
				USequencerEditorTestSuite* Suite = RequireSuite();
				if (!Suite)
				{
					return;
				}
				const FNewLevelSequenceDefaults& Defaults = Suite->GetNewLevelSequenceDefaults();
				RequireTrue(FString::Printf(TEXT("The project's default playback range (frames %d..%d) contains the frames QMetry keys at (%d..%d)"), Defaults.FirstFrame, Defaults.LastFrame, VisibleKeyFrame, HiddenKeyFrame),
					Defaults.FirstFrame < FMath::Min(VisibleKeyFrame, ConeKeyFrame) - 1 && Defaults.LastFrame > HiddenKeyFrame);
				if (!HasFatalFailure())
				{
					Suite->AddCubeToSequencer(*this);
				}
			});

			It(TEXT("animates the cube's location, rotation and scale from the first to the last frame"), [this]()
			{
				USequencerEditorTestSuite* Suite = RequireSuite();
				if (!Suite)
				{
					return;
				}
				AStaticMeshActor* Cube = Suite->GetCube();
				const UMovieScene& MovieScene = *Suite->GetMovieScene();
				const FSequencerCommands& Commands = FSequencerCommands::Get();
				// QMetry's frames 0 and 149: the first and last frames of the project's default playback range.
				const int32 FirstFrame = Suite->GetNewLevelSequenceDefaults().FirstFrame;
				const int32 LastFrame = Suite->GetNewLevelSequenceDefaults().LastFrame;
				const int32 MiddleFrame = (FirstFrame + LastFrame + 1) / 2;

				// Add a new key at the current time (the first frame) on the Transform track, with SM_Cube selected.
				GEditor->SelectNone(/*bNoteSelectionChange*/ true, /*bDeselectBSPSurfs*/ true);
				GEditor->SelectActor(Cube, /*bInSelected*/ true, /*bNotify*/ true);
				RequireTrue(TEXT("To Front runs"), Suite->ExecuteSequencerCommand(*this, Commands.JumpToStart));
				RequireEqual_Int(FString::Printf(TEXT("To Front puts the playhead on the first frame (%d)"), FirstFrame), Suite->GetCurrentDisplayFrame(*this), FirstFrame);
				const FTransform StartTransform = Cube->GetActorTransform();
				RequireTrue(TEXT("The transform key command runs at the first frame"), Suite->ExecuteSequencerCommand(*this, Commands.AddTransformKey));

				RequireTrue(TEXT("To End runs"), Suite->ExecuteSequencerCommand(*this, Commands.JumpToEnd));
				AssertEqual_Int(FString::Printf(TEXT("To End puts the playhead on the last frame (%d)"), LastFrame), Suite->GetCurrentDisplayFrame(*this), LastFrame);

				ApplyGizmoDelta(Cube, &GizmoTranslation, nullptr, nullptr);
				ApplyGizmoDelta(Cube, nullptr, &GizmoRotation, nullptr);
				ApplyGizmoDelta(Cube, nullptr, nullptr, &GizmoScale);
				const FTransform EndTransform = Cube->GetActorTransform();
				const FVector ExpectedGizmoLocation = StartTransform.GetLocation() + GizmoTranslation;
				AssertTrue(FString::Printf(TEXT("Gizmo translation moved SM_Cube to %s (got %s)"), *DescribeVector(ExpectedGizmoLocation), *DescribeVector(EndTransform.GetLocation())),
					EndTransform.GetLocation().Equals(ExpectedGizmoLocation, LocationTolerance));
				AssertTrue(FString::Printf(TEXT("Gizmo rotation turned SM_Cube to yaw 45 (got %s)"), *EndTransform.Rotator().ToString()), FMath::IsNearlyEqual(EndTransform.Rotator().Yaw, StartTransform.Rotator().Yaw + GizmoRotation.Yaw, AngleTolerance));
				AssertGreaterThan_Float(TEXT("Gizmo scale grew SM_Cube"), EndTransform.GetScale3D().X, StartTransform.GetScale3D().X + 0.5f);

				// Press 's' (Add Transform Key) at the last frame.
				RequireTrue(TEXT("'s' (Add Transform Key) runs at the last frame"), Suite->ExecuteSequencerCommand(*this, Commands.AddTransformKey));

				// The Transform track holds keys at the first and last frames on every channel.
				UMovieScene3DTransformTrack* TransformTrack = MovieScene.FindTrack<UMovieScene3DTransformTrack>(Suite->GetCubeBinding());
				RequireIsValid(TEXT("SM_Cube has a Transform track"), TransformTrack);
				if (!TransformTrack)
				{
					return;
				}
				AssertEqual_Int(TEXT("The Transform track has one section"), TransformTrack->GetAllSections().Num(), 1);
				if (UMovieScene3DTransformSection* Section = GetFirstSection<UMovieScene3DTransformSection>(*TransformTrack))
				{
					const TArrayView<FMovieSceneDoubleChannel*> Channels = Section->GetChannelProxy().GetChannels<FMovieSceneDoubleChannel>();
					AssertEqual_Int(TEXT("The transform section has 9 channels"), Channels.Num(), NumTransformChannels);
					for (int32 Index = 0; Index < Channels.Num() && Index < NumTransformChannels; ++Index)
					{
						const TArrayView<const FFrameNumber> KeyTicks = Channels[Index]->GetData().GetTimes();
						AssertTrue(FString::Printf(TEXT("%s is keyed at frames %d and %d (keys at %s)"), GetTransformChannelName(Index), FirstFrame, LastFrame, *DescribeKeyFrames(MovieScene, *Channels[Index])),
							KeyTicks.Num() == 2 && KeyTicks[0] == DisplayFrameToTick(MovieScene, FirstFrame) && KeyTicks[1] == DisplayFrameToTick(MovieScene, LastFrame));
					}
				}

				// Play from the beginning: SM_Cube starts at the first-frame transform, is between the keys mid-way, and ends at the gizmo transform.
				RequireTrue(TEXT("To Front runs before playback"), Suite->ExecuteSequencerCommand(*this, Commands.JumpToStart));
				Suite->ScrubToFrame(*this, FirstFrame);
				const FTransform FirstFrameTransform = Cube->GetActorTransform();
				AssertTrue(FString::Printf(TEXT("SM_Cube at the first frame location: expected %s, got %s"), *DescribeVector(StartTransform.GetLocation()), *DescribeVector(FirstFrameTransform.GetLocation())),
					FirstFrameTransform.GetLocation().Equals(StartTransform.GetLocation(), LocationTolerance));
				AssertTrue(FString::Printf(TEXT("SM_Cube at the first frame rotation: expected %s, got %s"), *StartTransform.Rotator().ToString(), *FirstFrameTransform.Rotator().ToString()),
					FirstFrameTransform.Rotator().Equals(StartTransform.Rotator(), AngleTolerance));
				AssertTrue(FString::Printf(TEXT("SM_Cube at the first frame scale: expected %s, got %s"), *DescribeVector(StartTransform.GetScale3D()), *DescribeVector(FirstFrameTransform.GetScale3D())),
					FirstFrameTransform.GetScale3D().Equals(StartTransform.GetScale3D(), ScaleTolerance));

				Suite->ScrubToFrame(*this, MiddleFrame);
				const FVector MidLocation = Cube->GetActorLocation();
				const double MidYaw = Cube->GetActorRotation().Yaw;
				const double MidScale = Cube->GetActorScale3D().X;
				AssertTrue(FString::Printf(TEXT("SM_Cube's frame %d location lies strictly between the keys (got %s)"), MiddleFrame, *DescribeVector(MidLocation)),
					MidLocation.X > StartTransform.GetLocation().X + 1.0 && MidLocation.X < EndTransform.GetLocation().X - 1.0);
				AssertTrue(FString::Printf(TEXT("SM_Cube's frame %d yaw lies strictly between the keys (got %f)"), MiddleFrame, MidYaw),
					MidYaw > StartTransform.Rotator().Yaw + 1.0 && MidYaw < EndTransform.Rotator().Yaw - 1.0);
				AssertTrue(FString::Printf(TEXT("SM_Cube's frame %d scale lies strictly between the keys (got %f)"), MiddleFrame, MidScale),
					MidScale > StartTransform.GetScale3D().X + 0.01 && MidScale < EndTransform.GetScale3D().X - 0.01);

				Suite->ScrubToFrame(*this, LastFrame);
				const FTransform LastFrameTransform = Cube->GetActorTransform();
				AssertTrue(FString::Printf(TEXT("SM_Cube at the last frame location: expected %s, got %s"), *DescribeVector(EndTransform.GetLocation()), *DescribeVector(LastFrameTransform.GetLocation())),
					LastFrameTransform.GetLocation().Equals(EndTransform.GetLocation(), LocationTolerance));
				AssertTrue(FString::Printf(TEXT("SM_Cube at the last frame rotation: expected %s, got %s"), *EndTransform.Rotator().ToString(), *LastFrameTransform.Rotator().ToString()),
					LastFrameTransform.Rotator().Equals(EndTransform.Rotator(), AngleTolerance));
				AssertTrue(FString::Printf(TEXT("SM_Cube at the last frame scale: expected %s, got %s"), *DescribeVector(EndTransform.GetScale3D()), *DescribeVector(LastFrameTransform.GetScale3D())),
					LastFrameTransform.GetScale3D().Equals(EndTransform.GetScale3D(), ScaleTolerance));
			});

			It(TEXT("hides the cube from frame 90 when Actor Hidden In Game is keyed visible at frame 60 and hidden at frame 90"), [this]()
			{
				USequencerEditorTestSuite* Suite = RequireSuite();
				if (!Suite)
				{
					return;
				}
				AStaticMeshActor* Cube = Suite->GetCube();

				// Scrub to frame 60, +Track > Actor Hidden In Game.
				Suite->ScrubToFrame(*this, VisibleKeyFrame);
				RequireTrue(TEXT("+Track offers Actor Hidden In Game (bHidden is keyable)"), Suite->CanKeyProperty(*this, Cube, HiddenPropertyName));
				AssertFalse(TEXT("SM_Cube starts visible"), Cube->IsHidden());
				Suite->AddPropertyTrack(*this, Cube, HiddenPropertyName);

				UMovieSceneVisibilityTrack* VisibilityTrack = Suite->GetMovieScene()->FindTrack<UMovieSceneVisibilityTrack>(Suite->GetCubeBinding());
				RequireIsValid(TEXT("+Track > Actor Hidden In Game adds a Visibility track to SM_Cube"), VisibilityTrack);
				if (!VisibilityTrack)
				{
					return;
				}
				AssertEqual_Name(TEXT("The Visibility track animates bHidden"), VisibilityTrack->GetPropertyName(), HiddenPropertyName);

				// Add a new key at the current time (frame 60): visible.
				Suite->KeyPropertyAtCurrentTime(*this, Cube, HiddenPropertyName);

				// Scrub to frame 90, uncheck Visibility: a hidden key.
				Suite->ScrubToFrame(*this, HiddenKeyFrame);
				Cube->SetActorHiddenInGame(true);
				Suite->KeyPropertyAtCurrentTime(*this, Cube, HiddenPropertyName);

				UMovieSceneBoolSection* Section = GetFirstSection<UMovieSceneBoolSection>(*VisibilityTrack);
				RequireIsValid(TEXT("The Visibility track has a section"), Section);
				if (!Section)
				{
					return;
				}
				const FMovieSceneBoolChannel* Channel = Section->GetChannelProxy().GetChannel<FMovieSceneBoolChannel>(0);
				RequireTrue(TEXT("The Visibility section has a bool channel"), Channel != nullptr);
				if (!Channel)
				{
					return;
				}
				const TArrayView<const FFrameNumber> KeyTicks = Channel->GetData().GetTimes();
				const TArrayView<const bool> KeyValues = Channel->GetData().GetValues();
				RequireEqual_Int(FString::Printf(TEXT("The Visibility channel has two keys (at frames %s)"), *DescribeKeyFrames(*Suite->GetMovieScene(), *Channel)), KeyTicks.Num(), 2);
				AssertEqual_Int(TEXT("The first visibility key is at frame 60"), TickToDisplayFrame(*Suite->GetMovieScene(), KeyTicks[0]), VisibleKeyFrame);
				AssertTrue(TEXT("The frame-60 key is visible"), KeyValues[0]);
				AssertEqual_Int(TEXT("The second visibility key is at frame 90"), TickToDisplayFrame(*Suite->GetMovieScene(), KeyTicks[1]), HiddenKeyFrame);
				AssertFalse(TEXT("The frame-90 key is hidden"), KeyValues[1]);

				// Play from the beginning: SM_Cube disappears at frame 90.
				struct FHiddenAtFrame { int32 Frame; bool bHidden; };
				const FNewLevelSequenceDefaults& Defaults = Suite->GetNewLevelSequenceDefaults();
				const FHiddenAtFrame ExpectedHiddenStates[] = { { Defaults.FirstFrame, false }, { VisibleKeyFrame, false }, { HiddenKeyFrame - 1, false }, { HiddenKeyFrame, true }, { Defaults.LastFrame, true } };
				for (const FHiddenAtFrame& Expected : ExpectedHiddenStates)
				{
					Suite->ScrubToFrame(*this, Expected.Frame);
					AssertEqual_Int(FString::Printf(TEXT("SM_Cube hidden-in-game state at frame %d (1 = hidden)"), Expected.Frame), Cube->IsHidden() ? 1 : 0, Expected.bHidden ? 1 : 0);
				}
			});

			It(TEXT("adds StaticMeshComponent0 as a binding under the cube"), [this]()
			{
				USequencerEditorTestSuite* Suite = RequireSuite();
				if (!Suite)
				{
					return;
				}
				UStaticMeshComponent* Component = Suite->GetCube()->GetStaticMeshComponent();
				UMovieScene* MovieScene = Suite->GetMovieScene();
				RequireEqual_Name(TEXT("SM_Cube's mesh component is StaticMeshComponent0"), Component->GetFName(), CubeComponentName);
				const int32 NumBindingsBefore = CountBindings(MovieScene);

				// +Track > StaticMeshComponent0.
				const FGuid ComponentBinding = Suite->AddComponentBinding(*this, Component);
				RequireTrue(TEXT("StaticMeshComponent0 gets a binding"), ComponentBinding.IsValid());
				AssertTrue(TEXT("The component binding is new"), ComponentBinding != Suite->GetCubeBinding());
				AssertEqual_Int(TEXT("The movie scene has one more binding"), CountBindings(MovieScene), NumBindingsBefore + 1);

				const FMovieScenePossessable* Possessable = MovieScene->FindPossessable(ComponentBinding);
				RequireTrue(TEXT("The component binding is a possessable"), Possessable != nullptr);
				if (!Possessable)
				{
					return;
				}
				AssertEqual_String(TEXT("The component binding is named StaticMeshComponent0"), Possessable->GetName(), CubeComponentName);
				AssertTrue(TEXT("StaticMeshComponent0 is under SM_Cube in the tree (its parent is the SM_Cube binding)"), Possessable->GetParent() == Suite->GetCubeBinding());
				ISequencer* Sequencer = Suite->RequireSequencer(*this);
				if (!Sequencer)
				{
					return;
				}
				const TArrayView<TWeakObjectPtr<>> BoundObjects = Sequencer->FindObjectsInCurrentSequence(ComponentBinding);
				AssertTrue(TEXT("The component binding resolves to SM_Cube's StaticMeshComponent0"), BoundObjects.Num() == 1 && BoundObjects[0].Get() == Component);

				// Choosing the component again from the menu must not add a second binding.
				AssertTrue(TEXT("Adding StaticMeshComponent0 again returns the same binding"), Suite->AddComponentBinding(*this, Component) == ComponentBinding);
				AssertEqual_Int(TEXT("Adding StaticMeshComponent0 again adds no binding"), CountBindings(MovieScene), NumBindingsBefore + 1);
			});

			Describe(TEXT("with StaticMeshComponent0 bound"), [this]()
			{
				BeforeEach([this]()
				{
					USequencerEditorTestSuite* Suite = RequireSuite();
					if (!Suite)
					{
						return;
					}
					RequireTrue(TEXT("StaticMeshComponent0 has a binding under SM_Cube"), Suite->AddComponentBinding(*this, Suite->GetCube()->GetStaticMeshComponent()).IsValid());
				});

				It(TEXT("switches the cube's mesh to Cone at frame 60 when Static Mesh is keyed Cube at the first frame and Cone at frame 60"), [this]()
				{
					USequencerEditorTestSuite* Suite = RequireSuite();
					if (!Suite)
					{
						return;
					}
					UStaticMeshComponent* Component = Suite->GetCube()->GetStaticMeshComponent();
					const FGuid ComponentBinding = Suite->FindBinding(*this, Component);
					UStaticMesh* CubeMesh = LoadObject<UStaticMesh>(nullptr, CubeMeshPath);
					UStaticMesh* ConeMesh = LoadObject<UStaticMesh>(nullptr, ConeMeshPath);
					RequireIsValid(TEXT("/Engine/BasicShapes/Cone loads"), ConeMesh);
					if (!ConeMesh)
					{
						return;
					}

					// +Track > Static Mesh next to StaticMeshComponent0.
					RequireTrue(TEXT("+Track offers Static Mesh on StaticMeshComponent0 (StaticMesh is keyable)"), Suite->CanKeyProperty(*this, Component, StaticMeshPropertyName));
					Suite->AddPropertyTrack(*this, Component, StaticMeshPropertyName);
					UMovieSceneObjectPropertyTrack* MeshTrack = Suite->GetMovieScene()->FindTrack<UMovieSceneObjectPropertyTrack>(ComponentBinding);
					RequireIsValid(TEXT("+Track > Static Mesh adds an object property track to StaticMeshComponent0"), MeshTrack);
					if (!MeshTrack)
					{
						return;
					}
					AssertEqual_Name(TEXT("The track animates StaticMesh"), MeshTrack->GetPropertyName(), StaticMeshPropertyName);

					// To Front, Add a new key at the current time (Cube at the first frame).
					RequireTrue(TEXT("To Front runs"), Suite->ExecuteSequencerCommand(*this, FSequencerCommands::Get().JumpToStart));
					const int32 FirstFrame = Suite->GetNewLevelSequenceDefaults().FirstFrame;
					RequireEqual_Int(FString::Printf(TEXT("To Front puts the playhead on the first frame (%d)"), FirstFrame), Suite->GetCurrentDisplayFrame(*this), FirstFrame);
					Suite->KeyPropertyAtCurrentTime(*this, Component, StaticMeshPropertyName);

					// Scrub to frame 60, set Static Mesh to Cone in the Details panel and key it there.
					Suite->ScrubToFrame(*this, ConeKeyFrame);
					Component->Modify();
					Component->SetStaticMesh(ConeMesh);
					Suite->KeyPropertyAtCurrentTime(*this, Component, StaticMeshPropertyName);

					UMovieSceneObjectPropertySection* Section = GetFirstSection<UMovieSceneObjectPropertySection>(*MeshTrack);
					RequireIsValid(TEXT("The Static Mesh track has a section"), Section);
					if (!Section)
					{
						return;
					}
					const FMovieSceneObjectPathChannel& Channel = Section->ObjectChannel;
					const TArrayView<const FFrameNumber> KeyTicks = Channel.GetData().GetTimes();
					const TArrayView<const FMovieSceneObjectPathChannelKeyValue> KeyValues = Channel.GetData().GetValues();
					RequireEqual_Int(FString::Printf(TEXT("The Static Mesh channel has two keys (at frames %s)"), *DescribeKeyFrames(*Suite->GetMovieScene(), Channel)), KeyTicks.Num(), 2);
					AssertEqual_Int(TEXT("The first Static Mesh key is at the first frame"), TickToDisplayFrame(*Suite->GetMovieScene(), KeyTicks[0]), FirstFrame);
					AssertTrue(TEXT("The first-frame key is Cube"), KeyValues[0].Get() == CubeMesh);
					AssertEqual_Int(TEXT("The second Static Mesh key is at frame 60"), TickToDisplayFrame(*Suite->GetMovieScene(), KeyTicks[1]), ConeKeyFrame);
					AssertTrue(TEXT("The frame-60 key is Cone"), KeyValues[1].Get() == ConeMesh);

					// Play from the beginning: the mesh changes to Cone at frame 60.
					struct FMeshAtFrame { int32 Frame; UStaticMesh* Mesh; };
					const FMeshAtFrame ExpectedMeshes[] = { { FirstFrame, CubeMesh }, { ConeKeyFrame - 1, CubeMesh }, { ConeKeyFrame, ConeMesh }, { Suite->GetNewLevelSequenceDefaults().LastFrame, ConeMesh } };
					for (const FMeshAtFrame& Expected : ExpectedMeshes)
					{
						Suite->ScrubToFrame(*this, Expected.Frame);
						const UStaticMesh* ActualMesh = Component->GetStaticMesh();
						AssertEqual_String(FString::Printf(TEXT("StaticMeshComponent0 mesh at frame %d"), Expected.Frame), ActualMesh ? ActualMesh->GetPathName() : TEXT("None"), Expected.Mesh->GetPathName());
					}
				});
			});

			It(TEXT("deletes the level sequence asset and closes Sequencer on it"), [this]()
			{
				USequencerEditorTestSuite* Suite = RequireSuite();
				if (!Suite)
				{
					return;
				}
				const FSoftObjectPath SequencePath = Suite->GetLevelSequencePath();
				const FName SequenceFolder(FPackageName::GetLongPackagePath(SequencePath.GetLongPackageName()));
				IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
				// What the Content Browser shows for the folder: the registry's assets under it, including unsaved in-memory assets.
				auto IsListedInFolder = [&AssetRegistry, &SequencePath, SequenceFolder]()
				{
					TArray<FAssetData> AssetsInFolder;
					AssetRegistry.GetAssetsByPath(SequenceFolder, AssetsInFolder, /*bRecursive*/ true, /*bIncludeOnlyOnDiskAssets*/ false);
					return AssetsInFolder.ContainsByPredicate([&SequencePath](const FAssetData& Asset) { return Asset.GetSoftObjectPath() == SequencePath; });
				};
				RequireTrue(FString::Printf(TEXT("The created Level Sequence %s is listed under %s before the delete"), *SequencePath.GetAssetName(), *SequenceFolder.ToString()), IsListedInFolder());
				RequireTrue(TEXT("Sequencer is open on the Level Sequence before the delete"), USequencerEditorTestSuite::IsAssetEditorOpenOn(SequencePath) && Suite->GetSequencer() != nullptr);

				// Content Browser > Delete while Sequencer is still open on the sequence: neither the test nor the helper closes it.
				const TWeakObjectPtr<ULevelSequence> WeakSequence = Suite->GetLevelSequence();
				const int32 NumDeleted = Suite->DeleteLevelSequenceFromContentBrowser(*this);

				AssertFalse(TEXT("No asset editor is open on the deleted Level Sequence: the delete closed the Level Sequence editor"), USequencerEditorTestSuite::IsAssetEditorOpenOn(SequencePath));
				const TSharedPtr<ISequencer> CurrentSequencer = ULevelSequenceEditorBlueprintLibrary::GetCurrentSequencer();
				AssertFalse(TEXT("Sequencer is no longer open on the deleted Level Sequence"),
					CurrentSequencer.IsValid() && CurrentSequencer->GetRootMovieSceneSequence() && FSoftObjectPath(CurrentSequencer->GetRootMovieSceneSequence()) == SequencePath);
				AssertEqual_Int(TEXT("Deleting the Level Sequence deletes one asset"), NumDeleted, 1);
				AssertTrue(TEXT("The deleted Level Sequence is no longer an asset (garbage collected, or Public/Standalone cleared)"), !WeakSequence.IsValid() || !WeakSequence->IsAsset());
				AssertFalse(FString::Printf(TEXT("The deleted Level Sequence is no longer listed under %s"), *SequenceFolder.ToString()), IsListedInFolder());
			});
		});
	});
}
