// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Styling/SlateStyle.h"

class FLevelEditorStyle final : public FSlateStyleSet
{
public:
	FLevelEditorStyle();
	virtual ~FLevelEditorStyle() override;
	
	static FLevelEditorStyle& Get();
};
