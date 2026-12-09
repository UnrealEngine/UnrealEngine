// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
