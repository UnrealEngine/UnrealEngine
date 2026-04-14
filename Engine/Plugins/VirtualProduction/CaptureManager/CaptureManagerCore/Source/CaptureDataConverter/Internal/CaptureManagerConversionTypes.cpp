// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureManagerConversionTypes.h"

namespace UE::CaptureManager
{

EMediaTexturePixelFormat ToMediaPixelFormat(ECaptureManagerPixelFormat InPixelFormat)
{
	switch (InPixelFormat)
	{
		case ECaptureManagerPixelFormat::U8_RGB:   return EMediaTexturePixelFormat::U8_RGB;
		case ECaptureManagerPixelFormat::U8_BGR:   return EMediaTexturePixelFormat::U8_BGR;
		case ECaptureManagerPixelFormat::U8_RGBA:  return EMediaTexturePixelFormat::U8_RGBA;
		case ECaptureManagerPixelFormat::U8_BGRA:  return EMediaTexturePixelFormat::U8_BGRA;
		case ECaptureManagerPixelFormat::U8_I444:  return EMediaTexturePixelFormat::U8_I444;
		case ECaptureManagerPixelFormat::U8_I420:  return EMediaTexturePixelFormat::U8_I420;
		case ECaptureManagerPixelFormat::U8_NV12:  return EMediaTexturePixelFormat::U8_NV12;
		case ECaptureManagerPixelFormat::U8_Mono:  return EMediaTexturePixelFormat::U8_Mono;
		case ECaptureManagerPixelFormat::U16_Mono: return EMediaTexturePixelFormat::U16_Mono;
		case ECaptureManagerPixelFormat::F_Mono:   return EMediaTexturePixelFormat::F_Mono;
		case ECaptureManagerPixelFormat::Undefined:
		default:
			check(false);
			return EMediaTexturePixelFormat::Undefined;
	}
}

EMediaOrientation ToMediaOrientation(ECaptureManagerRotation InRotation)
{
	switch (InRotation)
	{
		case ECaptureManagerRotation::CW_90:  return EMediaOrientation::CW90;
		case ECaptureManagerRotation::CW_180: return EMediaOrientation::CW180;
		case ECaptureManagerRotation::CW_270: return EMediaOrientation::CW270;
		case ECaptureManagerRotation::None:
		default:
			return EMediaOrientation::Original;
	}
}

} // namespace UE::CaptureManager
