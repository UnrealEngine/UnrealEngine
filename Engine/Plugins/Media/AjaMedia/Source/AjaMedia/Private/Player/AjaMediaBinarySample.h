// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MediaIOCoreBinarySampleBase.h"

#include "AjaMediaPrivate.h"

/*
 * Implements an AJA binary sample, whose buffer the card can fill in place.
 */

class FAjaMediaBinarySample : public FMediaIOCoreBinarySampleBase
{
public:

	/**
	 * Keep only the first InSize bytes of the buffer obtained from RequestBuffer, the part the card filled.
	 * The memory is kept for the next request.
	 */
	void SetFilledSize(uint32 InSize)
	{
		Buffer.SetNum(static_cast<int32>(FMath::Min(InSize, static_cast<uint32>(Buffer.Num()))), EAllowShrinking::No);
	}
};

/*
 * Implements a pool for AJA binary sample objects.
 */

class FAjaMediaBinarySamplePool : public TMediaObjectPool<FAjaMediaBinarySample> { };
