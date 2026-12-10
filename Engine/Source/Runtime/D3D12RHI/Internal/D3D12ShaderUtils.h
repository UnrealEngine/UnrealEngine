// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "D3D12ThirdParty.h"
#include "RHI.h"
#include "RHIShaderBindingLayout.h"

/**
 * Build a serialized root signature for a compute shader from its UE shader blob.
 * Uses the same root signature construction logic as RHICreateComputeShader.
 *
 * @param ShaderCode            Full UE shader blob (SRT + native bytecode + optional data)
 * @param ResourceBindingTier   Resource binding tier to use for the root signature layout
 * @param OutRootSigBlob        Receives the serialized root signature blob
 * @param OutNativeBytecodeOffset  Receives the offset to native DXBC/DXIL bytecode within ShaderCode
 * @return true on success
 */
D3D12RHI_API bool BuildComputeShaderRootSignature(
	const TConstArrayView<uint8>& ShaderCode,
	D3D12_RESOURCE_BINDING_TIER ResourceBindingTier,
	TRefCountPtr<ID3DBlob>& OutRootSigBlob,
	int32& OutNativeBytecodeOffset);

/** Graphics root signature strategy. Values match r.D3D12.StaticRootSignatureMode. */
enum class ED3D12StaticRootSignatureMode : uint8
{
	/** Per-PSO root signature quantized from the shader resource counts. */
	Dynamic					= 0,
	/** Shared static root signature with static samplers. */
	Static					= 1,
	/** Static plus per-stage root CBVs (b0-b5 as root descriptors). */
	StaticRootCBVPerStage	= 2,
};

/**
 * Flags of the Win64 static root signatures for a static mode. Dynamic returns None.
 * Shared by the runtime adapter and offline tools so both build identical root signatures.
 */
D3D12RHI_API EShaderBindingLayoutFlags GetStaticRootSignatureFlagsForMode(ED3D12StaticRootSignatureMode Mode);

/**
 * Build a serialized root signature for a graphics PSO or partial program.
 *
 * @param ShaderBlobs           Fixed array of full UE shader blobs indexed by EShaderFrequency
 * @param ResourceBindingTier   Resource binding tier to use for the root signature layout (unused by static modes)
 * @param bHasInputLayout       Whether the PSO has a vertex input layout (static modes always allow one)
 * @param StaticRootSignatureMode  Dynamic builds the per-PSO root signature; static modes build the runtime
 *                              static graphics root signature (non-bindless), with root constants when any
 *                              given stage uses them
 * @param OutRootSigBlob        Receives the serialized root signature blob
 * @return true on success
 */
D3D12RHI_API bool BuildGraphicsShaderRootSignature(
	const TArray<uint8> ShaderBlobs[SF_NumGraphicsFrequencies],
	D3D12_RESOURCE_BINDING_TIER ResourceBindingTier,
	bool bHasInputLayout,
	ED3D12StaticRootSignatureMode StaticRootSignatureMode,
	TRefCountPtr<ID3DBlob>& OutRootSigBlob
	);

/**
 * Name hash of a partial program and its renamed DXIL export: the first 64 bits of the DXBC container
 * checksum. The names are part of the state-object description the PSDB lookup matches, so runtime
 * collections and offline ASD compiles must derive them the same way.
 *
 * @return The name hash, or 0 if the bytecode is too small to hold a DXBC checksum
 */
inline uint64 GetPartialProgramNameHash(const void* Bytecode, SIZE_T BytecodeSize)
{
	constexpr SIZE_T ChecksumOffset = 4;
	if (Bytecode == nullptr || BytecodeSize < ChecksumOffset + sizeof(uint64))
	{
		return 0;
	}

	uint64 NameHash = 0;
	FMemory::Memcpy(&NameHash, static_cast<const uint8*>(Bytecode) + ChecksumOffset, sizeof(NameHash));
	return NameHash;
}

/**
 * Whether mesh shaders get partial programs, both as runtime collections and as offline ASD entries.
 */
#ifndef D3D12_PARTIAL_PROGRAMS_SUPPORT_MESH_SHADERS
	#define D3D12_PARTIAL_PROGRAMS_SUPPORT_MESH_SHADERS 0
#endif

/**
 * Partial program variants. Each partial program is built for a variant: a subset of the shader's
 * EShaderPipelineUsageFlags that changes code generation. None is the default program; every other
 * variant is a separate program. Runtime collections and offline ASD compiles enumerate and build the
 * variants with these helpers so both produce the same programs.
 */

/** Pipeline usage flags that select a partial program variant for a shader frequency. */
inline EShaderPipelineUsageFlags GetPartialProgramVariantFlags(EShaderFrequency Frequency)
{
	// Every supported flag currently changes partial program code generation.
	return GetSupportedShaderPipelineUsageFlags(Frequency);
}

/** Whether Variant is a valid partial program variant for Frequency. */
inline bool IsValidPartialProgramVariant(EShaderFrequency Frequency, EShaderPipelineUsageFlags Variant)
{
	return !EnumHasAnyFlags(Variant, ~GetPartialProgramVariantFlags(Frequency));
}

/**
 * Calls Visitor(EShaderPipelineUsageFlags Variant) for the default variant (None) and for every non-empty
 * subset of the variant flags in PipelineUsage.
 */
template <typename VisitorType>
inline void ForEachPartialProgramVariant(EShaderFrequency Frequency, EShaderPipelineUsageFlags PipelineUsage, VisitorType&& Visitor)
{
	const uint8 VariantMask = static_cast<uint8>(PipelineUsage & GetPartialProgramVariantFlags(Frequency));
	Visitor(EShaderPipelineUsageFlags::None);
	for (uint8 Subset = VariantMask; Subset != 0; Subset = static_cast<uint8>((Subset - 1) & VariantMask))
	{
		Visitor(static_cast<EShaderPipelineUsageFlags>(Subset));
	}
}

/** Pre-rasterization partial program variant a PSO links. */
inline EShaderPipelineUsageFlags GetPreRasterPartialProgramVariant(bool bHasPixelShader)
{
	return bHasPixelShader ? EShaderPipelineUsageFlags::None : EShaderPipelineUsageFlags::SupportsNullPixelShader;
}

/**
 * Applies the code-generation fields of a pre-rasterization variant.
 * FieldsType is D3D12_PRERASTERIZATION_SHADERS_PARTIAL_PROGRAM_FIELDS_DESC; a template so this header does not
 * require an SDK with partial programs.
 */
template <typename FieldsType>
inline void ApplyPreRasterPartialProgramVariant(FieldsType& Fields, EShaderPipelineUsageFlags Variant)
{
	Fields.ExcludePS = EnumHasAnyFlags(Variant, EShaderPipelineUsageFlags::SupportsNullPixelShader);
}

/** Inverse of ApplyPreRasterPartialProgramVariant. */
template <typename FieldsType>
inline EShaderPipelineUsageFlags GetPartialProgramVariantFromPreRasterFields(const FieldsType& Fields)
{
	return Fields.ExcludePS ? EShaderPipelineUsageFlags::SupportsNullPixelShader : EShaderPipelineUsageFlags::None;
}

/** Name tag of a single variant flag, used in partial program names and diagnostics. */
inline const TCHAR* GetPartialProgramVariantFlagTag(EShaderPipelineUsageFlags Flag)
{
	switch (Flag)
	{
	case EShaderPipelineUsageFlags::SupportsNullPixelShader:
		return TEXT("ExcludePS");
	default:
		checkNoEntry();
		return TEXT("");
	}
}

/** Sum of the lengths of all GetPartialProgramVariantFlagTag tags; bounds the tag of any variant. */
inline constexpr uint32 PartialProgramVariantTagMaxLength = 9;

/** Calls Visitor(const TCHAR* FlagTag) for each flag in Variant, lowest bit first. */
template <typename VisitorType>
inline void ForEachPartialProgramVariantFlagTag(EShaderPipelineUsageFlags Variant, VisitorType&& Visitor)
{
	for (uint8 Bits = static_cast<uint8>(Variant); Bits != 0; Bits = static_cast<uint8>(Bits & (Bits - 1)))
	{
		const uint8 LowestBit = static_cast<uint8>(Bits & (0u - Bits));
		Visitor(GetPartialProgramVariantFlagTag(static_cast<EShaderPipelineUsageFlags>(LowestBit)));
	}
}

/** Concatenated tags of the flags in Variant; empty for the default variant. For diagnostics. */
inline FString GetPartialProgramVariantTag(EShaderPipelineUsageFlags Variant)
{
	FString Tag;
	ForEachPartialProgramVariantFlagTag(Variant, [&Tag](const TCHAR* FlagTag)
	{
		Tag += FlagTag;
	});
	return Tag;
}

/**
 * Partial program name: PP<variant tag>_<name hash>, e.g. PP_<name hash> for the default variant and
 * PPExcludePS_<name hash> for SupportsNullPixelShader. Each variant is a separate program, so it needs its own name.
 */
template <uint32 NameCapacity>
inline void BuildPartialProgramName(wchar_t (&OutName)[NameCapacity], uint64 NameHash, EShaderPipelineUsageFlags Variant)
{
	// "PP" + tag + "_" + 16 hex digits + terminator. Built in place: this runs on the PSO creation path.
	static_assert(NameCapacity >= 2 + PartialProgramVariantTagMaxLength + 1 + 16 + 1, "Partial program name buffer is too small");
	uint32 Length = 0;
	OutName[Length++] = L'P';
	OutName[Length++] = L'P';
	ForEachPartialProgramVariantFlagTag(Variant, [&OutName, &Length](const TCHAR* FlagTag)
	{
		for (; *FlagTag; ++FlagTag)
		{
			OutName[Length++] = *FlagTag;
		}
	});
	FCStringWide::Sprintf(OutName + Length, L"_%016llX", NameHash);
}

/**
 * Renamed DXIL export of a partial program: EX_<name hash>. It must differ from the program name and from
 * symbols inside the library (e.g. the entry point), since they share the state object's symbol namespace.
 */
template <uint32 NameCapacity>
inline void BuildPartialProgramExportName(wchar_t (&OutName)[NameCapacity], uint64 NameHash)
{
	static_assert(NameCapacity >= 20, "Partial program export name buffer is too small");
	FCStringWide::Sprintf(OutName, L"EX_%016llX", NameHash);
}

/**
 * Translate FBlendStateInitializerRHI to D3D12_BLEND_DESC.
 *
 * @param Initializer   RHI blend state initializer
 * @param NumActiveRTs  Number of active render targets; slots beyond this are zeroed
 * @param OutDesc       Receives the translated D3D12_BLEND_DESC
 */
D3D12RHI_API void TranslateBlendState(
	const FBlendStateInitializerRHI& Initializer,
	uint32 NumActiveRTs,
	D3D12_BLEND_DESC& OutDesc);

/**
 * Translate FRasterizerStateInitializerRHI to D3D12_RASTERIZER_DESC.
 *
 * @param Initializer   RHI rasterizer state initializer
 * @param OutDesc       Receives the translated D3D12_RASTERIZER_DESC
 */
D3D12RHI_API void TranslateRasterizerState(
	const FRasterizerStateInitializerRHI& Initializer,
	D3D12_RASTERIZER_DESC& OutDesc);

/**
 * Translate FDepthStencilStateInitializerRHI to D3D12_DEPTH_STENCIL_DESC1.
 *
 * @param Initializer   RHI depth/stencil state initializer
 * @param bDepthBounds  Whether depth bounds testing is enabled (caller resolves GSupportsDepthBoundsTest)
 * @param OutDesc       Receives the translated D3D12_DEPTH_STENCIL_DESC1
 */
D3D12RHI_API void TranslateDepthStencilState(
	const FDepthStencilStateInitializerRHI& Initializer,
	bool bDepthBounds,
	D3D12_DEPTH_STENCIL_DESC1& OutDesc);

/**
 * Translate a FVertexDeclarationElementList to a TArray<D3D12_INPUT_ELEMENT_DESC>.
 *
 * @param Elements      UE vertex declaration element list
 * @param OutElements   Receives the translated D3D12 input element descs
 */
D3D12RHI_API void TranslateVertexDeclaration(
	const FVertexDeclarationElementList& Elements,
	TArray<D3D12_INPUT_ELEMENT_DESC>& OutElements);

/**
 * Initialize the GPixelFormats platform format fields for D3D12.
 *
 * @param bUseD24  If true, PF_DepthStencil maps to R24G8_TYPELESS (D24_UNORM_S8_UINT);
 *                 if false (default), it maps to R32G8X24_TYPELESS (D32_FLOAT_S8X24_UINT).
 */
D3D12RHI_API void InitializeD3D12PixelFormats(bool bUseD24);
