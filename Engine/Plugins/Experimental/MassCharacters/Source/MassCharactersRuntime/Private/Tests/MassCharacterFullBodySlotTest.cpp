// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/MassCharacterFullBody.h"
#include "Misc/AutomationTest.h"

namespace UE::MassCharacters::FullBody::Tests
{
	/** Drives GFrameCounter directly, restoring it on scope exit so a failure cannot leak a bogus frame. */
	struct FScopedFrameCounter
	{
		explicit FScopedFrameCounter(const uint64 InFrame)
			: Saved(GFrameCounter)
		{
			GFrameCounter = InFrame;
		}

		~FScopedFrameCounter()
		{
			GFrameCounter = Saved;
		}

		void Advance(const uint64 Count = 1)
		{
			GFrameCounter += Count;
		}
	private:
		uint64 Saved;
	};

	static FAnimSequenceTrackAutoPlayData MakePose(const int32 SequenceIndex)
	{
		FAnimSequenceTrackAutoPlayData Pose;
		Pose.SequenceIndex = SequenceIndex;
		return Pose;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassFullBodySlotPriorityTest,
	"System.Mass.Characters.FullBody.HighestPriorityWins",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMassFullBodySlotPriorityTest::RunTest(const FString& Parameters)
{
	using namespace UE::MassCharacters::FullBody;
	using namespace UE::MassCharacters::FullBody::Tests;

	// For distinct priorities the winner is the same whichever order they offer in.
	{
		FScopedFrameCounter Frame(1000);
		FMassCharacterFullBodyFragment Slot;

		TestTrue(TEXT("Low priority takes an open slot"), TryWrite(Slot, 10, MakePose(1)));
		TestTrue(TEXT("High priority takes it off the low one"), TryWrite(Slot, 100, MakePose(2)));
		TestEqual(TEXT("High priority pose is the one held"), Slot.AnimData.SequenceIndex, 2);
		TestEqual(TEXT("Slot records the winning priority"), int32(Slot.Priority), 100);
	}

	{
		FScopedFrameCounter Frame(1000);
		FMassCharacterFullBodyFragment Slot;

		TestTrue(TEXT("High priority takes an open slot"), TryWrite(Slot, 100, MakePose(2)));
		TestFalse(TEXT("Low priority is rejected after it"), TryWrite(Slot, 10, MakePose(1)));
		TestEqual(TEXT("High priority pose is still the one held"), Slot.AnimData.SequenceIndex, 2);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassFullBodySlotTieTest,
	"System.Mass.Characters.FullBody.TiesGoToFirstOffer",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMassFullBodySlotTieTest::RunTest(const FString& Parameters)
{
	using namespace UE::MassCharacters::FullBody;
	using namespace UE::MassCharacters::FullBody::Tests;

	FScopedFrameCounter Frame(2000);
	FMassCharacterFullBodyFragment Slot;

	// Equal priorities are order dependent, so every driver needs its own number.
	TestTrue(TEXT("First offer at a given priority wins"), TryWrite(Slot, 50, MakePose(7)));
	TestFalse(TEXT("Second offer at the same priority loses"), TryWrite(Slot, 50, MakePose(8)));
	TestEqual(TEXT("The first offer's pose is held"), Slot.AnimData.SequenceIndex, 7);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassFullBodySlotStalenessTest,
	"System.Mass.Characters.FullBody.SlotReopensNextFrame",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMassFullBodySlotStalenessTest::RunTest(const FString& Parameters)
{
	using namespace UE::MassCharacters::FullBody;
	using namespace UE::MassCharacters::FullBody::Tests;

	FScopedFrameCounter Frame(3000);
	FMassCharacterFullBodyFragment Slot;

	TestTrue(TEXT("Death-priority offer takes the slot"), TryWrite(Slot, 100, MakePose(1)));
	TestFalse(TEXT("A lower offer cannot take it in the same frame"), TryWrite(Slot, 10, MakePose(2)));

	// A claim only holds for its own frame; nothing explicitly releases the slot.
	Frame.Advance();
	TestTrue(TEXT("The same low offer takes it once the frame moves on"), TryWrite(Slot, 10, MakePose(2)));
	TestEqual(TEXT("Slot holds the new frame's pose"), Slot.AnimData.SequenceIndex, 2);
	TestEqual(TEXT("Slot holds the new frame's priority"), int32(Slot.Priority), 10);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassFullBodySlotBaselineTest,
	"System.Mass.Characters.FullBody.BaselineIsOverridableButAlwaysLands",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMassFullBodySlotBaselineTest::RunTest(const FString& Parameters)
{
	using namespace UE::MassCharacters::FullBody;
	using namespace UE::MassCharacters::FullBody::Tests;

	// The baseline has to land when nothing else offers, and lose when something does, in either order.
	{
		FScopedFrameCounter Frame(4000);
		FMassCharacterFullBodyFragment Slot;

		TestTrue(TEXT("Baseline lands on an untouched frame"), TryWrite(Slot, BaselinePriority, MakePose(3)));
		TestEqual(TEXT("Baseline pose is held"), Slot.AnimData.SequenceIndex, 3);
		TestFalse(TEXT("Baseline alone does not count as claimed"), IsClaimed(Slot));

		TestTrue(TEXT("A real driver overrides the baseline"), TryWrite(Slot, MinDriverPriority, MakePose(9)));
		TestEqual(TEXT("Driver pose is held"), Slot.AnimData.SequenceIndex, 9);
		TestTrue(TEXT("The slot now reads as claimed"), IsClaimed(Slot));
	}

	{
		FScopedFrameCounter Frame(4000);
		FMassCharacterFullBodyFragment Slot;

		// Baseline running second must not stomp the driver that already won.
		TestTrue(TEXT("Driver takes the slot first"), TryWrite(Slot, MinDriverPriority, MakePose(9)));
		TestFalse(TEXT("Baseline cannot take it back"), TryWrite(Slot, BaselinePriority, MakePose(3)));
		TestEqual(TEXT("Driver pose survives the baseline write"), Slot.AnimData.SequenceIndex, 9);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassFullBodySuppressionTest,
	"System.Mass.Characters.FullBody.LayerSuppressionFollowsTheWinner",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMassFullBodySuppressionTest::RunTest(const FString& Parameters)
{
	using namespace UE::MassCharacters::FullBody;
	using namespace UE::MassCharacters::FullBody::Tests;

	FScopedFrameCounter Frame(5000);
	FMassCharacterFullBodyFragment Slot;

	TestFalse(TEXT("An untouched slot suppresses nothing"), AreLayersSuppressed(Slot));

	// Suppression follows the driver holding the slot.
	TestTrue(TEXT("A suppressing driver takes the slot"), TryWrite(Slot, 10, MakePose(1), /*bSuppressLayers*/ true));
	TestTrue(TEXT("Layers are suppressed"), AreLayersSuppressed(Slot));

	TestTrue(TEXT("A higher non-suppressing driver overrides it"), TryWrite(Slot, 20, MakePose(2), /*bSuppressLayers*/ false));
	TestFalse(TEXT("Suppression clears with the losing driver"), AreLayersSuppressed(Slot));

	// A rejected offer must not leak its flag onto the winner.
	TestFalse(TEXT("A losing suppressing offer is rejected"), TryWrite(Slot, 5, MakePose(3), /*bSuppressLayers*/ true));
	TestFalse(TEXT("Rejected offer does not suppress"), AreLayersSuppressed(Slot));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassFullBodySuppressionWindowTest,
	"System.Mass.Characters.FullBody.SuppressionSurvivesOneFrame",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMassFullBodySuppressionWindowTest::RunTest(const FString& Parameters)
{
	using namespace UE::MassCharacters::FullBody;
	using namespace UE::MassCharacters::FullBody::Tests;

	FScopedFrameCounter Frame(6000);
	FMassCharacterFullBodyFragment Slot;

	TryWrite(Slot, 10, MakePose(1), /*bSuppressLayers*/ true);
	TestTrue(TEXT("Suppressed on the claiming frame"), AreLayersSuppressed(Slot));

	// Covers a layer writer that runs before the drivers and would otherwise see the flag a frame late.
	Frame.Advance();
	TestTrue(TEXT("Still suppressed one frame later"), AreLayersSuppressed(Slot));

	Frame.Advance();
	TestFalse(TEXT("Suppression lapses after that"), AreLayersSuppressed(Slot));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassFullBodySlotFrameZeroTest,
	"System.Mass.Characters.FullBody.BaselineLandsOnFrameZero",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMassFullBodySlotFrameZeroTest::RunTest(const FString& Parameters)
{
	using namespace UE::MassCharacters::FullBody;
	using namespace UE::MassCharacters::FullBody::Tests;

	// GFrameCounter is zero on the first frame. The sentinel sits above any real frame, so the slot is open.
	FScopedFrameCounter Frame(0);
	FMassCharacterFullBodyFragment Slot;

	TestTrue(TEXT("Baseline lands on frame zero"), TryWrite(Slot, BaselinePriority, MakePose(5)));
	TestEqual(TEXT("Baseline pose is held on frame zero"), Slot.AnimData.SequenceIndex, 5);

	// And the slot still behaves normally from there.
	TestTrue(TEXT("A driver still overrides it on frame zero"), TryWrite(Slot, MinDriverPriority, MakePose(6)));
	TestEqual(TEXT("Driver pose is held"), Slot.AnimData.SequenceIndex, 6);

	// Frame zero is the one frame where the unwritten sentinel wraps under subtraction. TryWrite sets
	// bSuppressLayers alongside FrameWritten, so this pairing only arises if that changes.
	FMassCharacterFullBodyFragment Unwritten;
	Unwritten.bSuppressLayers = true;
	TestFalse(TEXT("An unwritten slot does not suppress on frame zero"), AreLayersSuppressed(Unwritten));
	TestFalse(TEXT("An unwritten slot is not claimed on frame zero"), IsClaimed(Unwritten));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
