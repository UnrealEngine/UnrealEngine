// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Styling/SlateStyle.h"

/** Owns the system config card's brushes and text styles. */
class FEditorSysConfigAssistantStyle final : public FSlateStyleSet
{
public:
	static FEditorSysConfigAssistantStyle& Get()
	{
		static FEditorSysConfigAssistantStyle Instance;
		return Instance;
	}

	FEditorSysConfigAssistantStyle();
	virtual ~FEditorSysConfigAssistantStyle() override;
};
