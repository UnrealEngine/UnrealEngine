// Copyright Epic Games, Inc. All Rights Reserved.

#include "EngineLoopTicker.h"

namespace UE::EngineLoop
{

void FEngineLoopTicker::Tick(double DeltaSeconds)
{
	ElapsedSeconds += DeltaSeconds > 0.0 ? DeltaSeconds : 0.0;
	++FrameCount;
}

void FEngineLoopTicker::Reset()
{
	FrameCount = 0;
	ElapsedSeconds = 0.0;
}

uint64 FEngineLoopTicker::GetFrameCount() const
{
	return FrameCount;
}

double FEngineLoopTicker::GetElapsedSeconds() const
{
	return ElapsedSeconds;
}

double FEngineLoopTicker::GetAverageFrameSeconds() const
{
	return FrameCount > 0 ? ElapsedSeconds / static_cast<double>(FrameCount) : 0.0;
}

} // namespace UE::EngineLoop
