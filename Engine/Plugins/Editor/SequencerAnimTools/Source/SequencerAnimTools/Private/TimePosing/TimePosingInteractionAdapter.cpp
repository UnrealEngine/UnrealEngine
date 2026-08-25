// Copyright Epic Games, Inc. All Rights Reserved.

#include "TimePosing/TimePosingInteractionAdapter.h"

#include "Input/Events.h"
#include "Input/Reply.h"
#include "Layout/Geometry.h"
#include "TimePosing/TimePosingData.h"
#include "TimePosing/TimePosingRendering.h"
#include "TimePosing/TimePosingSettings.h"
#include "TimePosing/TimePosingTool.h"

namespace UE::AIE::TimePosing
{
	void FTimePosingInteractionAdapter::Paint(
		const FGeometry& InGeometry,
		FSlateWindowElementList& OutDrawElements,
		int32 InLayerId,
		ESlateDrawEffect InDrawEffects,
		const TFunction<double(FFrameNumber)>& InFrameToLocalPixelX,
		const FTimePosingTool* InTool) const
	{
		if (!InTool || !InFrameToLocalPixelX)
		{
			return;
		}
		const UTimePosingData* Data = InTool->GetData();
		if (!Data)
		{
			return;
		}

		FTimePosingPaintContext Ctx;
		Ctx.Geometry = InGeometry;
		Ctx.DrawElements = &OutDrawElements;
		Ctx.LayerId = InLayerId;
		Ctx.DrawEffects = InDrawEffects;
		Ctx.FrameToLocalPixelX = InFrameToLocalPixelX;

		if (const UTimePosingSettings* Settings = GetDefault<UTimePosingSettings>())
		{
			Ctx.CenterColor = Settings->CenterColor;
			Ctx.FalloffColor = Settings->FalloffColor;
		}

		PaintTool(Ctx, *Data, InTool);
	}

	FReply FTimePosingInteractionAdapter::OnMouseButtonDown(
		SWidget& InOwningWidget,
		const FGeometry& InGeometry,
		const FPointerEvent& InMouseEvent,
		const TFunction<double(FFrameNumber)>& InFrameToLocalPixelX,
		FTimePosingTool* InTool)
	{
		if (InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
		{
			return FReply::Unhandled();
		}
		if (!InTool || InTool->GetData() == nullptr || !InFrameToLocalPixelX)
		{
			return FReply::Unhandled();
		}

		// While scrubbing, never begin an anchor interaction - return before stashing MouseDownOp so no
		// drag can start from a leftover op, and let the click fall through to time scrubbing.
		if (bScrubbing)
		{
			return FReply::Unhandled();
		}

		const FVector2D LocalPos = InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition());

		const TOptional<EAnchor> Hit = InTool->HitTest(
			LocalPos.X, LocalPos.Y, InGeometry.GetLocalSize().Y, InFrameToLocalPixelX);
		if (!Hit.IsSet())
		{
			return FReply::Unhandled();
		}

		MouseDownOp.Emplace(LocalPos, InMouseEvent.GetEffectingButton(), *Hit);

		return FReply::Handled().PreventThrottling();
	}

	FReply FTimePosingInteractionAdapter::OnMouseMove(
		SWidget& InOwningWidget,
		const FGeometry& InGeometry,
		const FPointerEvent& InMouseEvent,
		const TFunction<FFrameNumber(double)>& InLocalPixelXToFrame,
		FTimePosingTool* InTool)
	{
		if (!MouseDownOp.IsSet())
		{
			return FReply::Unhandled();
		}

		if (!InTool || !InLocalPixelXToFrame)
		{
			MouseDownOp.Reset();
			return FReply::Unhandled();
		}

		FReply Reply = FReply::Handled();

		if (MouseDownOp->DelayedDrag.IsDragging())
		{
			const FVector2D LocalPos = InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition());
			const FFrameNumber MouseFrame = InLocalPixelXToFrame(LocalPos.X);
			InTool->UpdateDrag(MouseFrame);
		}
		else if (MouseDownOp->DelayedDrag.AttemptDragStart(InMouseEvent))
		{
			const FFrameNumber MouseStartFrame = InLocalPixelXToFrame(MouseDownOp->DelayedDrag.GetInitialPosition().X);
			InTool->BeginDrag(MouseDownOp->PendingAnchor, MouseStartFrame);

			const FVector2D LocalPos = InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition());
			InTool->UpdateDrag(InLocalPixelXToFrame(LocalPos.X));

			Reply.CaptureMouse(InOwningWidget.AsShared());
		}

		return Reply;
	}

	FReply FTimePosingInteractionAdapter::OnMouseButtonUp(
		SWidget& InOwningWidget,
		const FGeometry& InGeometry,
		const FPointerEvent& InMouseEvent,
		FTimePosingTool* InTool)
	{
		if (!MouseDownOp.IsSet())
		{
			return FReply::Unhandled();
		}

		FReply Reply = FReply::Handled();
		if (MouseDownOp->DelayedDrag.IsDragging())
		{
			if (InTool)
			{
				InTool->EndDrag();
			}
			Reply.ReleaseMouseCapture();
		}
		MouseDownOp.Reset();
		return Reply;
	}

	void FTimePosingInteractionAdapter::OnFocusLost(const FFocusEvent& InFocusEvent, FTimePosingTool* InTool)
	{
		if (MouseDownOp.IsSet() && MouseDownOp->DelayedDrag.IsDragging() && InTool)
		{
			InTool->EndDrag();
		}
		MouseDownOp.Reset();
	}

	void FTimePosingInteractionAdapter::Reset()
	{
		MouseDownOp.Reset();
		bScrubbing = false;
	}
}
