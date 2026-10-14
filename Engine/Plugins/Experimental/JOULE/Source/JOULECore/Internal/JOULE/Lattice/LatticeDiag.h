// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

#include <map>
#include <string>

namespace JOULE
{
	/** " d3:75(9 empty) d4:455(64 empty)" style histogram of leaves per depth */
	std::string FormatDepthHistogram(const std::map<int32, int32>& DepthHist, const std::map<int32, int32>& EmptyAtDepth);
}
