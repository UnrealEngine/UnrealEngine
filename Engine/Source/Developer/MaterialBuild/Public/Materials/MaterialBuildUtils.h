// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Engine/TextureDefines.h"

#define UE_API MATERIALBUILD_API

class UTexture;

namespace UE::MaterialBuild
{

/** Returns the current LWC truncation mode (r.MaterialEditor.LWCTruncateMode). */
UE_API int32 GetLWCTruncateMode();

/** Determines the texture addressing mode for a texture based on its sampler source (UDIMs force wrap). */
UE_API void GetTextureAddressForSamplerSource(const UTexture* InTexture, ESamplerSourceMode InSamplerSource, TextureAddress& OutStaticAddressX, TextureAddress& OutStaticAddressY, TextureAddress& OutStaticAddressZ);

} // namespace UE::MaterialBuild

#undef UE_API
