// Copyright Epic Games, Inc. All Rights Reserved.

#include "IElectraPlayerDecoderResourceManager.h"
#include "Decoder/ElectraDecoderResourceManager.h"
#include "Renderer/RendererVideo.h"


TSharedPtr<IElectraDecoderResourceDelegate, ESPMode::ThreadSafe> FElectraPlayerDecoderResourceManager::GetDelegate()
{
	return Electra::FPlatformElectraDecoderResourceManager::GetDelegate();
}

bool FElectraPlayerDecoderResourceManager::SetupRenderBufferFromDecoderOutput(FString& OutErrorMessage, Electra::IMediaRenderer::IBuffer* InOutBufferToSetup, TSharedPtr<Electra::FParamDict, ESPMode::ThreadSafe> InOutBufferPropertes, TSharedPtr<IElectraDecoderVideoOutput, ESPMode::ThreadSafe> InDecoderOutput, IElectraDecoderResourceDelegateBase::IDecoderPlatformResource* InPlatformSpecificResource)
{
	return Electra::FPlatformElectraDecoderResourceManager::SetupRenderBufferFromDecoderOutput(OutErrorMessage, InOutBufferToSetup, InOutBufferPropertes, InDecoderOutput, InPlatformSpecificResource);
}

FVideoDecoderOutput* FElectraPlayerDecoderResourceManager::FVideo::Create()
{
	return FElectraPlayerPlatformVideoDecoderOutputFactory::Create();
}
