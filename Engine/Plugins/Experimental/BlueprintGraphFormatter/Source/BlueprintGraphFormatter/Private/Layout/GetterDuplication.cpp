// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FormatterLayoutState.h"

namespace BlueprintGraphFormatter
{
namespace Private
{
	/** True when a wire from this output pin comes from the Get, directly or through reroutes. */
	bool PinFeedsFromNode(const FGraphSnapshot& Snapshot, int32 OutputPin, int32 Node, bool* OutSelectedReroute = nullptr)
	{
		bool bSelectedReroute = false;
		for (int32 Depth = 0; Depth <= Snapshot.Nodes.Num(); ++Depth)
		{
			const int32 Owner = Snapshot.Pins[OutputPin].OwnerNode;
			if (Owner == Node)
			{
				if (OutSelectedReroute)
				{
					*OutSelectedReroute |= bSelectedReroute;
				}
				return true;
			}
			if (Snapshot.Nodes[Owner].Kind != EFormatNodeKind::Knot)
			{
				return false;
			}
			bSelectedReroute |= Snapshot.Nodes[Owner].bSelected;
			// A data reroute's input takes one wire, so the first link is the only one.
			int32 KnotIn = INDEX_NONE;
			for (int32 KnotPin : Snapshot.Nodes[Owner].Pins)
			{
				if (!Snapshot.Pins[KnotPin].bOutput)
				{
					KnotIn = KnotPin;
					break;
				}
			}
			if (KnotIn == INDEX_NONE || Snapshot.Pins[KnotIn].LinkedTo.IsEmpty())
			{
				return false;
			}
			OutputPin = Snapshot.Pins[KnotIn].LinkedTo[0];
		}
		return false;
	}

	/**
	 * A reroute whose output feeds nothing carries nothing, so the cut climbs the chain and the reroute pass removes them.
	 * That pass removes an unwired reroute whatever its label.
	 */
	void CutDeadReroutes(FGraphSnapshot& Snapshot, int32 OutputPin)
	{
		for (int32 Depth = 0; Depth <= Snapshot.Nodes.Num(); ++Depth)
		{
			const int32 Owner = Snapshot.Pins[OutputPin].OwnerNode;
			if (Snapshot.Nodes[Owner].Kind != EFormatNodeKind::Knot || !Snapshot.Pins[OutputPin].LinkedTo.IsEmpty())
			{
				return;
			}
			int32 KnotIn = INDEX_NONE;
			for (int32 KnotPin : Snapshot.Nodes[Owner].Pins)
			{
				if (!Snapshot.Pins[KnotPin].bOutput)
				{
					KnotIn = KnotPin;
					break;
				}
			}
			if (KnotIn == INDEX_NONE || Snapshot.Pins[KnotIn].LinkedTo.IsEmpty())
			{
				return;
			}
			const TArray<int32> Feeds = Snapshot.Pins[KnotIn].LinkedTo;
			for (int32 Feed : Feeds)
			{
				Snapshot.Pins[Feed].LinkedTo.Remove(KnotIn);
			}
			Snapshot.Pins[KnotIn].LinkedTo.Reset();
			Snapshot.DeadKnots.Add(Owner);
			if (Feeds.Num() != 1)
			{
				return;
			}
			OutputPin = Feeds[0];
		}
	}
}

void AddDuplicateGetters(const FGraphSnapshot& Base, const TArray<FGetterSplit>& Splits, FGraphSnapshot& OutSnapshot)
{
	using namespace Private;
	OutSnapshot = Base;
	for (int32 SplitIndex = 0; SplitIndex < Splits.Num(); ++SplitIndex)
	{
		const FGetterSplit& Split = Splits[SplitIndex];
		const FFormatNode& Source = Base.Nodes[Split.SourceNode];
		int32 SourceOut = INDEX_NONE;
		for (int32 PinIndex : Source.Pins)
		{
			const FFormatPin& Pin = Base.Pins[PinIndex];
			if (Pin.bOutput && !Pin.bExec && !Pin.bHidden)
			{
				SourceOut = PinIndex;
				break;
			}
		}
		check(SourceOut != INDEX_NONE);

		const int32 CopyNode = OutSnapshot.Nodes.Num();
		const int32 CopyPin = OutSnapshot.Pins.Num();
		const int32 Consumer = Base.Pins[Split.TargetPin].OwnerNode;

		FFormatNode Copy = Source;
		// The id is made from the split so every press builds the same copy; the layout breaks ties by it.
		Copy.Guid = FGuid(0x44555047u, static_cast<uint32>(Split.SourceNode), static_cast<uint32>(Split.TargetPin), static_cast<uint32>(SplitIndex));
		Copy.Pins = { CopyPin };
		Copy.bSelected = false;
		// The spawned Get carries no comment, so it has no bubble.
		Copy.BubbleHeight = 0.f;
		Copy.bBubbleVisible = false;
		Copy.bMovable = true;
		// The copy is one Get for one pin. It is never split again, which would leave the original unread.
		Copy.bDuplicableGetter = false;
		Copy.GetterConsumer = Consumer;
		Copy.DebugTitle += TEXT(" (copy)");
		// A start for the layout, which places it; level with the pin it feeds, left of its consumer.
		Copy.Pos = FVector2f(Base.Nodes[Consumer].Pos.X - Source.Size.X, Base.Nodes[Consumer].Pos.Y + Base.Pins[Split.TargetPin].Offset.Y - Base.Pins[SourceOut].Offset.Y);
		OutSnapshot.Nodes.Add(MoveTemp(Copy));
		OutSnapshot.NodeByGuid.Add(OutSnapshot.Nodes[CopyNode].Guid, CopyNode);

		FFormatPin NewPin = Base.Pins[SourceOut];
		NewPin.OwnerNode = CopyNode;
		NewPin.LinkedTo.Reset();
		OutSnapshot.Pins.Add(MoveTemp(NewPin));

		// The router splits only a pin with one wire, so that wire is the one from the Get.
		TArray<int32> Kept;
		TArray<int32> Cut;
		bool bSelectedReroute = false;
		for (int32 Linked : OutSnapshot.Pins[Split.TargetPin].LinkedTo)
		{
			(PinFeedsFromNode(OutSnapshot, Linked, Split.SourceNode, &bSelectedReroute) ? Cut : Kept).Add(Linked);
		}
		for (int32 Linked : Cut)
		{
			OutSnapshot.Pins[Linked].LinkedTo.Remove(Split.TargetPin);
		}
		Kept.Add(CopyPin);
		OutSnapshot.Pins[Split.TargetPin].LinkedTo = Kept;
		// A selected reroute that carried the wire keeps its consumer's block in the selection on the next run.
		OutSnapshot.Nodes[Consumer].bSelected |= bSelectedReroute;
		OutSnapshot.Pins[CopyPin].LinkedTo = { Split.TargetPin };
		for (int32 Linked : Cut)
		{
			CutDeadReroutes(OutSnapshot, Linked);
		}
	}
}

}
