// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreTypes.h"
#include "Templates/SharedPointer.h"


class FElectraDecodersPlatformResourcesWindows
{
public:
	static ELECTRADECODERS_API bool GetD3DDeviceAndVersion(void** OutD3DDevice, int32* OutD3DVersion);

	class FAsyncConsecutiveTaskSync;
	static ELECTRADECODERS_API TSharedPtr<FAsyncConsecutiveTaskSync, ESPMode::ThreadSafe> CreateAsyncConsecutiveTaskSync();
	static ELECTRADECODERS_API bool RunCodeAsync(TFunction<void()>&& InCodeToRun, TSharedPtr<FAsyncConsecutiveTaskSync, ESPMode::ThreadSafe> InTaskSync);
};

using FElectraDecodersPlatformResources = FElectraDecodersPlatformResourcesWindows;
