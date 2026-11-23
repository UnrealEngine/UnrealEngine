// Copyright Epic Games, Inc. All Rights Reserved.

#include "MainLoopTicker.h"

namespace UE::MainLoop
{

void FMainLoopTicker::Tick(double DeltaSeconds)
{
	ElapsedSeconds += DeltaSeconds > 0.0 ? DeltaSeconds : 0.0;
	++FrameCount;
}

void FMainLoopTicker::Reset()
{
	FrameCount = 0;
	ElapsedSeconds = 0.0;
}

uint64 FMainLoopTicker::GetFrameCount() const
{
	return FrameCount;
}

double FMainLoopTicker::GetElapsedSeconds() const
{
	return ElapsedSeconds;
}

double FMainLoopTicker::GetAverageFrameSeconds() const
{
	return FrameCount > 0 ? ElapsedSeconds / static_cast<double>(FrameCount) : 0.0;
}

} // namespace UE::MainLoop
