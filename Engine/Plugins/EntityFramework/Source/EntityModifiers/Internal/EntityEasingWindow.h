// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SceneGraph.easing_window.gen.h"

namespace verse
{

struct easing_window
{
	EASING_WINDOW_BODY()

	TVerseFunction<double(double)> Easing{ EDefaultConstructVerseFunction::UnsafeDoNotUse };
	double Duration = 0.0;
	double Offset = 0.0;
};

}