// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Styling/SlateStyle.h"

namespace UE::Doodle
{

class FSequencerStyle : public FSlateStyleSet
{
public:
	static FSequencerStyle& Get();
	static void TearDown();

	FSequencerStyle();
};

} // UE::Doodle
