// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Styling/SlateStyle.h"

namespace UE::Doodle
{

class FEditorStyle : public FSlateStyleSet
{
public:
	static FEditorStyle& Get();
	static void TearDown();

	FEditorStyle();

	void SetToolboxStyles();
};

} // UE::Doodle
