// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VersePredictsNetTypes.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

// The bookkeeping the server pass relies on:
// a node's bit on an object cell means at least one field is marked for that node.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVersePredictsDirtyCellsClearFieldDirtyTest, "Verse.Predicts.DirtyCells.ClearFieldDirty",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FVersePredictsDirtyCellsClearFieldDirtyTest::RunTest(const FString& Parameters)
{
	using namespace VersePredictsNet;
	const FVersePredictsID Cell{EPredictsKind::Object, 1, 1};
	const FAnsiString Transform("LocalTransform");
	const FAnsiString Collected("Collected");
	const FVersePredictsNode Server = FVersePredictsNode::Server();
	const FVersePredictsNode ClientOne{1};
	const FVersePredictsNode ClientTwo{2};
	auto BitOf = [&Cell](const FDirtyCells& Cells, FVersePredictsNode Node)
	{
		const UE::Net::FNetBitArray& Bits = Cells.DirtyBits[Node.Value][int32(Cell.Kind())];
		return Cell.Seq() < Bits.GetNumBits() && Bits.GetBit(Cell.Seq());
	};

	// A var marked for one client alone and a server-marked transform cleared before the pass:
	// the server's bit goes with its last field, the client's stays with its var.
	{
		FDirtyCells Cells;
		Cells.MarkFieldDirty(Cell, Collected, ClientOne);
		Cells.MarkFieldDirty(Cell, Transform, Server);
		Cells.ClearFieldDirty(Cell, Transform);
		TestFalse(TEXT("the server's bit is clear after its last field"), BitOf(Cells, Server));
		TestTrue(TEXT("client 1's bit stays with its var"), BitOf(Cells, ClientOne));
		const TMap<FAnsiString, FNodeSet>* Fields = Cells.DirtyFields.Find(Cell);
		const FNodeSet* CollectedNodes = Fields != nullptr ? Fields->Find(Collected) : nullptr;
		TestTrue(TEXT("the var stays marked for client 1 alone"),
			Fields != nullptr && Fields->Num() == 1 && CollectedNodes != nullptr
			&& CollectedNodes->Contains(ClientOne) && !CollectedNodes->Contains(Server));
	}

	// The transform marked for two clients and the var for one:
	// the client with nothing left loses its bit, the other keeps it.
	{
		FDirtyCells Cells;
		Cells.MarkFieldDirty(Cell, Transform, ClientOne);
		Cells.MarkFieldDirty(Cell, Transform, ClientTwo);
		Cells.MarkFieldDirty(Cell, Collected, ClientOne);
		Cells.ClearFieldDirty(Cell, Transform);
		TestFalse(TEXT("client 2's bit is clear after its last field"), BitOf(Cells, ClientTwo));
		TestTrue(TEXT("client 1's bit stays with its var"), BitOf(Cells, ClientOne));
	}

	// The cell's last field takes the cell's entry with it, and a second clear or an unknown cell changes nothing.
	{
		FDirtyCells Cells;
		Cells.MarkFieldDirty(Cell, Transform, Server);
		Cells.ClearFieldDirty(Cell, Transform);
		TestFalse(TEXT("the cell's entry goes with its last field"), Cells.DirtyFields.Contains(Cell));
		TestTrue(TEXT("nothing is dirty after the last field"), Cells.IsEmpty());
		Cells.ClearFieldDirty(Cell, Transform);
		Cells.ClearFieldDirty(FVersePredictsID{EPredictsKind::Object, 2, 1}, Transform);
		TestTrue(TEXT("a repeated or unknown clear leaves nothing dirty"), Cells.IsEmpty());
	}
	return true;
}

// What a client reads from the server's notices about an Object slot, across the generations that use the slot.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVersePredictsClientObjectRelevancyGenerationsTest, "Verse.Predicts.ClientObjectRelevancy.Generations",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FVersePredictsClientObjectRelevancyGenerationsTest::RunTest(const FString& Parameters)
{
	using namespace VersePredictsNet;
	const FVersePredictsID Older{EPredictsKind::Object, 3, 1};
	const FVersePredictsID Newer{EPredictsKind::Object, 3, 2};
	const FVersePredictsID Newest{EPredictsKind::Object, 3, 3};
	const FVersePredictsID OtherSlot{EPredictsKind::Object, 4, 1};
	const FVersePredictsID Header{EPredictsKind::ObjectHeader, 3, 1};

	// A cell the client has heard nothing about is relevant, and a notice is about its own Object slot only.
	{
		FClientObjectRelevancy Relevancy;
		TestTrue(TEXT("a cell never heard of is relevant"), Relevancy.IsRelevant(Older));
		Relevancy.Set(Older, false);
		TestFalse(TEXT("an irrelevant notice makes the cell irrelevant"), Relevancy.IsRelevant(Older));
		TestTrue(TEXT("another slot is not affected"), Relevancy.IsRelevant(OtherSlot));
		Relevancy.Set(Header, false);
		TestTrue(TEXT("a cell that is no Object cell stays relevant"), Relevancy.IsRelevant(Header));
		Relevancy.Set(Older, true);
		TestTrue(TEXT("a relevant notice makes the cell relevant again"), Relevancy.IsRelevant(Older));
	}

	// The tombstone of the generation last heard of leaves the slot as if nothing had been heard:
	// a late reference to that generation then waits for the cell, as a reference to an unknown cell does.
	{
		FClientObjectRelevancy Relevancy;
		Relevancy.Set(Older, false);
		Relevancy.Forget(Older);
		TestTrue(TEXT("a forgotten cell is relevant"), Relevancy.IsRelevant(Older));
	}

	// Once a notice has named a newer generation of the slot, the older generation is irrelevant and its tombstone does not
	// change that: a late reference to the older generation is applied as null instead of waiting.
	{
		FClientObjectRelevancy Relevancy;
		Relevancy.Set(Older, true);
		Relevancy.Set(Newer, true);
		TestFalse(TEXT("the older generation is irrelevant once a newer one is named"), Relevancy.IsRelevant(Older));
		TestTrue(TEXT("the newer generation is relevant"), Relevancy.IsRelevant(Newer));

		Relevancy.Forget(Older);
		TestFalse(TEXT("the older generation stays irrelevant after its tombstone"), Relevancy.IsRelevant(Older));
		TestTrue(TEXT("the older generation's tombstone leaves the newer notice"), Relevancy.IsRelevant(Newer));

		Relevancy.Set(Older, false);
		TestTrue(TEXT("a late notice about the older generation leaves the newer notice"), Relevancy.IsRelevant(Newer));

		Relevancy.Set(Newer, false);
		TestFalse(TEXT("an irrelevant notice makes the newer generation irrelevant"), Relevancy.IsRelevant(Newer));
		TestTrue(TEXT("a generation newer than any named is relevant"), Relevancy.IsRelevant(Newest));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
