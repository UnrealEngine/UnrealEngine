// Copyright Epic Games, Inc. All Rights Reserved.

#include "ElectraVideoDecoder_Android.h"

#if PLATFORM_ANDROID

namespace Electra
{

void FElectraPlayerVideoDecoderOutputAndroid::Initialize(EOutputType InOutputType, TSharedPtr<FParamDict, ESPMode::ThreadSafe> InParamDict)
{
	FVideoDecoderOutputAndroid::Initialize(MoveTemp(InParamDict));
	OutputType = InOutputType;
}

void FElectraPlayerVideoDecoderOutputAndroid::SetOwner(const TSharedPtr<IDecoderOutputOwner, ESPMode::ThreadSafe>& InOwningRenderer)
{
	OwningRenderer = InOwningRenderer;
}

void FElectraPlayerVideoDecoderOutputAndroid::ShutdownPoolable()
{
	TSharedPtr<IDecoderOutputOwner, ESPMode::ThreadSafe> lockedVideoRenderer = OwningRenderer.Pin();
	if (lockedVideoRenderer.IsValid())
	{
		lockedVideoRenderer->SampleReleasedToPool(this);
	}
}

FElectraPlayerVideoDecoderOutputAndroid::EOutputType FElectraPlayerVideoDecoderOutputAndroid::GetOutputType() const
{
	return OutputType;
}


} // namespace Electra

// -----------------------------------------------------------------------------------------------------------------------------

FVideoDecoderOutput* FElectraPlayerPlatformVideoDecoderOutputFactory::Create()
{
	return new Electra::FElectraPlayerVideoDecoderOutputAndroid();
}

#endif
