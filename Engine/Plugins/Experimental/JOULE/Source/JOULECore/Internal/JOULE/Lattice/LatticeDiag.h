// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#include <map>
#include <string>

namespace JOULE
{
	/** " d3:75(9 empty) d4:455(64 empty)" style histogram of leaves per depth */
	std::string FormatDepthHistogram(const std::map<int32, int32>& DepthHist, const std::map<int32, int32>& EmptyAtDepth);
}
