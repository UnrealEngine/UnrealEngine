// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "IElectraDecoderResourceDelegate.h"

#if PLATFORM_MAC || PLATFORM_IOS || PLATFORM_TVOS

#include "Renderer/RendererBase.h"

class IElectraDecoderVideoOutput;

namespace Electra
{

class FElectraDecoderResourceManagerApple : public IElectraDecoderResourceDelegateApple
{
public:
	static TSharedPtr<IElectraDecoderResourceDelegate, ESPMode::ThreadSafe> GetDelegate();

	static bool SetupRenderBufferFromDecoderOutput(FString& OutErrorMessage, IMediaRenderer::IBuffer* InOutBufferToSetup, TSharedPtr<FParamDict, ESPMode::ThreadSafe> InOutBufferPropertes, TSharedPtr<IElectraDecoderVideoOutput, ESPMode::ThreadSafe> InDecoderOutput, IDecoderPlatformResource* InPlatformSpecificResource);

	virtual ~FElectraDecoderResourceManagerApple() = default;
};

using FPlatformElectraDecoderResourceManager = FElectraDecoderResourceManagerApple;

} // namespace Electra

#endif
