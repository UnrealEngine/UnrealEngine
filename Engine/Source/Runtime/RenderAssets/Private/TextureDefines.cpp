// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Engine/TextureDefines.h"
#include "ImageCoreUtils.h"
#include "PixelFormat.h"

// ImageCore cannot see TextureDefines.h and keeps its own copy of the ETextureSourceFormat values.
namespace ImageCoreTSF = FImageCoreUtils::Private::TextureSourceFormat;
static_assert(ImageCoreTSF::Invalid == TSF_Invalid);
static_assert(ImageCoreTSF::G8 == TSF_G8);
static_assert(ImageCoreTSF::BGRA8 == TSF_BGRA8);
static_assert(ImageCoreTSF::BGRE8 == TSF_BGRE8);
static_assert(ImageCoreTSF::RGBA16 == TSF_RGBA16);
static_assert(ImageCoreTSF::RGBA16F == TSF_RGBA16F);
static_assert(ImageCoreTSF::RGBA8_DEPRECATED == TSF_RGBA8_DEPRECATED);
static_assert(ImageCoreTSF::RGBE8_DEPRECATED == TSF_RGBE8_DEPRECATED);
static_assert(ImageCoreTSF::G16 == TSF_G16);
static_assert(ImageCoreTSF::RGBA32F == TSF_RGBA32F);
static_assert(ImageCoreTSF::R16F == TSF_R16F);
static_assert(ImageCoreTSF::R32F == TSF_R32F);
static_assert(TSF_MAX == 12, "Add new ETextureSourceFormat values to FImageCoreUtils::Private::TextureSourceFormat");

//
//	Texture source format information.
//

FTextureSourceFormatInfo::FTextureSourceFormatInfo(ETextureSourceFormat InTextureSourceFormat, EPixelFormat InPixelFormat, const TCHAR* InName, int32 InNumComponents, int32 InBytesPerPixel)
	: TextureSourceFormat(InTextureSourceFormat)
	, PixelFormat(InPixelFormat)
	, Name(InName)
	, NumComponents(InNumComponents)
	, BytesPerPixel(InBytesPerPixel)
{}

FTextureSourceFormatInfo GTextureSourceFormats[TSF_MAX] =
{
	//						TextureSourceFormat		PixelFormat							Name						NumComponents	BytesPerPixel
	FTextureSourceFormatInfo(TSF_Invalid,			EPixelFormat::PF_Unknown,			TEXT("Invalid"),			0,				0),
	FTextureSourceFormatInfo(TSF_G8,				EPixelFormat::PF_G8,				TEXT("G8"),					1,				1),
	FTextureSourceFormatInfo(TSF_BGRA8,				EPixelFormat::PF_B8G8R8A8,			TEXT("BGRA8"),				4,				4),
	FTextureSourceFormatInfo(TSF_BGRE8,				EPixelFormat::PF_B8G8R8A8,			TEXT("BGRE8"),				4,				4),
	FTextureSourceFormatInfo(TSF_RGBA16,			EPixelFormat::PF_R16G16B16A16_UINT,	TEXT("RGBA16"),				4,				8),
	FTextureSourceFormatInfo(TSF_RGBA16F,			EPixelFormat::PF_A16B16G16R16,		TEXT("RGBA16F"),			4,				8),
	FTextureSourceFormatInfo(TSF_RGBA8_DEPRECATED,	EPixelFormat::PF_B8G8R8A8,			TEXT("RGBA8_DEPRECATED"),	4,				4),
	FTextureSourceFormatInfo(TSF_RGBE8_DEPRECATED,	EPixelFormat::PF_B8G8R8A8,			TEXT("RGBE8_DEPRECATED"),	4,				4),
	FTextureSourceFormatInfo(TSF_G16,				EPixelFormat::PF_G16,				TEXT("G16"),				1,				2),
	FTextureSourceFormatInfo(TSF_RGBA32F,			EPixelFormat::PF_A32B32G32R32F,		TEXT("RGBA32F"),			4,				16),
	FTextureSourceFormatInfo(TSF_R16F,				EPixelFormat::PF_R16F,				TEXT("R16F"),				1,				2),
	FTextureSourceFormatInfo(TSF_R32F,				EPixelFormat::PF_R32_FLOAT,			TEXT("R32F"),				1,				4),
};
