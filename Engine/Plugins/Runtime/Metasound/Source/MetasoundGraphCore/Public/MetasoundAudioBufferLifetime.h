// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// METASOUNDGRAPHCORE_API expands to DLLIMPORT/DLLEXPORT, which live here.
#include "HAL/Platform.h"

namespace Metasound
{
	// au.AudioBuffer.UseTable. Off, an FAudioBuffer keeps its inline storage whatever table it is handed,
	// so a graph renders as it did before buffer lifetimes existed.
	//
	// Governs audio buffers only - a host may still need a table for a type that has no untabled form.
	// Read at construction and again on every Reset, so a pooled operator picks up a change when it is
	// revived. Not read per block.
	[[nodiscard]] METASOUNDGRAPHCORE_API bool ShouldAudioBuffersUseTable();
}
