// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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