// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/Build.h"
#include "HAL/Platform.h"

#if PLATFORM_WINDOWS && !UE_SERVER

#include "Windows/WindowsHWrapper.h"
#include "Windows/AllowWindowsPlatformTypes.h"

THIRD_PARTY_INCLUDES_START

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <wincodec.h>
#include "Microsoft/COMPointer.h"

THIRD_PARTY_INCLUDES_END

#include "Windows/HideWindowsPlatformTypes.h"

#include "IMediaWriter.h"
#include "IMediaRWFactory.h"

class FWindowsImageWriterFactory final : public IImageWriterFactory
{
public:

	virtual TUniquePtr<IImageWriter> CreateImageWriter() override;
};

class FWindowsImageWriter final : public IImageWriter
{
public:

	FWindowsImageWriter();
	virtual ~FWindowsImageWriter() override;

	virtual TOptional<FText> Open(const FString& InDirectory, const FString& InFileName, const FString& InFormat) override;
	virtual TOptional<FText> Close() override;

	virtual TOptional<FText> Append(UE::CaptureManager::FMediaTextureSample* InSample) override;

private:

	GUID GetEncoderGuidBasedOnFormat(const FString& InFormat);

	// Scaling from 16-235 range to 0-255 range
	TArray<uint8> ConvertYUVToMono(const UE::CaptureManager::FMediaTextureSample* InSample, bool InScaleRange = true); // Any YUV to Mono
	TArray<uint8> ConvertYUY2ToMono(const UE::CaptureManager::FMediaTextureSample* InSample, bool InScaleRange = true);
	TArray<uint8> ConvertI420ToBGRA(const UE::CaptureManager::FMediaTextureSample* InSample);
	TArray<uint8> ConvertNV12ToBGRA(const UE::CaptureManager::FMediaTextureSample* InSample);
	TArray<uint8> ConvertYUY2ToBGRA(const UE::CaptureManager::FMediaTextureSample* InSample);
	FString CreateFrameFileName();

	TComPtr<IWICImagingFactory> WindowsImagingFactory;

	FString Directory;
	FString FileName;
	FString Format;

	uint32 FrameNumber = 0;
};

#endif // PLATFORM_WINDOWS && !UE_SERVER