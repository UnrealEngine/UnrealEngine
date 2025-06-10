// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IElectraDecoderResourceDelegate.h"

#include "HAL/Platform.h"

#if PLATFORM_LINUX || PLATFORM_UNIX

#include "Renderer/RendererBase.h"

class IElectraDecoderVideoOutput;

namespace Electra
{

class FElectraDecoderResourceManagerLinux : public IElectraDecoderResourceDelegateLinux
{
public:
	static TSharedPtr<IElectraDecoderResourceDelegate, ESPMode::ThreadSafe> GetDelegate();

	static bool SetupRenderBufferFromDecoderOutput(FString& OutErrorMessage, IMediaRenderer::IBuffer* InOutBufferToSetup, TSharedPtr<FParamDict, ESPMode::ThreadSafe> InOutBufferPropertes, TSharedPtr<IElectraDecoderVideoOutput, ESPMode::ThreadSafe> InDecoderOutput, IDecoderPlatformResource* InPlatformSpecificResource);

	virtual ~FElectraDecoderResourceManagerLinux() = default;
};

using FPlatformElectraDecoderResourceManager = FElectraDecoderResourceManagerLinux;

} // namespace Electra

#endif
