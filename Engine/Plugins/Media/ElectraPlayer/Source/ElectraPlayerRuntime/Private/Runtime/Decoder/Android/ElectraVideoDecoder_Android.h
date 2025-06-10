// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

#if PLATFORM_ANDROID

#include "PlayerCore.h"
#include "MediaVideoDecoderOutputAndroid.h"
#include "Renderer/RendererVideo.h"


namespace Electra
{

class FElectraPlayerVideoDecoderOutputAndroid : public FVideoDecoderOutputAndroid
{
public:
	FElectraPlayerVideoDecoderOutputAndroid() = default;
	~FElectraPlayerVideoDecoderOutputAndroid() = default;

	void Initialize(EOutputType InOutputType, TSharedPtr<FParamDict, ESPMode::ThreadSafe> InParamDict);

	void SetOwner(const TSharedPtr<IDecoderOutputOwner, ESPMode::ThreadSafe>& InOwningRenderer) override;

	void ShutdownPoolable() override;

	virtual EOutputType GetOutputType() const override;

private:
	// Decoder output type
	EOutputType OutputType = EOutputType::Unknown;

	// We hold a weak reference to the video renderer. During destruction the video renderer could be destroyed while samples are still out there..
	TWeakPtr<IDecoderOutputOwner, ESPMode::ThreadSafe> OwningRenderer;
};

}

#endif

