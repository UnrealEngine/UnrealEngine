// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorGizmos/GizmoElementText.h"

#include "CanvasItem.h"
#include "CanvasTypes.h"

#include "Engine/Engine.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GizmoElementText)

void UGizmoElementText::Render(IToolsContextRenderAPI* RenderAPI, const FRenderTraversalState& RenderState)
{
	// Empty, work done in DrawHUD
}

void UGizmoElementText::DrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI, const FRenderTraversalState& RenderState)
{
	if (!Canvas)
	{
		return;
	}

	if (Text.IsEmpty())
	{
		return;
	}

	FRenderTraversalState CurrentRenderState(RenderState);
	bool bVisibleViewDependent = UpdateRenderState(RenderAPI, Center, CurrentRenderState);

	if (bVisibleViewDependent)
	{
		const FVector WorldCenter = CurrentRenderState.LocalToWorldTransform.TransformPosition(FVector::ZeroVector);

		// WorldToPixel doesn't account for DPIScale
		FVector2D ScreenCenter2D;
		RenderAPI->GetSceneView()->WorldToPixel(WorldCenter, ScreenCenter2D);

		const float DPIScale = Canvas->GetDPIScale();

		FCanvasTextItem TextItem(ScreenCenter2D / DPIScale, Text, GetFont(), CurrentRenderState.GetCurrentVertexColor());
		TextItem.Scale = FVector2D::One();

		if (bUseShadow)
		{
			TextItem.EnableShadow(ShadowColor, FVector2D(ShadowOffset.X, ShadowOffset.Y));
		}

		// TextItem.Position
		TextItem.bCentreX = HorizontalAlignment == EGizmoElementTextHorizontalAlignment::Center;
		TextItem.bCentreY = VerticalAlignment == EGizmoElementTextVerticalAlignment::Center;

		TextItem.Draw(Canvas);

		LastDrawnSize = FVector2f(TextItem.DrawnSize.X, TextItem.DrawnSize.Y);
	}
}

FInputRayHit UGizmoElementText::LineTrace(const UGizmoViewContext* ViewContext, const FLineTraceTraversalState& LineTraceState, const FVector& RayOrigin, const FVector& RayDirection, FLineTraceOutput& OutLineTraceOutput)
{
	// Text isn't hit-testable
	return FInputRayHit();
}

void UGizmoElementText::SetText(const FText& InText)
{
	if (!Text.EqualTo(InText))
	{
		Text = InText;
	}
}

const FText& UGizmoElementText::GetText() const
{
	return Text;
}

void UGizmoElementText::SetFont(UFont* InFont)
{
	if (Font != InFont)
	{
		Font = InFont;
	}
}

const UFont* UGizmoElementText::GetFont() const
{
	if (Font)
	{
		return Font;
	}

	return GEngine->GetSmallFont();
}

void UGizmoElementText::SetHorizontalAlignment(const EGizmoElementTextHorizontalAlignment InHorizontalAlignment)
{
	HorizontalAlignment = InHorizontalAlignment;
}

const EGizmoElementTextHorizontalAlignment UGizmoElementText::GetHorizontalAlignment() const
{
	return HorizontalAlignment;
}

void UGizmoElementText::SetVerticalAlignment(const EGizmoElementTextVerticalAlignment InVerticalAlignment)
{
	VerticalAlignment = InVerticalAlignment;
}

const EGizmoElementTextVerticalAlignment UGizmoElementText::GetVerticalAlignment() const
{
	return VerticalAlignment;
}

void UGizmoElementText::SetCenter(const FVector& InCenter)
{
	if (Center != InCenter)
	{
		Center = InCenter;
	}
}

FVector UGizmoElementText::GetCenter() const
{
	return Center;
}

void UGizmoElementText::SetEnableShadow(const bool bInEnable)
{
	if (bUseShadow != bInEnable)
	{
		bUseShadow = bInEnable;
	}
}

bool UGizmoElementText::GetEnableShadow() const
{
	return bUseShadow;
}

void UGizmoElementText::SetShadowOffset(const FVector2f& InOffset)
{
	if (!ShadowOffset.Equals(InOffset))
	{
		ShadowOffset = InOffset;
	}
}

const FVector2f& UGizmoElementText::GetShadowOffset() const
{
	return ShadowOffset;
}

void UGizmoElementText::SetShadowColor(const FLinearColor& InShadowColor)
{
	if (!ShadowColor.Equals(InShadowColor))
	{
		ShadowColor = InShadowColor;
	}
}

const FLinearColor& UGizmoElementText::GetShadowColor() const
{
	return ShadowColor;
}

FVector2f UGizmoElementText::GetDrawnSize() const
{
	return LastDrawnSize;
}

bool UGizmoElementText::UpdateRenderState(IToolsContextRenderAPI* RenderAPI, const FVector& InLocalCenter, FRenderTraversalState& InOutRenderState)
{
	return GetText().IsEmpty() || Super::UpdateRenderState(RenderAPI, InLocalCenter, InOutRenderState);
}
