// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassCoreTypes.h"

FString LexToString(const EMassObservedOperationFlags Value)
{
	switch (Value)
	{
	case EMassObservedOperationFlags::None:
		return ("None");
	case EMassObservedOperationFlags::AddElement:
		return ("AddElement");
	case EMassObservedOperationFlags::RemoveElement:
		return ("RemoveElement");
	case EMassObservedOperationFlags::CreateEntity:
		return ("CreateEntity");
	case EMassObservedOperationFlags::DestroyEntity:
		return ("DestroyEntity");
	case EMassObservedOperationFlags::Add:
		return ("AddElement | CreateEntity");
	case EMassObservedOperationFlags::Remove:
		return ("RemoveElement | DestroyEntity");
	case EMassObservedOperationFlags::All:
		return ("Add | Remove");
	default:
		return "UNDEFINED";
	}
}

void FMassGenericPayloadView::SwapElementsToEnd(const int32 StartIndex, int32 NumToMove)
{
	check(StartIndex >= 0 && NumToMove >= 0);

	if (UNLIKELY(NumToMove <= 0 || StartIndex < 0))
	{
		return;
	}

	TArray<uint8, TInlineAllocator<16>> MovedElements;

	for (FStructArrayView& StructArrayView : Content)
	{
		check((StartIndex + NumToMove) <= StructArrayView.Num());
		if (StartIndex + NumToMove >= StructArrayView.Num() - 1)
		{
			// nothing to do here, the elements are already at the back
			continue;
		}

		uint8* ViewData = static_cast<uint8*>(StructArrayView.GetData());
		const uint32 ElementSize = StructArrayView.GetTypeSize();
		const uint32 MovedStartOffset = StartIndex * ElementSize;
		const uint32 MovedSize = NumToMove * ElementSize;
		const uint32 MoveOffset = (StructArrayView.Num() - (StartIndex + NumToMove)) * ElementSize;

		MovedElements.Reset();
		MovedElements.Append(ViewData + MovedStartOffset, MovedSize);
		FMemory::Memmove(ViewData + MovedStartOffset, ViewData + MovedStartOffset + MovedSize, MoveOffset);
		FMemory::Memcpy(ViewData + MovedStartOffset + MoveOffset, MovedElements.GetData(), MovedSize);
	}
}
