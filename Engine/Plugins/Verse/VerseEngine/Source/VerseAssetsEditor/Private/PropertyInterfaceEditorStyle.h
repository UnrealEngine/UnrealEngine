// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Styling/SlateStyle.h"

/**
 * 
 */
class FPropertyInterfaceEditorStyle : public FSlateStyleSet
{

public:
	FPropertyInterfaceEditorStyle();
	virtual ~FPropertyInterfaceEditorStyle() override;
	static FPropertyInterfaceEditorStyle& Get()
	{
		static FPropertyInterfaceEditorStyle StyleSet;
		return StyleSet;
	}

private:
	void InitClassIcon();
};
