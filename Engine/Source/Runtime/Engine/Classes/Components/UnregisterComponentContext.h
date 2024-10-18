// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class UWorld;

class FUnregisterComponentContext
{
public:
	FUnregisterComponentContext(UWorld* InWorld)
		: World(InWorld)
		, IncrementalRemoveTimeLimitMs(0)
	{}

	FUnregisterComponentContext& SetIncrementalRemoveTimeLimitMs(double Value)
	{
		IncrementalRemoveTimeLimitMs = Value;
		return *this;
	}
	
	double GetIncrementalRemoveTimeLimitMs() const
	{
		return IncrementalRemoveTimeLimitMs;
	}

private:
	UWorld* World;
	double	IncrementalRemoveTimeLimitMs;
};
