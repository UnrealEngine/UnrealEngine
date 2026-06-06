// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

#if PLATFORM_WINDOWS

#include "AudioEncoderFactory.h"

namespace AVEncoder
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	class FWmfAudioEncoderFactory : public FAudioEncoderFactory
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	{
	public:
		FWmfAudioEncoderFactory();
		UE_DEPRECATED_OVERRIDE(5.4, "AVEncoder has been deprecated. Please use the AVCodecs plugin family instead.")
		~FWmfAudioEncoderFactory() override;
		const TCHAR* GetName() const override;
		TArray<FString> GetSupportedCodecs() const override;
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		TUniquePtr<FAudioEncoder> CreateEncoder(const FString& Codec) override;
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	private:
	};
}

#endif //PLATFORM_WINDOWS

