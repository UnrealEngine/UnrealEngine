// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Model/AIAwarenessViewFilter.h"
#include "Tests/AIAwarenessTestFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AIAwarenessInsights::Tests::ViewFilter
{
	constexpr uint64 PlayerId = 100;
	constexpr uint64 NpcId = 7;

	/** Timeline with sense categories, a player and an NPC, as a game sends them at the start of a trace. */
	FAIAwarenessTimeline MakeTimeline()
	{
		FAIAwarenessTimeline Timeline = MakeCategorizedTimeline();
		AddAgent(Timeline, PlayerId, TEXT("PlayerOne"), SourceKinds::Player);
		AddAgent(Timeline, NpcId, TEXT("Guard_7"), SourceKinds::NPC, TEXT("PatrolModel"));
		return Timeline;
	}

	FAIAwarenessPerceivedRecord MakeStimulus(uint8 Sense, uint64 SourceId, const FString& Tag = FString(), float Strength = 1.f)
	{
		FAIAwarenessPerceivedRecord Perceived = MakePerceived(0.0, 50, SourceId, FVector::ZeroVector, true, Sense);
		Perceived.Tag = Tag;
		Perceived.Strength = Strength;
		return Perceived;
	}

	FAIAwarenessNoiseRecord MakeTaggedNoise(uint64 InstigatorId, const FString& Tag)
	{
		return MakeNoise(1, 0.0, InstigatorId, FVector::ZeroVector, 0, Tag);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessViewFilterStimulusCategoryTest, "AIAwareness.Filter.StimulusHiddenByCategory", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessViewFilterStimulusCategoryTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests;
	using namespace UE::AIAwarenessInsights::Tests::ViewFilter;
	const FAIAwarenessTimeline Timeline = MakeTimeline();
	FAIAwarenessViewFilter Filter;
	TestTrue(TEXT("Category visible by default"), Filter.IsCategoryVisible(TEXT("Sight")));
	TestTrue(TEXT("Stimulus visible by default"), Filter.IsStimulusVisible(Timeline, MakeStimulus(SenseSeeing, PlayerId)));

	const uint32 SerialBefore = Filter.GetChangeSerial();
	Filter.SetCategoryVisible(TEXT("Sight"), false);
	TestNotEqual(TEXT("Change is signalled"), Filter.GetChangeSerial(), SerialBefore);
	TestFalse(TEXT("Sight hidden"), Filter.IsStimulusVisible(Timeline, MakeStimulus(SenseSeeing, PlayerId)));
	TestTrue(TEXT("Hearing still shown"), Filter.IsStimulusVisible(Timeline, MakeStimulus(SenseHeard, PlayerId)));

	Filter.SetCategoryVisible(TEXT("Sight"), true);
	TestTrue(TEXT("Sight visible again"), Filter.IsStimulusVisible(Timeline, MakeStimulus(SenseSeeing, PlayerId)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessViewFilterStimulusSourceTest, "AIAwareness.Filter.StimulusHiddenBySource", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessViewFilterStimulusSourceTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests;
	using namespace UE::AIAwarenessInsights::Tests::ViewFilter;
	const FAIAwarenessTimeline Timeline = MakeTimeline();
	FAIAwarenessViewFilter Filter;
	Filter.SetSourceVisible(UE::AIAwarenessInsights::SourceKinds::NPC, false);

	// The source filter applies to every category.
	TestFalse(TEXT("NPC heard"), Filter.IsStimulusVisible(Timeline, MakeStimulus(SenseHeard, NpcId)));
	TestFalse(TEXT("NPC seen"), Filter.IsStimulusVisible(Timeline, MakeStimulus(SenseSeeing, NpcId)));
	TestTrue(TEXT("Player heard"), Filter.IsStimulusVisible(Timeline, MakeStimulus(SenseHeard, PlayerId)));
	TestTrue(TEXT("Player seen"), Filter.IsStimulusVisible(Timeline, MakeStimulus(SenseSeeing, PlayerId)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessViewFilterTagTest, "AIAwareness.Filter.TagsOnlyAffectHearing", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessViewFilterTagTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests;
	using namespace UE::AIAwarenessInsights::Tests::ViewFilter;
	const FAIAwarenessTimeline Timeline = MakeTimeline();
	FAIAwarenessViewFilter Filter;
	Filter.SetTagVisible(FString(), false);

	TestFalse(TEXT("Untagged hearing hidden"), Filter.IsStimulusVisible(Timeline, MakeStimulus(SenseHeard, PlayerId)));
	TestTrue(TEXT("Untagged sight unaffected"), Filter.IsStimulusVisible(Timeline, MakeStimulus(SenseSeeing, PlayerId)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessViewFilterLostStimuliTest, "AIAwareness.Filter.LostStimuliOption", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessViewFilterLostStimuliTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests;
	using namespace UE::AIAwarenessInsights::Tests::ViewFilter;
	const FAIAwarenessTimeline Timeline = MakeTimeline();
	FAIAwarenessViewFilter Filter;
	TestTrue(TEXT("Lost sight shown by default"), Filter.IsStimulusVisible(Timeline, MakeStimulus(SenseSeeing, PlayerId, FString(), 0.f)));

	Filter.SetShowLostStimuli(false);
	TestFalse(TEXT("Lost sight hidden"), Filter.IsStimulusVisible(Timeline, MakeStimulus(SenseSeeing, PlayerId, FString(), 0.f)));
	TestTrue(TEXT("Seeing still shown"), Filter.IsStimulusVisible(Timeline, MakeStimulus(SenseSeeing, PlayerId)));

	FAIAwarenessPerceivedRecord Expired = MakeStimulus(SenseHeard, PlayerId);
	Expired.bSensed = false;
	TestFalse(TEXT("Expired stimuli are never shown"), Filter.IsStimulusVisible(Timeline, Expired));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessViewFilterNoiseTest, "AIAwareness.Filter.NoiseVisibility", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessViewFilterNoiseTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests::ViewFilter;
	const FAIAwarenessTimeline Timeline = MakeTimeline();
	{
		FAIAwarenessViewFilter Filter;
		TestTrue(TEXT("Visible by default"), Filter.IsNoiseVisible(Timeline, MakeTaggedNoise(NpcId, TEXT("Footstep"))));
		Filter.SetCategoryVisible(TEXT("Hearing"), false);
		TestFalse(TEXT("Hidden with hearing"), Filter.IsNoiseVisible(Timeline, MakeTaggedNoise(NpcId, TEXT("Footstep"))));
	}
	{
		FAIAwarenessViewFilter Filter;
		Filter.SetSourceVisible(UE::AIAwarenessInsights::SourceKinds::NPC, false);
		TestFalse(TEXT("Hidden NPC instigator"), Filter.IsNoiseVisible(Timeline, MakeTaggedNoise(NpcId, TEXT("Footstep"))));
		TestTrue(TEXT("Player instigator shown"), Filter.IsNoiseVisible(Timeline, MakeTaggedNoise(PlayerId, TEXT("Footstep"))));
	}
	{
		FAIAwarenessViewFilter Filter;
		Filter.SetTagVisible(TEXT("Footstep"), false);
		TestFalse(TEXT("Hidden tag"), Filter.IsNoiseVisible(Timeline, MakeTaggedNoise(PlayerId, TEXT("Footstep"))));
		TestTrue(TEXT("Other tag shown"), Filter.IsNoiseVisible(Timeline, MakeTaggedNoise(PlayerId, TEXT("WeaponFiring"))));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAIAwarenessViewFilterPerceptionChangeTest, "AIAwareness.Filter.PerceptionChangeVisibility", UE::AIAwarenessInsights::Tests::TestFlags)
bool FAIAwarenessViewFilterPerceptionChangeTest::RunTest(const FString& Parameters)
{
	using namespace UE::AIAwarenessInsights::Tests;
	using namespace UE::AIAwarenessInsights::Tests::ViewFilter;
	const FAIAwarenessTimeline Timeline = MakeTimeline();
	FAIAwarenessPerceptionStateRecord Change;
	Change.TargetId = NpcId;
	Change.Cause = SenseSeeing;

	FAIAwarenessViewFilter Filter;
	TestTrue(TEXT("Visible by default"), Filter.IsPerceptionChangeVisible(Timeline, Change));
	Filter.SetCategoryVisible(TEXT("Sight"), false);
	TestFalse(TEXT("Hidden by cause category"), Filter.IsPerceptionChangeVisible(Timeline, Change));
	Filter.SetCategoryVisible(TEXT("Sight"), true);
	Filter.SetSourceVisible(UE::AIAwarenessInsights::SourceKinds::NPC, false);
	TestFalse(TEXT("Hidden by target source"), Filter.IsPerceptionChangeVisible(Timeline, Change));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
