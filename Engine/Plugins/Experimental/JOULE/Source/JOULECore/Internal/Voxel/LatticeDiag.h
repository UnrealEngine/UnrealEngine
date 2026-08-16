// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/Core/JOULE.h"
#include "JOULECore/Internal/Voxel/LatticeCore.h"
#include "HAL/Platform.h"

#include <map>
#include <string>
#include <vector>

namespace JOULE
{
	static std::string FormatDepthHistogram(const std::map<int32, int32>& DepthHist,
	                                        const std::map<int32, int32>& EmptyAtDepth)
	{
		std::string Hist;
		for (const auto& [LeafDepth, LeafCount] : DepthHist)
		{
			Hist += " d" + std::to_string(LeafDepth) + ":" + std::to_string(LeafCount);
			const auto Empty = EmptyAtDepth.find(LeafDepth);
			if (Empty != EmptyAtDepth.end())
			{
				Hist += "(" + std::to_string(Empty->second) + " empty)";
			}
		}

		return Hist;
	}
}
