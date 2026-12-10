// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "MovieScene.h"
#include "Niagara/Sequencer/MovieSceneNiagaraCacheSection.h"
#include "Niagara/Sequencer/MovieSceneNiagaraCacheTrack.h"
#include "NiagaraSimCache.h"
#include "Sequencer/NiagaraCacheTrackEditor.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace NiagaraCacheSectionEditTestsLocal
{
	/** 1 ms ticks, so frame numbers read as milliseconds. */
	constexpr int32 TicksPerSecond = 1000;

	/** A 2 s cache is 2000 ticks long. */
	constexpr float CacheDurationSeconds = 2.0f;

	/**
	 * A transient movie scene with one Niagara cache track and one section, and the sequencer section interface the
	 * editor uses to resize, slip and dilate it.
	 */
	struct FSectionFixture
	{
		TStrongObjectPtr<UMovieScene> MovieScene;
		UMovieSceneNiagaraCacheSection* Section = nullptr;
		TSharedPtr<FNiagaraCacheSection> SequencerSection;
		FString Error;

		/** CacheSeconds > 0 gives the section's sim cache that duration; 0 leaves the new section's cache empty. */
		bool Build(float CacheSeconds, int32 StartTick, int32 EndTick)
		{
			MovieScene.Reset(NewObject<UMovieScene>(GetTransientPackage(), NAME_None, RF_Transient));
			MovieScene->SetTickResolutionDirectly(FFrameRate(TicksPerSecond, 1));
			UMovieSceneNiagaraCacheTrack* Track = NewObject<UMovieSceneNiagaraCacheTrack>(MovieScene.Get(), NAME_None, RF_Transient);
			Section = Cast<UMovieSceneNiagaraCacheSection>(Track->CreateNewSection());
			if (Section == nullptr || Section->Params.SimCache == nullptr)
			{
				Error = TEXT("The track did not create a section with a sim cache.");
				return false;
			}
			Track->AddSection(*Section);
			Section->SetRange(TRange<FFrameNumber>(FFrameNumber(StartTick), FFrameNumber(EndTick)));

			if (CacheSeconds > 0.0f)
			{
				// The editor reads only the cache duration; setting it directly gives a known loop length without a
				// recorded simulation.
				FFloatProperty* DurationProperty = FindFProperty<FFloatProperty>(UNiagaraSimCache::StaticClass(), TEXT("DurationSeconds"));
				if (DurationProperty == nullptr)
				{
					Error = TEXT("UNiagaraSimCache has no DurationSeconds property.");
					return false;
				}
				DurationProperty->SetPropertyValue_InContainer(Section->Params.SimCache.Get(), CacheSeconds);
			}
			if (!FMath::IsNearlyEqual(Section->Params.GetSequenceLength(), CacheSeconds))
			{
				Error = FString::Printf(TEXT("The section's sequence length is %f s, expected %f s."), Section->Params.GetSequenceLength(), CacheSeconds);
				return false;
			}

			SequencerSection = MakeShared<FNiagaraCacheSection>(*Section, TWeakPtr<ISequencer>());
			return true;
		}

		int32 FirstLoopOffset() const
		{
			return Section->Params.FirstLoopStartFrameOffset.Value;
		}

		int32 StartTick() const
		{
			return Section->GetInclusiveStartFrame().Value;
		}

		int32 EndTick() const
		{
			return Section->GetExclusiveEndFrame().Value;
		}
	};
}

/**
 * Editing a Niagara cache section in the sequencer. A leading-edge resize or a slip moves where the cache starts
 * playing: the first-loop start offset becomes the moved time times the play rate, plus the offset at the start of the
 * drag, clamped at 0 (moving the edge back instead) and wrapped into one loop of (cache length - start and end offsets).
 * A dilate sets play rate = play rate at the start of the drag / factor, and the new range. A wrong offset or rate makes
 * the section play the wrong cache frames with no error.
 */
BEGIN_DEFINE_SPEC(FNiagaraCacheSectionEditSpec, "Niagara.SimCaching.Editor.CacheSectionEdit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TUniquePtr<NiagaraCacheSectionEditTestsLocal::FSectionFixture> Fixture;

	bool BuildFixture(float CacheSeconds, int32 StartTick, int32 EndTick)
	{
		Fixture = MakeUnique<NiagaraCacheSectionEditTestsLocal::FSectionFixture>();
		if (!Fixture->Build(CacheSeconds, StartTick, EndTick))
		{
			AddError(FString::Printf(TEXT("Fixture: %s"), *Fixture->Error));
			return false;
		}
		return true;
	}
END_DEFINE_SPEC(FNiagaraCacheSectionEditSpec)

void FNiagaraCacheSectionEditSpec::Define()
{
	using namespace NiagaraCacheSectionEditTestsLocal;

	AfterEach([this]()
	{
		Fixture.Reset();
	});

	It("a leading-edge resize sets the first-loop offset to the moved time times the play rate, and a trailing-edge resize leaves it", [this]()
	{
		if (!BuildFixture(CacheDurationSeconds, 1000, 5000))
		{
			return;
		}
		Fixture->Section->Params.PlayRate = 1.5f;

		Fixture->SequencerSection->BeginResizeSection();
		Fixture->SequencerSection->ResizeSection(SSRM_LeadingEdge, FFrameNumber(1500));
		// 500 ticks moved at play rate 1.5 is 750 ticks of cache.
		TestEqual(TEXT("First-loop offset after moving the leading edge 500 ticks at play rate 1.5"), Fixture->FirstLoopOffset(), 750);
		TestEqual(TEXT("The section starts at the new leading edge"), Fixture->StartTick(), 1500);
		TestEqual(TEXT("The section end does not move"), Fixture->EndTick(), 5000);

		Fixture->SequencerSection->BeginResizeSection();
		Fixture->SequencerSection->ResizeSection(SSRM_TrailingEdge, FFrameNumber(4500));
		TestEqual(TEXT("A trailing-edge resize does not change the first-loop offset"), Fixture->FirstLoopOffset(), 750);
		TestEqual(TEXT("The section ends at the new trailing edge"), Fixture->EndTick(), 4500);
	});

	It("a leading-edge resize wraps the offset into one loop of the cache length minus the start and end offsets", [this]()
	{
		if (!BuildFixture(CacheDurationSeconds, 1000, 5000))
		{
			return;
		}
		// A 2000-tick cache trimmed by 200 at the start and 300 at the end loops every 1500 ticks.
		Fixture->Section->Params.StartFrameOffset = FFrameNumber(200);
		Fixture->Section->Params.EndFrameOffset = FFrameNumber(300);
		Fixture->Section->Params.FirstLoopStartFrameOffset = FFrameNumber(100);

		Fixture->SequencerSection->BeginResizeSection();
		Fixture->SequencerSection->ResizeSection(SSRM_LeadingEdge, FFrameNumber(3000));
		// 2000 ticks moved plus the existing 100 is 2100 ticks, one 1500-tick loop and 600 more.
		TestEqual(TEXT("First-loop offset wrapped into one 1500-tick loop (2100 - 1500)"), Fixture->FirstLoopOffset(), 600);
		TestEqual(TEXT("The section starts at the new leading edge"), Fixture->StartTick(), 3000);
	});

	It("a leading-edge resize that would make the offset negative clamps it at 0 and stops the edge where the cache starts", [this]()
	{
		if (!BuildFixture(CacheDurationSeconds, 1000, 5000))
		{
			return;
		}
		Fixture->Section->Params.FirstLoopStartFrameOffset = FFrameNumber(100);

		Fixture->SequencerSection->BeginResizeSection();
		Fixture->SequencerSection->ResizeSection(SSRM_LeadingEdge, FFrameNumber(500));
		// Moving 500 ticks back with only 100 ticks of offset would need -400: the offset stops at 0 and the edge at 900.
		TestEqual(TEXT("First-loop offset clamped at 0"), Fixture->FirstLoopOffset(), 0);
		TestEqual(TEXT("The leading edge stops 100 ticks before its start, where the cache begins"), Fixture->StartTick(), 900);
	});

	It("a slip sets the first-loop offset from the slipped time plus the offset at the start of the slip, and keeps the range", [this]()
	{
		if (!BuildFixture(CacheDurationSeconds, 1000, 5000))
		{
			return;
		}
		Fixture->Section->Params.FirstLoopStartFrameOffset = FFrameNumber(50);

		Fixture->SequencerSection->BeginSlipSection();
		Fixture->SequencerSection->SlipSection(FFrameNumber(1300));
		TestEqual(TEXT("First-loop offset after slipping 300 ticks from an offset of 50"), Fixture->FirstLoopOffset(), 350);
		TestEqual(TEXT("A slip does not move the section start"), Fixture->StartTick(), 1000);
		TestEqual(TEXT("A slip does not move the section end"), Fixture->EndTick(), 5000);
	});

	It("a dilate sets the play rate to the rate at the start of the drag divided by the factor, and sets the new range", [this]()
	{
		if (!BuildFixture(CacheDurationSeconds, 1000, 5000))
		{
			return;
		}
		Fixture->Section->Params.PlayRate = 2.0f;

		Fixture->SequencerSection->BeginDilateSection();
		Fixture->SequencerSection->DilateSection(TRange<FFrameNumber>(FFrameNumber(1000), FFrameNumber(9000)), 2.0f);
		TestEqual(TEXT("Stretching the section 2x halves the play rate (2 / 2)"), Fixture->Section->Params.PlayRate, 1.0f);
		TestEqual(TEXT("The dilated section starts at the new range start"), Fixture->StartTick(), 1000);
		TestEqual(TEXT("The dilated section ends at the new range end"), Fixture->EndTick(), 9000);

		// Later updates in the same drag divide the rate at the start of the drag, not the current rate.
		Fixture->SequencerSection->DilateSection(TRange<FFrameNumber>(FFrameNumber(1000), FFrameNumber(3000)), 0.5f);
		TestEqual(TEXT("Shrinking to half the original length doubles the original play rate (2 / 0.5)"), Fixture->Section->Params.PlayRate, 4.0f);
		TestEqual(TEXT("The section ends at the latest range end"), Fixture->EndTick(), 3000);
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
