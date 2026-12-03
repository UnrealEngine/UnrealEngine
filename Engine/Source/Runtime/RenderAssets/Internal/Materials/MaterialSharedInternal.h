// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Misc/Build.h"
#include "ShaderParameterMetadata.h"

#ifndef ALLOW_SHADERMAP_DEBUG_DATA
#define ALLOW_SHADERMAP_DEBUG_DATA (!(UE_BUILD_SHIPPING || (UE_BUILD_TEST && !PLATFORM_DESKTOP)))
#endif

#if ALLOW_SHADERMAP_DEBUG_DATA
#include "HAL/CriticalSection.h"
#endif

enum class EMaterialTranslatorProfile : uint8;
class FMaterial;
class FMaterialShaderMapId;
class UObject;
class FCompactUniformExpressionSet;
class FCompactionMetaDataSegment;

namespace UE::MaterialInterface::Private
{
	/** Returns Profile when bOverridden, otherwise the project default from r.Material.Translator.DefaultProfile. */
	EMaterialTranslatorProfile ResolveTranslatorProfile(bool bOverridden, EMaterialTranslatorProfile Profile);

#if WITH_EDITOR
	/** Whether queued shader-map updates have finished accessing material interfaces during destruction. */
	bool AreShaderMapUpdatesComplete();
#endif
} // namespace UE::MaterialInterface::Private

// Returns true if the texture's pixel format is HDR/float, so it should stay full precision even when its sampler
// type is LDR-classified. Handles render targets (format from GetFormat()) and imported textures (via CompressionSettings)
bool IsHDRTexture(const UObject* TextureObject);

template<typename RegisteredType>
bool IsMissingLateType(const FMaterialShaderMapId& ShaderMapId, const RegisteredType* Type);

/**
 * Late shader registration (EnableLateShaderRegistration): when ShaderMapId lacks the late Type, queues the material to
 * recompile with a fresh id and returns true. A material without a UMaterialInterface cannot be recompiled from here and
 * goes without the type. Only ask for types the material caches. Defined for shader, pipeline and vertex factory types.
 */
template<typename RegisteredType>
bool QueueRecompileIfMissingLateType(const FMaterialShaderMapId& ShaderMapId, const FMaterial* Material, const RegisteredType* Type);

#if WITH_EDITOR
/** Returns true if the current thread is deserializing a material shader map on its DDC completion callback. */
bool IsDeserializingMaterialShaderMapOnCompletion();

/** Drops cached material shader map layouts, keeping them alive for existing shader maps. */
void RetireMaterialShaderMapLayouts();
int32 GetNumRetiredMaterialShaderMapLayouts();

/** Queues a material whose shader map predates a late type it is asked for; at most once per material per batch. Any thread. */
void QueueLateShaderMaterialRecompile(const FMaterial* Material);

/** Starts a new batch: materials may be queued once more. Call when late types arrive. */
void ResetLateShaderMaterialRecompiles();

/** Recompiles the special engine materials, which the renderer falls back to, and waits for them. Game thread. */
void RecompileSpecialEngineMaterialsForLateTypes();

/** Recompiles queued materials. Game thread, once per frame. Returns the number recompiled. */
int32 ProcessLateShaderMaterialRecompiles();

/**
 * Waits for the material shader maps being deserialized on the threads completing their DDC request, after which Get
 * deserializes them on the waiting thread until ResumeDeserializingMaterialShaderMapsOnCompletion. Game thread.
 */
void StopDeserializingMaterialShaderMapsOnCompletion();
void ResumeDeserializingMaterialShaderMapsOnCompletion();

#if ALLOW_SHADERMAP_DEBUG_DATA
/** RW lock held shared while DDC completion threads deserialize shader maps, exclusive when iterating AllMaterialShaderMaps. */
FRWLock& GetDeserializingMaterialShaderMapsLock();
#endif

/** Records that the bytes of SrcMember are copied to DestMember when a uniform buffer is compacted. */
void AddCopySegment(TArray<FCompactionMetaDataSegment>& CopySegments, const FShaderParametersMetadata::FMember& SrcMember, const FShaderParametersMetadata::FMember& DestMember, uint32 DestMemberSize);

/** Creates the struct of a compact uniform buffer and the segments copied to it. Null without CompactUniformExpressions. */
FShaderParametersMetadata* CreateCompactShaderParametersMetadata(
	FCompactUniformExpressionSet* CompactUniformExpressions,
	const TCHAR* UniformBufferLayoutInitializerName,
	const TCHAR* LayoutName,
	const TCHAR* StructTypeName,
	const TCHAR* ShaderVariableName,
	const TArray<FShaderParametersMetadata::FMember>& MembersVS,
	uint32 StructSize,
	TArray<FCompactionMetaDataSegment>& CopySegments);
#endif // WITH_EDITOR
