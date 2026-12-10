// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Misc/Build.h"
#include "Misc/StringBuilder.h"
#include "Shader/ShaderTypes.h"
#include "ShaderParameterMetadata.h"

#ifndef ALLOW_SHADERMAP_DEBUG_DATA
#define ALLOW_SHADERMAP_DEBUG_DATA (!(UE_BUILD_SHIPPING || (UE_BUILD_TEST && !PLATFORM_DESKTOP)))
#endif

#if ALLOW_SHADERMAP_DEBUG_DATA
#include "HAL/CriticalSection.h"
#endif

#define UE_API RENDERASSETS_API

enum class EMaterialTranslatorProfile : uint8;
class FMaterial;
class FMaterialShaderMapId;
class UTexture;
class FCompactUniformExpressionSet;
class FCompactionMetaDataSegment;

namespace UE::MaterialInterface::Private
{
	/** Returns Profile when bOverridden, otherwise the project default from r.Material.Translator.DefaultProfile. */
	UE_API EMaterialTranslatorProfile ResolveTranslatorProfile(bool bOverridden, EMaterialTranslatorProfile Profile);

#if WITH_EDITOR
	/** Whether queued shader-map updates have finished accessing material interfaces during destruction. */
	UE_API bool AreShaderMapUpdatesComplete();
#endif
} // namespace UE::MaterialInterface::Private

// Returns true if the texture's pixel format is HDR/float, so it should stay full precision even when its sampler
// type is LDR-classified. Handles render targets (format from GetFormat()) and imported textures (via CompressionSettings)
UE_API bool IsHDRTexture(const UTexture* Texture);

template<typename RegisteredType>
UE_API bool IsMissingLateType(const FMaterialShaderMapId& ShaderMapId, const RegisteredType* Type);

/**
 * Late shader registration (EnableLateShaderRegistration): when ShaderMapId lacks the late Type, queues the material to
 * recompile with a fresh id and returns true. A material without a UMaterialInterface cannot be recompiled from here and
 * goes without the type. Only ask for types the material caches. Defined for shader, pipeline and vertex factory types.
 */
template<typename RegisteredType>
UE_API bool QueueRecompileIfMissingLateType(const FMaterialShaderMapId& ShaderMapId, const FMaterial* Material, const RegisteredType* Type);

/** Formats HLSL code accessing a material uniform value stored in the preshader buffer. */
UE_API void WriteMaterialUniformAccess(UE::Shader::EValueComponentType ComponentType, uint32 NumComponents, uint32 UniformOffset, const TCHAR* MaterialNamePrefix, FStringBuilderBase& OutResult);

// Returns true if a material failing to translate should be logged as an Error rather than a Warning (r.MaterialLogErrorOnFailure).
UE_API bool ShouldMaterialLogErrorOnFailure();

// Returns true if a material instance failing to translate should be logged as an Error rather than a Warning (r.MaterialInstanceLogErrorOnFailure).
UE_API bool ShouldMaterialInstanceLogErrorOnFailure();

#if WITH_EDITOR
/** Drops cached material shader map layouts, keeping them alive for existing shader maps. */
UE_API void RetireMaterialShaderMapLayouts();
UE_API int32 GetNumRetiredMaterialShaderMapLayouts();

/** Records that the bytes of SrcMember are copied to DestMember when a uniform buffer is compacted. */
UE_API void AddCopySegment(TArray<FCompactionMetaDataSegment>& CopySegments, const FShaderParametersMetadata::FMember& SrcMember, const FShaderParametersMetadata::FMember& DestMember, uint32 DestMemberSize);

/** Creates the struct of a compact uniform buffer and the segments copied to it. Null without CompactUniformExpressions. */
UE_API FShaderParametersMetadata* CreateCompactShaderParametersMetadata(
	FCompactUniformExpressionSet* CompactUniformExpressions,
	const TCHAR* UniformBufferLayoutInitializerName,
	const TCHAR* LayoutName,
	const TCHAR* StructTypeName,
	const TCHAR* ShaderVariableName,
	const TArray<FShaderParametersMetadata::FMember>& MembersVS,
	uint32 StructSize,
	TArray<FCompactionMetaDataSegment>& CopySegments);
#endif // WITH_EDITOR

#undef UE_API
