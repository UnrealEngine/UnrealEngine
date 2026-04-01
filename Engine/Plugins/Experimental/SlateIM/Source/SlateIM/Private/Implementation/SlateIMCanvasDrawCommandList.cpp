// Copyright Epic Games, Inc. All Rights Reserved.

#include "Implementation/SlateIMCanvasDrawCommandList.h"

#include "SlateIM.h"

USlateIMCanvasDrawCommandList::USlateIMCanvasDrawCommandList()
	: UpdateType(SlateIM::Canvas::ECanvasUpdateType::EveryFrame)
	, bInvalidated(true)
{
}

SlateIM::Canvas::ECanvasUpdateType USlateIMCanvasDrawCommandList::GetUpdateType() const
{
	return UpdateType;
}

void USlateIMCanvasDrawCommandList::SetUpdateType(SlateIM::Canvas::ECanvasUpdateType InUpdateType)
{
	UpdateType = InUpdateType;
}

void USlateIMCanvasDrawCommandList::Invalidate()
{
	bInvalidated = true;
}

bool USlateIMCanvasDrawCommandList::NeedsUpdate() const
{
	switch (UpdateType)
	{
		case SlateIM::Canvas::ECanvasUpdateType::Invalidation:
			return bInvalidated;

		case SlateIM::Canvas::ECanvasUpdateType::EveryFrame:
			return true;

		default:
			ensureAlwaysMsgf(false, TEXT("Invalid update time [%d]."), static_cast<uint8>(UpdateType));
			return false;
	}
}

void USlateIMCanvasDrawCommandList::EnqueueCommand(FCanvasDrawCommand&& InDrawCommand)
{
	DrawCommands.Add(Forward<FCanvasDrawCommand>(InDrawCommand));
}

void USlateIMCanvasDrawCommandList::ProcessCommands(UCanvas* InCanvas, int32 InWidth, int32 InHeight)
{
	for (const FCanvasDrawCommand& DrawCommand : DrawCommands)
	{
		DrawCommand.ExecuteIfBound(InCanvas);
	}

	// Make sure all delegates are deleted
	DrawCommands.Reset();

	// Reset invalidation as we've now been drawn.
	bInvalidated = false;
}
