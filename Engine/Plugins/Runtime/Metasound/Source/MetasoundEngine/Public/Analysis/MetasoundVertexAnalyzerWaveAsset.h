// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Analysis/MetasoundFrontendVertexAnalyzerForwardValue.h"
#include "MetasoundWave.h"

namespace Metasound::Engine
{
	// Names the macro below expands against, since it qualifies neither.
	using Frontend::FCreateAnalyzerParams;
	using Frontend::TVertexAnalyzerForwardValue;

	// Forwards a WaveAsset graph output to a watcher, so C++ can observe which wave a graph is playing.
	// FMetaSoundOutput carries it fine, but UMetasoundOutputBlueprintAccess only covers core types, so this
	// is only readable from a native WatchOutput delegate.
	METASOUND_DECLARE_FORWARD_VALUE_ANALYZER(FVertexAnalyzerForwardWaveAsset, "UE.Forward.WaveAsset", FWaveAsset)
} // namespace Metasound::Engine
