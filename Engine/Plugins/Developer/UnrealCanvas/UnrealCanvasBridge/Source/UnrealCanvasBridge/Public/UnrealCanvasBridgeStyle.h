// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Styling/SlateStyle.h"

/**
 * Slate style set for UnrealCanvasBridge editor icons.
 */
class FUnrealCanvasBridgeStyle final : public FSlateStyleSet
{
public:
	FUnrealCanvasBridgeStyle();
	virtual ~FUnrealCanvasBridgeStyle() override;

	static FUnrealCanvasBridgeStyle& Get();
};
