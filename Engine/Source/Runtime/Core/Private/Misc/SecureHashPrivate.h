// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

namespace UE::Core::Private
{
	/** Computes the SHA-256 digest of a buffer, using CPU SHA instructions when they are available. */
	void HashBufferSHA256(const void* Data, uint64 DataSize, uint8 OutHash[32]);
}
