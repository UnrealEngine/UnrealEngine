// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

namespace UE::Core::Private
{
	/** Computes the SHA-256 digest of a buffer, using CPU SHA instructions when they are available. */
	void HashBufferSHA256(const void* Data, uint64 DataSize, uint8 OutHash[32]);
}
