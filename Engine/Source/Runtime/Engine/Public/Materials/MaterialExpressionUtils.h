// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/**
 * MaterialExpressionUtils - Utility functions for the material translators
 */

#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"
#include "RHIShaderPlatform.h"

struct FMaterialExternalCodeDeclaration;
enum class ERuntimeVirtualTextureMaterialType : uint8;
class UFont;
class UTexture;
class ITargetPlatform;

// How a translator unpacks a runtime virtual texture sample into an output value.
enum class EVirtualTextureUnpackType
{
	None,
	BaseColorYCoCg,
	NormalBC3,
	NormalBC5,
	NormalBC3BC3,
	NormalBC5BC1,
	HeightR16,
	NormalBGR565,
	BaseColorSRGB,
	DisplacementR16,
};

struct FRuntimeVirtualTextureUnpackProperties
{
	bool bIsBaseColorValid : 1 = false;
	bool bIsSpecularValid : 1 = false;
	bool bIsRoughnessValid : 1 = false;
	bool bIsNormalValid : 1 = false;
	bool bIsWorldHeightValid : 1 = false;
	bool bIsMaskValid : 1 = false;
	bool bIsMask4Valid : 1 = false;
	bool bIsDisplacementValid : 1 = false;

	uint32 UnpackTarget = 0;
	uint32 UnpackMask = 0;
	EVirtualTextureUnpackType UnpackType = EVirtualTextureUnpackType::None;
	TArray<float, TInlineAllocator<4>> ConstantVector;
};

namespace MaterialExpressionUtils
{
	
/**
 * Returns the default sampler type for the specified texture.
 * @param Texture - The texture for which the default sampler type will be returned.
 * @returns the default sampler type for the specified texture.
 */
ENGINE_API EMaterialSamplerType GetSamplerTypeForTexture( const UTexture* Texture, bool ForceNoVT = false );

/**
 * Verify that the texture and sampler type. Generates a compiler warning if they do not.
 */
ENGINE_API bool VerifySamplerType(const FString& TexturePathName, EMaterialSamplerType CorrectSamplerType, bool bSRGB, EMaterialSamplerType SamplerType, FString& OutErrorMessage);

/**
 * Verify that the texture and sampler type. Generates a compiler warning if they do not.
 * @param Texture - The texture to verify. A nullptr texture is considered valid!
 * @param SamplerType - The sampler type to verify.
 * @param OutErrorMessage - If 'false' is returned, will contain a message describing the error
 */
ENGINE_API bool VerifySamplerType(EShaderPlatform ShaderPlatform, const ITargetPlatform* TargetPlatform, const UTexture* Texture, EMaterialSamplerType SamplerType, FString& OutErrorMessage);

/**
 * Returns the texture and sampler type of page Page of an offline cached Font (the default texture if the page has
 * none), or false and why it can't be sampled.
 */
ENGINE_API TTuple<bool, UTexture*, EMaterialSamplerType, FString> GetFontPageTexture(const UFont* Font, int32 Page, EShaderPlatform ShaderPlatform, const ITargetPlatform* TargetPlatform);

/**
 * Returns a hash of the texture state that affects the code generated for texture sample (texture type and derived sampler type).
 * Payload-only changes (source data, resolution, mips) do not affect it.
 */
ENGINE_API uint64 GetTextureCompileRelevantStateHash(const UTexture* Texture);

/**
 * Computes how output OutputIndex of a Runtime Virtual Texture Sample unpacks MaterialType content, or its default value
 * when bIsVirtualTextureValid is false. Returns false for an invalid output index.
 */
ENGINE_API bool GetRuntimeVirtualTextureUnpackProperties(ERuntimeVirtualTextureMaterialType MaterialType, int32 OutputIndex, bool bIsVirtualTextureValid, FRuntimeVirtualTextureUnpackProperties& OutProperties);

} // MaterialExpressionUtils
