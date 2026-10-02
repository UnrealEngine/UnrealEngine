// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

struct FFrameRate;
struct FTimecode;

namespace UE::NDIMedia
{
	/** Converts a timecode to an NDI timecode, which counts 100 ns intervals. */
	int64 ToNDITimecode(const FTimecode& InTimecode, const FFrameRate& InFrameRate);
}
