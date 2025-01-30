// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <cstddef>

namespace AutoRTFMTestUtils
{
	
// A helper type that acts like an int, but also tracks number of ctors, dtors
// and whether its used after move.
struct FObjectLifetimeHelper
{
	FObjectLifetimeHelper();
	~FObjectLifetimeHelper();
	FObjectLifetimeHelper(int Value);
	FObjectLifetimeHelper(const FObjectLifetimeHelper& Other);
	FObjectLifetimeHelper(FObjectLifetimeHelper&& Other);
	FObjectLifetimeHelper& operator = (const FObjectLifetimeHelper& Other);
	FObjectLifetimeHelper& operator = (FObjectLifetimeHelper&& Other);
	bool operator == (FObjectLifetimeHelper Other) const;

	int Value = 0;
	bool bIsValid = true;
	static size_t ConstructorCalls;
	static size_t DestructorCalls;
};

}  // namespace AutoRTFMTestUtils
