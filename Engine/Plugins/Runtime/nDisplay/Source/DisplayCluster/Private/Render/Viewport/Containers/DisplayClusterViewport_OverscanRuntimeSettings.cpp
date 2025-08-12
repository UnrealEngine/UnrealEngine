// Copyright Epic Games, Inc. All Rights Reserved.

#include "Render/Viewport/Containers/DisplayClusterViewport_OverscanRuntimeSettings.h"
#include "Render/Viewport/DisplayClusterViewportHelpers.h"

#include "HAL/IConsoleManager.h"

int32 GDisplayClusterRenderOverscanEnable = 1;
static FAutoConsoleVariableRef CVarDisplayClusterRenderOverscanEnable(
	TEXT("nDisplay.render.overscan.enable"),
	GDisplayClusterRenderOverscanEnable,
	TEXT("Enable overscan feature.\n")
	TEXT(" 0 - to disable.\n"),
	ECVF_Default
);

int32 GDisplayClusterRenderOverscanMaxValue = 50;
static FAutoConsoleVariableRef CVarDisplayClusterRenderOverscanMaxValue(
	TEXT("nDisplay.render.overscan.max_percent"),
	GDisplayClusterRenderOverscanMaxValue,
	TEXT("Max percent for overscan (default 50).\n"),
	ECVF_Default
);

///////////////////////////////////////////////////////////////////////////////////////////
// FDisplayClusterViewport_OverscanRuntimeSettings
///////////////////////////////////////////////////////////////////////////////////////////
bool FDisplayClusterViewport_OverscanRuntimeSettings::UpdateProjectionAngles(
	const FDisplayClusterViewport_OverscanRuntimeSettings& InOverscanRuntimeSettings,
	const FIntPoint& InRenderTargetSize,
	double& InOutLeft,
	double& InOutRight,
	double& InOutTop,
	double& InOutBottom)
{
	if (InOverscanRuntimeSettings.bIsEnabled)
	{
		const FVector2D SizeFOV(InOutRight - InOutLeft, InOutTop - InOutBottom);
		const FMarginSet FovMargins = InOverscanRuntimeSettings.OverscanPercent * SizeFOV;

		InOutLeft   -= FovMargins.Left;
		InOutRight  += FovMargins.Right;
		InOutBottom -= FovMargins.Bottom;
		InOutTop    += FovMargins.Top;

		return true;
	}

	return false;
}

void FDisplayClusterViewport_OverscanRuntimeSettings::UpdateOverscanSettings(
	const FString& InViewportId,
	const FDisplayClusterViewport_OverscanSettings& InOverscanSettings,
	FDisplayClusterViewport_OverscanRuntimeSettings& InOutOverscanRuntimeSettings,
	FIntRect& InOutRenderTargetRect)
{
	// Disable viewport overscan feature
	if (!GDisplayClusterRenderOverscanEnable || !InOverscanSettings.bEnabled)
	{
		return;
	}

	const FIntPoint Size = InOutRenderTargetRect.Size();

	/**
	* We can't use negative overscan values.
	* The idea behind the overscan is to add extra space on the sides of the RTT.
	* Note: this only applies to regular viewports (Outers, etc.).
	*
	* The inner frustum viewport has its own implementation for the overscan feature called "CustomFrustum".
	* (see FDisplayClusterViewport_CustomFrustumRuntimeSettings)
	*/
	const double OverscanMaxValue = FMath::Max(0, double(GDisplayClusterRenderOverscanMaxValue) / 100);

	switch (InOverscanSettings.Unit)
	{
	case EDisplayClusterViewport_FrustumUnit::Percent:
	{
		InOutOverscanRuntimeSettings.bIsEnabled = true;
		InOutOverscanRuntimeSettings.OverscanPercent = InOverscanSettings.GetClamped(0, OverscanMaxValue);
		break;
	}

	case EDisplayClusterViewport_FrustumUnit::Pixels:
	{
		InOutOverscanRuntimeSettings.bIsEnabled = true;
		InOutOverscanRuntimeSettings.OverscanPercent = (InOverscanSettings / Size).GetClamped(0, OverscanMaxValue);
		break;
	}

	default:
		break;
	}

	// Update RTT size for overscan
	if (InOutOverscanRuntimeSettings.bIsEnabled)
	{
		// Store extra pixels
		InOutOverscanRuntimeSettings.ExtraPixels.AssignMargins(InOverscanSettings.ExtraPixels);
		InOutOverscanRuntimeSettings.BaseExtraPixels.AssignMargins(InOverscanSettings.ExtraPixels);

		// Calc pixels from percent
		const FIntMarginSet OverscanPixels = (InOutOverscanRuntimeSettings.OverscanPercent * Size).GetRoundToInt();

		// Sets each margin to at least the value in the ExtraPixels.
		const FIntMarginSet ExpandedOverscanPixels = OverscanPixels.GetMaxPerSideIfDefined(InOverscanSettings.ExtraPixels);

		// Update values
		InOutOverscanRuntimeSettings.OverscanPixels.AssignMargins(ExpandedOverscanPixels);
		InOutOverscanRuntimeSettings.BaseOverscanPixels.AssignMargins(ExpandedOverscanPixels);

		// Quantize the overscan percentage to exactly fit the number of pixels.
		// This will avoid a mismatch between the overscanned frustum calculated in UpdateProjectionAngles and the pixel crop in GetFinalContextRect.
		InOutOverscanRuntimeSettings.OverscanPercent = FMarginSet(InOutOverscanRuntimeSettings.OverscanPixels) / Size;

		const FIntPoint OverscanSize = Size + InOutOverscanRuntimeSettings.OverscanPixels.Size();
		InOutOverscanRuntimeSettings.bOversize = InOverscanSettings.bOversize;

		// Check if new RTT size is supported
		if (InOutOverscanRuntimeSettings.bOversize)
		{
			const FIntPoint ValidOverscanSize = FDisplayClusterViewportHelpers::GetValidViewportRect(FIntRect(FIntPoint(0, 0), OverscanSize), InViewportId, TEXT("Overscan")).Size();
			if (OverscanSize != ValidOverscanSize)
			{
				// can't use overscan with extra size, disable oversize
				InOutOverscanRuntimeSettings.bOversize = false;
			}
		}

		// Increase the RTT size if possible
		if (InOutOverscanRuntimeSettings.bOversize)
		{
			InOutRenderTargetRect.Max = OverscanSize;

			return;
		}

		// Configure overcan rendering within the existing RTT size.

		// 1. Update value of overscan pixels
		const FMarginSet NewOverscanPixelsPercent = FMarginSet(InOutOverscanRuntimeSettings.OverscanPixels) / OverscanSize;
		InOutOverscanRuntimeSettings.OverscanPixels.AssignMargins((NewOverscanPixelsPercent * Size).GetRoundToInt());

		// 2. Update value of extra pixels
		const FMarginSet NewExtraPixelsPercent = FMarginSet(InOutOverscanRuntimeSettings.ExtraPixels) / OverscanSize;
		InOutOverscanRuntimeSettings.ExtraPixels.AssignMargins((NewExtraPixelsPercent * Size).GetRoundToInt());

		// 3. Quantize the overscan percentage to exactly fit the number of pixels.
		const FIntPoint ScaledSize = Size - InOutOverscanRuntimeSettings.OverscanPixels.Size();
		InOutOverscanRuntimeSettings.OverscanPercent = FMarginSet(InOutOverscanRuntimeSettings.OverscanPixels) / ScaledSize;
	}
}
