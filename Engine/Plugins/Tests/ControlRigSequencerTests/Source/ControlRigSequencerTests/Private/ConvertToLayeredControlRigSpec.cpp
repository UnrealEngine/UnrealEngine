// Copyright Epic Games, Inc. All Rights Reserved.

#include "ConvertToLayeredControlRigSpec.h"

#include "Channels/MovieSceneChannelProxy.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "ControlRig.h"
#include "ControlRigAssetReference.h"
#include "ControlRigSequencerEditorLibrary.h"
#include "ControlRigSequencerTestHelpers.h"
#include "ControlRigSequencerTestSuite.h"
#include "Editor.h"
#include "ExtensionLibraries/MovieSceneSectionExtensions.h"
#include "ExtensionLibraries/MovieSceneTrackExtensions.h"
#include "HAL/IConsoleManager.h"
#include "LevelSequence.h"
#include "Misc/CoreMisc.h"
#include "MovieSceneBindingProxy.h"
#include "MovieScene.h"
#include "MovieSceneSection.h"
#include "Rigs/FKControlRig.h"
#include "Sequencer/MovieSceneControlRigParameterTrack.h"
#include "Subsystems/EditorAssetSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ConvertToLayeredControlRigSpec)

/*
 * QMetry UE-TC-13367: Verify that the user can convert a normal Control Rig track to a Layered Control Rig track in Sequencer.
 *
 * The track context menu entry "Convert To Layered" (FControlRigParameterTrackEditor::ConvertIsLayered, private) calls
 * UControlRigSequencerEditorLibrary::SetControlRigLayeredMode(Track, !Rig->IsAdditive()) and shows as checked while the
 * rig IsAdditive(). ConvertTrackToLayered below makes the same call; the Its read the result back from the track, its
 * rig and its sections. The case's CR_Mannequin_Body (ControlRigExample project) is not engine content, so the tests use
 * an FK Control Rig and rigs built from /Engine/EngineMeshes/SkeletalCube at test time, once as a Control Rig Runtime
 * asset (the default since 5.8) and once as a Control Rig Blueprint (RigVM.BlueprintIndependentAssets false).
 *
 * QMetry steps -> Its:
 *   Step 1 (a normal Control Rig track on a bound skeletal mesh, Convert To Layered unchecked):
 *       the BeforeEach blocks, plus the "starts as a normal track" preconditions (TEST_REQUIRE) at the top of each
 *       converting It.
 *   Step 2 (Convert To Layered: the track becomes a layered Control Rig track):
 *       "with an FK Control Rig track" -> "converts to a layered track in place",
 *                                          "keeps its sections, recreated for the layered rig without their absolute keys",
 *                                          "keeps the range of a keyed section to key" (known issue, expected failure);
 *       "with a Control Rig Runtime asset" and "with a Control Rig Blueprint" (the same Its for each rig type, see
 *       DefineBuiltRigConversions):
 *           "that has a Backwards Solve event" -> "converts to a layered track in place";
 *           "that has no Backwards Solve event" -> "refuses to convert and stays a normal track".
 *   Step 3 (clean-up, Asset Actions > Reload on the level sequence):
 *       "with an FK Control Rig track" -> "is a normal track again after the saved sequence is reloaded".
 */

using namespace UE::ControlRigSequencerTests;

namespace
{
	const TCHAR* const RigControlName = TEXT("TestControl");
	/** Sequencer's name of the test control's first location channel on a Control Rig section. */
	const TCHAR* const RigControlLocationXChannelName = TEXT("TestControl.Location.X");
	/** Sequencer only adds the Convert To Layered menu entry while this console variable is on. */
	const TCHAR* const AdditiveControlRigsCVarName = TEXT("ControlRig.Sequencer.EnableAdditiveControlRigs");
	/** SplitTrackIntoTwoKeyedSections makes these ranges, in display frames. */
	const TCHAR* const TwoSectionRanges = TEXT("[(0, 60), (60, 120)]");
	/** The first control of a Control Rig section is a transform, so its first three float channels are its location X, Y and Z. */
	constexpr int32 NumLocationChannels = 3;

	/** The check state of the Convert To Layered menu entry (FControlRigParameterTrackEditor::IsLayered). */
	bool IsConvertToLayeredChecked(const UControlRig* Rig)
	{
		return Rig && Rig->IsAdditive();
	}

	/** Does what the Convert To Layered menu entry does (FControlRigParameterTrackEditor::ConvertIsLayered): toggles the track's layered mode. */
	bool ConvertTrackToLayered(UMovieSceneControlRigParameterTrack* Track)
	{
		const UControlRig* Rig = Track->GetControlRig();
		return Rig && UControlRigSequencerEditorLibrary::SetControlRigLayeredMode(Track, !Rig->IsAdditive());
	}

	/** Keys the section's first control location channels at a display frame and returns how many channels it keyed. */
	int32 KeyLocationChannels(UMovieSceneSection* Section, int32 DisplayFrame, float Value)
	{
		const UMovieScene* MovieScene = Section->GetTypedOuter<UMovieScene>();
		const FFrameNumber KeyTime = FFrameRate::TransformTime(FFrameTime(DisplayFrame), MovieScene->GetDisplayRate(), MovieScene->GetTickResolution()).RoundToFrame();
		const TArrayView<FMovieSceneFloatChannel*> FloatChannels = Section->GetChannelProxy().GetChannels<FMovieSceneFloatChannel>();
		const int32 NumChannelsToKey = FMath::Min(NumLocationChannels, FloatChannels.Num());

		Section->Modify();
		for (int32 ChannelIndex = 0; ChannelIndex < NumChannelsToKey; ++ChannelIndex)
		{
			FloatChannels[ChannelIndex]->AddCubicKey(KeyTime, Value);
		}
		return NumChannelsToKey;
	}

	FString FormatSectionPaths(const UMovieSceneTrack* Track)
	{
		TArray<FString> SectionPaths;
		for (const UMovieSceneSection* Section : Track->GetAllSections())
		{
			SectionPaths.Add(GetPathNameSafe(Section));
		}
		return FString::Join(SectionPaths, TEXT(", "));
	}

	FString FormatBlendTypes(const UMovieSceneTrack* Track)
	{
		TArray<FString> BlendTypes;
		for (const UMovieSceneSection* Section : Track->GetAllSections())
		{
			const FOptionalMovieSceneBlendType BlendType = Section->GetBlendType();
			BlendTypes.Add(BlendType.IsValid() ? UEnum::GetValueAsString(BlendType.Get()) : TEXT("Unset"));
		}
		return FString::Join(BlendTypes, TEXT(", "));
	}

	/** What a conversion must keep, read before it: the track's sections, their ranges and blend types. */
	struct FControlRigTrackSnapshot
	{
		explicit FControlRigTrackSnapshot(const UMovieSceneTrack* Track)
			: SectionPaths(FormatSectionPaths(Track))
			, SectionRanges(FormatSectionRanges(Track))
			, BlendTypes(FormatBlendTypes(Track))
		{
		}

		FString SectionPaths;
		FString SectionRanges;
		FString BlendTypes;
	};

	/** Sets the track's section to 0-60, adds a 60-120 section (the new section to key) and keys the location of both. */
	void SplitTrackIntoTwoKeyedSections(UMovieSceneControlRigParameterTrack* Track)
	{
		TEST_REQUIRE_EQUAL_INT(TEXT("The new Control Rig track has one section"), Track->GetAllSections().Num(), 1);
		UMovieSceneSection* FirstSection = Track->GetAllSections()[0];
		UMovieSceneSectionExtensions::SetRange(FirstSection, 0, 60);
		UMovieSceneSection* SecondSection = UMovieSceneTrackExtensions::AddSection(Track);
		TEST_REQUIRE_VALID(TEXT("A second section is added to the track"), SecondSection);
		UMovieSceneSectionExtensions::SetRange(SecondSection, 60, 120);
		TEST_REQUIRE_EQUAL_INT(TEXT("The track has two sections"), Track->GetAllSections().Num(), 2);
		TEST_REQUIRE_EQUAL_INT(TEXT("The first section has location channels to key"), KeyLocationChannels(FirstSection, 10, 25.0f), NumLocationChannels);
		TEST_REQUIRE_EQUAL_INT(TEXT("The second section has location channels to key"), KeyLocationChannels(SecondSection, 90, -25.0f), NumLocationChannels);
	}

	/** The rig these tests build: the bound mesh's bones and one Euler transform control that drives nothing, with or without a Backwards Solve event. */
	FControlRigDescription MakeTestRigDescription(const UControlRigSequencerTestSuite& Suite, const TCHAR* AssetName, bool bWithBackwardsSolve)
	{
		FControlRigDescription Description;
		Description.AssetName = AssetName;
		Description.SkeletalMesh = Suite.FirstActor.SkeletalMesh;
		Description.Controls.Add({ RigControlName });
		Description.bWithBackwardsSolve = bWithBackwardsSolve;
		return Description;
	}

	/** The path of the binding's only Control Rig track, or a list of them when there are several, so a replaced track shows in the message. */
	FString GetControlRigTrackPaths(const FMovieSceneBindingProxy& Binding)
	{
		TArray<FString> TrackPaths;
		for (const UMovieSceneTrack* Track : FindControlRigTracks(Binding))
		{
			TrackPaths.Add(GetPathNameSafe(Track));
		}
		return FString::Join(TrackPaths, TEXT(", "));
	}

	/** The number of sections of the track that have no channels. */
	int32 CountSectionsWithoutChannels(const UMovieSceneTrack* Track)
	{
		int32 NumSectionsWithoutChannels = 0;
		for (const UMovieSceneSection* Section : Track->GetAllSections())
		{
			NumSectionsWithoutChannels += Section->GetChannelProxy().NumChannels() == 0 ? 1 : 0;
		}
		return NumSectionsWithoutChannels;
	}
}

TSubclassOf<UModularTestSuite> UConvertToLayeredControlRigSpec::GetTestSuite_Implementation() const
{
	return UControlRigSequencerTestSuite::StaticClass();
}

FString UConvertToLayeredControlRigSpec::GetTags_Implementation() const
{
	return TEXT("[Sequencer][ControlRig][LayeredControlRig][UE-TC-13367]");
}

void UConvertToLayeredControlRigSpec::Setup_Implementation(UModularTestSuite* Suite)
{
	TestSuite = Cast<UControlRigSequencerTestSuite>(Suite);
	TEST_REQUIRE_VALID(TEXT("The Control Rig Sequencer test suite"), TestSuite.Get());
}

void UConvertToLayeredControlRigSpec::Teardown_Implementation(UModularTestSuite* Suite)
{
	TestSuite.Reset();
}

void UConvertToLayeredControlRigSpec::Define()
{
	Describe(TEXT("UE-TC-13367 Convert To Layered on a normal Control Rig track in Sequencer"), [this]()
	{
		BeforeEach([this]()
		{
			const IConsoleVariable* AdditiveControlRigsCVar = IConsoleManager::Get().FindConsoleVariable(AdditiveControlRigsCVarName);
			TEST_REQUIRE_TRUE(TEXT("The Convert To Layered menu entry is enabled"), AdditiveControlRigsCVar && AdditiveControlRigsCVar->GetBool());
			TestSuite->CreateLevelSequenceWithBoundActor(SkeletalCubeMeshPath);
		});

		AfterEach([this]()
		{
			TestSuite->DeleteTestContent();
		});

		Describe(TEXT("with an FK Control Rig track"), [this]()
		{
			BeforeEach([this]()
			{
				TestSuite->AddControlRigTrack(TestSuite->FirstActor, FControlRigAssetStrongReference(TSubclassOf<UControlRig>(UFKControlRig::StaticClass())));
			});

			It(TEXT("converts to a layered track in place"), [this]()
			{
				UMovieSceneControlRigParameterTrack* Track = TestSuite->FirstActor.ControlRigTrack;
				UControlRig* RigBefore = TestSuite->FirstActor.ControlRig;
				TEST_REQUIRE_TRUE(TEXT("The track's rig is an FK Control Rig"), UControlRigSequencerEditorLibrary::IsFKControlRig(RigBefore));
				TEST_REQUIRE_FALSE(TEXT("The track starts as a normal (absolute) track"), UControlRigSequencerEditorLibrary::IsLayeredControlRig(RigBefore));
				TEST_REQUIRE_FALSE(TEXT("The Convert To Layered menu entry starts unchecked"), IsConvertToLayeredChecked(RigBefore));
				TEST_REQUIRE_EQUAL_STRING(TEXT("The track starts with the absolute rig track color"), Track->GetColorTint().ToString(), UMovieSceneControlRigParameterTrack::AbsoluteRigTrackColor.ToString());
				TEST_REQUIRE_TRUE(TEXT("The FK rig starts in Replace mode"),
					UControlRigSequencerEditorLibrary::GetFKControlRigApplyMode(RigBefore) == EControlRigFKRigExecuteMode::Replace);
				const FControlRigTrackSnapshot TrackBefore(Track);

				TEST_ASSERT_TRUE(TEXT("Convert To Layered succeeds"), ConvertTrackToLayered(Track));

				TEST_ASSERT_EQUAL_STRING(TEXT("The binding's only Control Rig track is the converted one, not a replacement"), GetControlRigTrackPaths(TestSuite->FirstActor.Binding), GetPathNameSafe(Track));
				TEST_ASSERT_EQUAL_STRING(TEXT("The converted track keeps the same rig instance"), GetPathNameSafe(Track->GetControlRig()), GetPathNameSafe(RigBefore));
				TEST_ASSERT_TRUE(TEXT("IsLayeredControlRig is true after Convert To Layered"), UControlRigSequencerEditorLibrary::IsLayeredControlRig(RigBefore));
				TEST_ASSERT_TRUE(TEXT("The Convert To Layered menu entry now shows checked"), IsConvertToLayeredChecked(RigBefore));
				TEST_ASSERT_EQUAL_STRING(TEXT("The track shows the layered rig track color"), Track->GetColorTint().ToString(), UMovieSceneControlRigParameterTrack::LayeredRigTrackColor.ToString());
				TEST_ASSERT_TRUE(TEXT("The FK rig now applies additively"),
					UControlRigSequencerEditorLibrary::GetFKControlRigApplyMode(RigBefore) == EControlRigFKRigExecuteMode::Additive);
				TEST_ASSERT_EQUAL_STRING(TEXT("The track keeps the same section objects"), FormatSectionPaths(Track), TrackBefore.SectionPaths);
				TEST_ASSERT_EQUAL_STRING(TEXT("The sections keep their ranges"), FormatSectionRanges(Track), TrackBefore.SectionRanges);
				TEST_ASSERT_EQUAL_INT(TEXT("Every section is recreated with channels for the rig's controls"), CountSectionsWithoutChannels(Track), 0);
			});

			It(TEXT("keeps its sections, recreated for the layered rig without their absolute keys"), [this]()
			{
				UMovieSceneControlRigParameterTrack* Track = TestSuite->FirstActor.ControlRigTrack;
				SplitTrackIntoTwoKeyedSections(Track);
				if (HasFatalFailure())
				{
					return;
				}
				const FControlRigTrackSnapshot TrackBefore(Track);

				TEST_ASSERT_TRUE(TEXT("Convert To Layered succeeds"), ConvertTrackToLayered(Track));

				// Section ranges are checked by "keeps the range of a keyed section to key".
				TEST_ASSERT_EQUAL_STRING(TEXT("The binding's only Control Rig track is the converted one, not a replacement"), GetControlRigTrackPaths(TestSuite->FirstActor.Binding), GetPathNameSafe(Track));
				TEST_ASSERT_TRUE(TEXT("IsLayeredControlRig is true after Convert To Layered"), UControlRigSequencerEditorLibrary::IsLayeredControlRig(Track->GetControlRig()));
				TEST_ASSERT_EQUAL_STRING(TEXT("The track keeps the same two section objects"), FormatSectionPaths(Track), TrackBefore.SectionPaths);
				TEST_ASSERT_EQUAL_STRING(TEXT("The sections keep their blend types"), FormatBlendTypes(Track), TrackBefore.BlendTypes);
				TEST_ASSERT_EQUAL_INT(TEXT("Every section is recreated with channels for the rig's controls"), CountSectionsWithoutChannels(Track), 0);
				// Documented on SetControlRigLayeredMode: every section clears its animation and is recreated for the rig.
				const TArray<UMovieSceneSection*>& Sections = Track->GetAllSections();
				for (int32 SectionIndex = 0; SectionIndex < Sections.Num(); ++SectionIndex)
				{
					TEST_ASSERT_EQUAL_INT(*FString::Printf(TEXT("Section %d is recreated without its absolute keys"), SectionIndex), CountKeys(Sections[SectionIndex]), 0);
				}
			});

			// Known issue UE-XXXXXX: with Sequencer open, converting extends a keyed section to key back to the current time
			// (frame 0), so 60-120 becomes 0-120 and overlaps the first section. The ranges stay intact when that section has
			// no keys, when the first section is the section to key, or when Sequencer is closed, which points at the Control
			// Rig edit mode's ZeroTransforms in SetControlRigLayeredMode. Every other check in this It
			// is a requirement, so only the range assertion can be the expected failure. Once the engine is fixed the It
			// reports XPASS, which fails the run, and MarkExpectedFailure must be removed.
			It(TEXT("keeps the range of a keyed section to key"), [this]()
			{
				UMovieSceneControlRigParameterTrack* Track = TestSuite->FirstActor.ControlRigTrack;
				SplitTrackIntoTwoKeyedSections(Track);
				TEST_REQUIRE_FALSE(TEXT("The track is split into two keyed sections"), HasErrors());
				TEST_REQUIRE_EQUAL_STRING(TEXT("The later section is the section to key"), GetPathNameSafe(Track->GetSectionToKey()), GetPathNameSafe(Track->GetAllSections()[1]));
				TEST_REQUIRE_EQUAL_STRING(TEXT("The sections are 0-60 and 60-120"), FormatSectionRanges(Track), TwoSectionRanges);

				TEST_REQUIRE_TRUE(TEXT("Convert To Layered succeeds"), ConvertTrackToLayered(Track));
				TEST_REQUIRE_TRUE(TEXT("The track is layered"), UControlRigSequencerEditorLibrary::IsLayeredControlRig(Track->GetControlRig()));

				MarkExpectedFailure(TEXT("Known issue UE-XXXXXX: Convert To Layered extends a keyed section to key back to the current time (60-120 becomes 0-120)"));
				TEST_ASSERT_EQUAL_STRING(TEXT("The sections keep their ranges"), FormatSectionRanges(Track), TwoSectionRanges);
			});

			It(TEXT("is a normal track again after the saved sequence is reloaded"), [this]()
			{
				UEditorAssetSubsystem* EditorAssetSubsystem = GEditor->GetEditorSubsystem<UEditorAssetSubsystem>();
				TEST_REQUIRE_TRUE(TEXT("The sequence with the normal track is saved"), EditorAssetSubsystem->SaveLoadedAsset(TestSuite->LevelSequence, /*bOnlyIfIsDirty*/ false));
				TEST_REQUIRE_TRUE(TEXT("Convert To Layered succeeds"), ConvertTrackToLayered(TestSuite->FirstActor.ControlRigTrack));
				TEST_REQUIRE_TRUE(TEXT("The track is layered before the reload"), UControlRigSequencerEditorLibrary::IsLayeredControlRig(TestSuite->FirstActor.ControlRig));

				TestSuite->ReloadLevelSequenceFromDisk();
				if (HasFatalFailure())
				{
					return;
				}

				const TArray<FControlRigSequencerBindingProxy> ReloadedControlRigs = UControlRigSequencerEditorLibrary::GetControlRigs(TestSuite->LevelSequence);
				TEST_REQUIRE_EQUAL_INT(TEXT("The reloaded sequence has one Control Rig track"), ReloadedControlRigs.Num(), 1);
				UControlRig* ReloadedRig = ReloadedControlRigs[0].ControlRig;
				TEST_REQUIRE_VALID(TEXT("The reloaded track has a Control Rig"), ReloadedRig);
				TEST_ASSERT_FALSE(TEXT("The reloaded track is a normal (absolute) track"), UControlRigSequencerEditorLibrary::IsLayeredControlRig(ReloadedRig));
				TEST_ASSERT_FALSE(TEXT("The Convert To Layered menu entry is unchecked on the reloaded track"), IsConvertToLayeredChecked(ReloadedRig));
				TEST_ASSERT_EQUAL_STRING(TEXT("The reloaded track shows the absolute rig track color"),
					ReloadedControlRigs[0].Track->GetColorTint().ToString(), UMovieSceneControlRigParameterTrack::AbsoluteRigTrackColor.ToString());
			});
		});

		// A rig built at test time, once per rig type; the FK Control Rig above is a native rig class, which has no asset type.
		for (const EControlRigAssetType AssetType : { EControlRigAssetType::RuntimeAsset, EControlRigAssetType::Blueprint })
		{
			Describe(FString::Printf(TEXT("with a %s"), LexToString(AssetType)), [this, AssetType]()
			{
				BeforeEach([this, AssetType]()
				{
					TestSuite->SetNewControlRigAssetType(AssetType);
				});

				DefineBuiltRigConversions();
			});
		}
	});
}

void UConvertToLayeredControlRigSpec::DefineBuiltRigConversions()
{
	Describe(TEXT("that has a Backwards Solve event"), [this]()
	{
		BeforeEach([this]()
		{
			UObject* RigAsset = TestSuite->CreateControlRigAsset(MakeTestRigDescription(*TestSuite, TEXT("CR_WithBackwardsSolve"), /*bWithBackwardsSolve*/ true));
			TEST_REQUIRE_VALID(*FString::Printf(TEXT("A %s with a Backwards Solve event"), LexToString(GetNewControlRigAssetType())), RigAsset);
			TestSuite->AddControlRigTrack(TestSuite->FirstActor, FControlRigAssetStrongReference(RigAsset));
		});

		It(TEXT("converts to a layered track in place"), [this]()
		{
			UMovieSceneControlRigParameterTrack* Track = TestSuite->FirstActor.ControlRigTrack;
			UControlRig* RigBefore = TestSuite->FirstActor.ControlRig;
			TEST_REQUIRE_FALSE(TEXT("The rig is not an FK Control Rig"), UControlRigSequencerEditorLibrary::IsFKControlRig(RigBefore));
			TEST_REQUIRE_TRUE(TEXT("The rig supports a backwards solve, so it can be layered"), RigBefore->SupportsBackwardsSolve());
			TEST_REQUIRE_FALSE(TEXT("The track starts as a normal (absolute) track"), UControlRigSequencerEditorLibrary::IsLayeredControlRig(RigBefore));
			TEST_REQUIRE_FALSE(TEXT("The Convert To Layered menu entry starts unchecked"), IsConvertToLayeredChecked(RigBefore));
			TEST_REQUIRE_EQUAL_STRING(TEXT("The track starts with the absolute rig track color"), Track->GetColorTint().ToString(), UMovieSceneControlRigParameterTrack::AbsoluteRigTrackColor.ToString());
			const FControlRigTrackSnapshot TrackBefore(Track);

			TEST_ASSERT_TRUE(TEXT("Convert To Layered succeeds"), ConvertTrackToLayered(Track));

			TEST_ASSERT_EQUAL_STRING(TEXT("The binding's only Control Rig track is the converted one, not a replacement"), GetControlRigTrackPaths(TestSuite->FirstActor.Binding), GetPathNameSafe(Track));
			TEST_ASSERT_EQUAL_STRING(TEXT("The converted track keeps the same rig instance"), GetPathNameSafe(Track->GetControlRig()), GetPathNameSafe(RigBefore));
			TEST_ASSERT_TRUE(TEXT("IsLayeredControlRig is true after Convert To Layered"), UControlRigSequencerEditorLibrary::IsLayeredControlRig(RigBefore));
			TEST_ASSERT_TRUE(TEXT("The Convert To Layered menu entry now shows checked"), IsConvertToLayeredChecked(RigBefore));
			TEST_ASSERT_EQUAL_STRING(TEXT("The track shows the layered rig track color"), Track->GetColorTint().ToString(), UMovieSceneControlRigParameterTrack::LayeredRigTrackColor.ToString());
			TEST_ASSERT_EQUAL_STRING(TEXT("The track keeps the same section objects"), FormatSectionPaths(Track), TrackBefore.SectionPaths);
			TEST_ASSERT_EQUAL_STRING(TEXT("The sections keep their ranges"), FormatSectionRanges(Track), TrackBefore.SectionRanges);
			TEST_REQUIRE_EQUAL_INT(TEXT("The layered track has one section"), Track->GetAllSections().Num(), 1);
			TEST_ASSERT_TRUE(TEXT("The layered section is recreated with the rig control's channels, so the control is animatable"),
				Track->GetAllSections()[0]->GetChannelProxy().GetChannelByName<FMovieSceneFloatChannel>(RigControlLocationXChannelName).Get() != nullptr);
		});
	});

	Describe(TEXT("that has no Backwards Solve event"), [this]()
	{
		BeforeEach([this]()
		{
			UObject* RigAsset = TestSuite->CreateControlRigAsset(MakeTestRigDescription(*TestSuite, TEXT("CR_WithoutBackwardsSolve"), /*bWithBackwardsSolve*/ false));
			TEST_REQUIRE_VALID(*FString::Printf(TEXT("A %s without a Backwards Solve event"), LexToString(GetNewControlRigAssetType())), RigAsset);
			TestSuite->AddControlRigTrack(TestSuite->FirstActor, FControlRigAssetStrongReference(RigAsset));
		});

		It(TEXT("refuses to convert and stays a normal track"), [this]()
		{
			UMovieSceneControlRigParameterTrack* Track = TestSuite->FirstActor.ControlRigTrack;
			UControlRig* Rig = TestSuite->FirstActor.ControlRig;
			// These pin the refusal's reason to the missing backwards solve: an FK Control Rig converts without one, and a
			// track that is already layered is refused for that instead.
			TEST_REQUIRE_FALSE(TEXT("The rig is not an FK Control Rig"), UControlRigSequencerEditorLibrary::IsFKControlRig(Rig));
			TEST_REQUIRE_FALSE(TEXT("The rig has no backwards solve"), Rig->SupportsBackwardsSolve());
			TEST_REQUIRE_FALSE(TEXT("The track starts as a normal (absolute) track"), UControlRigSequencerEditorLibrary::IsLayeredControlRig(Rig));

			// SetControlRigLayeredMode reports a refusal as one script exception (FFrame::KismetExecutionMessage), which the
			// default handler writes to the log as the message and its script call stack. Counting the exceptions, rather than
			// expecting log text, keeps the It independent of the wording and of how the message is split into log lines,
			// and it still fails if the refusal reports nothing or more than one message. Any other error goes to the log
			// and fails the It as unexpected.
			int32 NumScriptMessages = 0;
			int32 NumScriptErrors = 0;
			bool bIsConverted = false;
			{
				const FScopedScriptExceptionHandler ScriptMessageCounter([&NumScriptMessages, &NumScriptErrors](ELogVerbosity::Type Verbosity, const TCHAR* /*ExceptionMessage*/, const TCHAR* /*StackMessage*/)
				{
					++NumScriptMessages;
					NumScriptErrors += Verbosity <= ELogVerbosity::Error ? 1 : 0;
				});
				bIsConverted = ConvertTrackToLayered(Track);
			}

			TEST_ASSERT_FALSE(TEXT("Convert To Layered is refused"), bIsConverted);
			TEST_ASSERT_EQUAL_INT(TEXT("The refusal reports exactly one script message"), NumScriptMessages, 1);
			TEST_ASSERT_EQUAL_INT(TEXT("The refusal's script message is an error"), NumScriptErrors, 1);
			TEST_ASSERT_EQUAL_STRING(TEXT("The track keeps its rig"), GetPathNameSafe(Track->GetControlRig()), GetPathNameSafe(Rig));
			TEST_ASSERT_FALSE(TEXT("The track stays a normal (absolute) track"), UControlRigSequencerEditorLibrary::IsLayeredControlRig(Rig));
			TEST_ASSERT_FALSE(TEXT("The Convert To Layered menu entry stays unchecked"), IsConvertToLayeredChecked(Rig));
			TEST_ASSERT_EQUAL_STRING(TEXT("The track keeps the absolute rig track color"), Track->GetColorTint().ToString(), UMovieSceneControlRigParameterTrack::AbsoluteRigTrackColor.ToString());
		});
	});
}
