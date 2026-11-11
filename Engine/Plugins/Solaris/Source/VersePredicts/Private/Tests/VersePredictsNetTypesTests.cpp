// Copyright Epic Games, Inc. All Rights Reserved.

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

#endif // WITH_DEV_AUTOMATION_TESTS
