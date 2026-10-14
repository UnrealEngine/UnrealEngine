// Copyright Epic Games, Inc. All Rights Reserved.

#include "JOULECore/Internal/JOULE/Lattice/LatticeDiag.h"
#include "HAL/Platform.h"

#include <map>
#include <string>

std::string JOULE::FormatDepthHistogram(const std::map<int32, int32>& DepthHist, const std::map<int32, int32>& EmptyAtDepth)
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
