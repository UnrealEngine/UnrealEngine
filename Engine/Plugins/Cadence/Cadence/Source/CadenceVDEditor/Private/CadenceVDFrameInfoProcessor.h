// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Trace/DataProcessors/ChaosVDDataProcessorBase.h"

/**
 * Reads each traced FCadenceVDFrameInfo and files it in its game-thread solver frame's custom data. A frame traces its info as it closes, before
 * the next frame start, so the solver's current frame is the one the info describes. Backwards compatible: the struct's Serialize is versioned.
 */
class FCadenceVDFrameInfoProcessor final : public FChaosVDDataProcessorBase
{
public:
	FCadenceVDFrameInfoProcessor();

	virtual bool ProcessRawData(const TArray<uint8>& InData) override;
};
