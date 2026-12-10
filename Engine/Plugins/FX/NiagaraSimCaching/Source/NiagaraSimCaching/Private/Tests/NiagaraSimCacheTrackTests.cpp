// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "MovieScene.h"
#include "Niagara/Sequencer/MovieSceneNiagaraCacheSection.h"
#include "Niagara/Sequencer/MovieSceneNiagaraCacheTrack.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace NiagaraSimCacheTrackTestsLocal
{
	/** A transient movie scene that owns one empty Niagara cache track. */
	struct FCacheTrackFixture
	{
		TStrongObjectPtr<UMovieScene> MovieScene;
		UMovieSceneNiagaraCacheTrack* Track = nullptr;

		FCacheTrackFixture()
		{
			MovieScene.Reset(NewObject<UMovieScene>(GetTransientPackage(), NAME_None, RF_Transient));
			Track = NewObject<UMovieSceneNiagaraCacheTrack>(MovieScene.Get(), NAME_None, RF_Transient);
		}

		/** Adds a section made the way the sequencer makes one, with its own empty sim cache. */
		UMovieSceneNiagaraCacheSection* AddSection()
		{
			UMovieSceneNiagaraCacheSection* Section = Cast<UMovieSceneNiagaraCacheSection>(Track->CreateNewSection());
			if (Section)
			{
				Track->AddSection(*Section);
			}
			return Section;
		}
	};
}

/**
 * Record permission and record quality level of the Niagara sim cache track. A cache track that reports recording as
 * allowed lets the cache recorder overwrite every section's cache, so a locked or read-only section that still reports
 * recording as allowed loses a finished cinematic cache. The quality level is the scalability override used while
 * recording; a wrong value records the cache at the wrong quality.
 */
BEGIN_DEFINE_SPEC(FNiagaraSimCacheTrackSpec, "Niagara.SimCaching.CacheTrack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FNiagaraSimCacheTrackSpec)

void FNiagaraSimCacheTrackSpec::Define()
{
	using namespace NiagaraSimCacheTrackTestsLocal;

	Describe("IsCacheRecordingAllowed", [this]()
	{
		It("is false while cache recording is disabled on the track, and true again once it is re-enabled", [this]()
		{
			FCacheTrackFixture Fixture;
			UMovieSceneNiagaraCacheSection* Section = Fixture.AddSection();
			if (!TestNotNull(TEXT("Fixture: the track creates a Niagara cache section"), Section))
			{
				return;
			}
			TestTrue(TEXT("Precondition: an enabled track with one unlocked section allows recording"), Fixture.Track->IsCacheRecordingAllowed());

			Fixture.Track->SetCacheRecordingAllowed(false);
			TestFalse(TEXT("A track with cache recording disabled must not allow recording"), Fixture.Track->IsCacheRecordingAllowed());

			Fixture.Track->SetCacheRecordingAllowed(true);
			TestTrue(TEXT("Re-enabling cache recording allows recording again"), Fixture.Track->IsCacheRecordingAllowed());
		});

		It("is false while the track is eval-disabled", [this]()
		{
			FCacheTrackFixture Fixture;
			UMovieSceneNiagaraCacheSection* Section = Fixture.AddSection();
			if (!TestNotNull(TEXT("Fixture: the track creates a Niagara cache section"), Section))
			{
				return;
			}
			TestTrue(TEXT("Precondition: an enabled track with one unlocked section allows recording"), Fixture.Track->IsCacheRecordingAllowed());

			Fixture.Track->SetEvalDisabled(true);
			TestFalse(TEXT("An eval-disabled track must not allow recording"), Fixture.Track->IsCacheRecordingAllowed());

			Fixture.Track->SetEvalDisabled(false);
			TestTrue(TEXT("Re-enabling evaluation allows recording again"), Fixture.Track->IsCacheRecordingAllowed());
		});

		It("is false when any one section is locked", [this]()
		{
			FCacheTrackFixture Fixture;
			UMovieSceneNiagaraCacheSection* FirstSection = Fixture.AddSection();
			UMovieSceneNiagaraCacheSection* SecondSection = Fixture.AddSection();
			if (!TestNotNull(TEXT("Fixture: the first section exists"), FirstSection) || !TestNotNull(TEXT("Fixture: the second section exists"), SecondSection))
			{
				return;
			}
			TestTrue(TEXT("Precondition: two unlocked sections allow recording"), Fixture.Track->IsCacheRecordingAllowed());

			SecondSection->SetIsLocked(true);
			TestFalse(TEXT("A locked section, even if it is not the first, must stop the track from recording"), Fixture.Track->IsCacheRecordingAllowed());

			SecondSection->SetIsLocked(false);
			TestTrue(TEXT("Unlocking the section allows recording again"), Fixture.Track->IsCacheRecordingAllowed());
		});

		It("is false when any one section locks its cache to read-only, even though the section itself is unlocked", [this]()
		{
			FCacheTrackFixture Fixture;
			UMovieSceneNiagaraCacheSection* FirstSection = Fixture.AddSection();
			UMovieSceneNiagaraCacheSection* SecondSection = Fixture.AddSection();
			if (!TestNotNull(TEXT("Fixture: the first section exists"), FirstSection) || !TestNotNull(TEXT("Fixture: the second section exists"), SecondSection))
			{
				return;
			}
			TestTrue(TEXT("Precondition: two sections without a read-only lock allow recording"), Fixture.Track->IsCacheRecordingAllowed());

			SecondSection->Params.bLockCacheToReadOnly = true;
			TestFalse(TEXT("Precondition: the read-only section is not itself locked"), SecondSection->IsLocked());
			TestFalse(TEXT("A section whose cache is locked to read-only must stop the track from re-recording over it"), Fixture.Track->IsCacheRecordingAllowed());

			SecondSection->Params.bLockCacheToReadOnly = false;
			TestTrue(TEXT("Clearing the read-only lock allows recording again"), Fixture.Track->IsCacheRecordingAllowed());
		});
	});

	Describe("GetMinimumEngineScalabilitySetting", [this]()
	{
		It("is the highest RecordQualityLevel among the sections that override the quality level, ignoring sections that do not", [this]()
		{
			FCacheTrackFixture Fixture;
			UMovieSceneNiagaraCacheSection* MediumSection = Fixture.AddSection();
			UMovieSceneNiagaraCacheSection* EpicSection = Fixture.AddSection();
			UMovieSceneNiagaraCacheSection* NonOverridingSection = Fixture.AddSection();
			if (!TestNotNull(TEXT("Fixture: the Medium section exists"), MediumSection)
				|| !TestNotNull(TEXT("Fixture: the Epic section exists"), EpicSection)
				|| !TestNotNull(TEXT("Fixture: the non-overriding section exists"), NonOverridingSection))
			{
				return;
			}

			MediumSection->Params.bOverrideQualityLevel = true;
			MediumSection->Params.RecordQualityLevel = EPerQualityLevels::Medium;
			EpicSection->Params.bOverrideQualityLevel = true;
			EpicSection->Params.RecordQualityLevel = EPerQualityLevels::Epic;
			// A higher level on a section without the override must not count.
			NonOverridingSection->Params.bOverrideQualityLevel = false;
			NonOverridingSection->Params.RecordQualityLevel = EPerQualityLevels::Cinematic;

			TestEqual(TEXT("The recording quality is Epic, the highest level among overriding sections (Medium and Epic); the Cinematic level of the non-overriding section is ignored"),
				Fixture.Track->GetMinimumEngineScalabilitySetting(), static_cast<int32>(EPerQualityLevels::Epic));
		});

		It("is -1 when no section overrides the quality level, and for a track with no sections", [this]()
		{
			FCacheTrackFixture Fixture;
			TestEqual(TEXT("A track with no sections requests no scalability override (-1)"), Fixture.Track->GetMinimumEngineScalabilitySetting(), -1);

			UMovieSceneNiagaraCacheSection* LowSection = Fixture.AddSection();
			UMovieSceneNiagaraCacheSection* DefaultSection = Fixture.AddSection();
			if (!TestNotNull(TEXT("Fixture: the Low section exists"), LowSection) || !TestNotNull(TEXT("Fixture: the default section exists"), DefaultSection))
			{
				return;
			}
			LowSection->Params.bOverrideQualityLevel = false;
			LowSection->Params.RecordQualityLevel = EPerQualityLevels::Low;
			TestFalse(TEXT("Precondition: a new section does not override the quality level"), DefaultSection->Params.bOverrideQualityLevel);

			TestEqual(TEXT("Sections that do not override the quality level request no scalability override (-1)"), Fixture.Track->GetMinimumEngineScalabilitySetting(), -1);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
