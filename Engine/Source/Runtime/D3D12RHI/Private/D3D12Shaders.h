// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	D3D12Shaders.h: D3D12 Shaders
=============================================================================*/

#pragma once

#include "D3D12RHICommon.h"
#include "RHIResources.h"
#include "RHIShaderLibrary.h"
#include "ShaderCore.h"
#include "Templates/UnrealTypeTraits.h"
#if D3D12_SUPPORTS_PARTIAL_PROGRAMS
#include "Async/Mutex.h"
#include <atomic>
#endif

class FD3D12Adapter;
class FD3D12RootSignature;

template <>
struct TTypeTraits<D3D12_INPUT_ELEMENT_DESC> : public TTypeTraitsBase < D3D12_INPUT_ELEMENT_DESC >
{
	enum { IsBytewiseComparable = true };
};

/** Convenience typedef: preallocated array of D3D12 input element descriptions. */
typedef TArray<D3D12_INPUT_ELEMENT_DESC, TFixedAllocator<MaxVertexElementCount> > FD3D12VertexElements;

/** This represents a vertex declaration that hasn't been combined with a specific shader to create a bound shader. */
class FD3D12VertexDeclaration : public FRHIVertexDeclaration
{
public:
	/** Elements of the vertex declaration. */
	FD3D12VertexElements VertexElements;

	TStaticArray<uint16, MaxVertexElementCount> StreamStrides;
	uint32 Hash;
	uint32 HashNoStrides;

	/** Initialization constructor. */
	explicit FD3D12VertexDeclaration(const FD3D12VertexElements& InElements, const uint16* InStrides, const uint32 InHash, const uint32 InHashNoStrides)
		: VertexElements(InElements)
		, Hash(InHash)
		, HashNoStrides(InHashNoStrides)
	{
		FMemory::Memcpy(StreamStrides.GetData(), InStrides, StreamStrides.Num() * sizeof(StreamStrides[0]));
	}

	virtual bool GetInitializer(FVertexDeclarationElementList& Init) final override;
	virtual uint32 GetPrecachePSOHash() const final override { return HashNoStrides;  }
};

//==================================================================================================================================
// FD3D12ShaderBytecode
// Encapsulates D3D12 shader bytecode and creates a hash for the shader bytecode
//==================================================================================================================================
struct ShaderBytecodeHash
{
	uint64 Hash[2];

	bool operator ==(const ShaderBytecodeHash& b) const
	{
		return (Hash[0] == b.Hash[0] && Hash[1] == b.Hash[1]);
	}

	bool operator !=(const ShaderBytecodeHash& b) const
	{
		return (Hash[0] != b.Hash[0] || Hash[1] != b.Hash[1]);
	}
};

struct FD3D12ShaderData
{
	/** The shader's bytecode, with custom data in the last byte. */
	TArray<uint8> Code;

	FShaderCodePackedResourceCounts ResourceCounts{};

	// Ordered so the one-byte members below fill the padding after ResourceCounts; keep it that way to not grow the struct.

	// Pipeline usage flags from FRHICreateShaderDesc, e.g. the partial program variants this shader may be linked as.
	EShaderPipelineUsageFlags PipelineUsage = EShaderPipelineUsageFlags::None;

#if D3D12RHI_USE_EXPLICIT_PSDBS
	// True when the shader was created from a PC ES3.1 shader library (SP_PCD3D_ES3_1 or SP_PCD3D_ES3_1_DXC).
	bool bIsES31 = false;

	FORCEINLINE bool IsES31() const { return bIsES31; }
#else
	FORCEINLINE bool IsES31() const { return false; }
#endif

#if D3D12_SUPPORTS_PARTIAL_PROGRAMS
	// Serializes partial program collection creation for this shader.
	UE::FMutex PartialProgramMutex;

	// Bit N is set (release) once the collection of variant N was created or failed; its slot is immutable afterwards.
	std::atomic<uint8> PartialProgramResolvedMask = 0;

	// Partial Graphics Program state object (COLLECTION) for the default variant. Created on first use by
	// GetOrCreatePartialStateObject, not at shader creation, so the driver work runs where the PSO is created.
	TRefCountPtr<ID3D12StateObject> PartialStateObject;
#endif // D3D12_SUPPORTS_PARTIAL_PROGRAMS

	// Hash of the static shader binding layout used during shader gen
	uint32 ShaderBindingLayoutHash = 0;

#if D3D12RHI_USE_EXPLICIT_PSDBS
	// Explicit PSDB of the library the shader was created from (an FD3D12ExplicitPSDB), null when it has none.
	// See GetExplicitPSDBSessionForShader.
	TRefCountPtr<FRHIPrecompiledShaderCache> PrecompiledShaderCache;
#endif

#if D3D12RHI_NEEDS_VENDOR_EXTENSIONS
	TArray<FShaderCodeVendorExtension> VendorExtensions;
#endif

#if D3D12RHI_NEEDS_SHADER_FEATURE_CHECKS
	EShaderCodeFeatures Features = EShaderCodeFeatures::None;
#endif

	D3D12_SHADER_BYTECODE GetShaderBytecode() const
	{
		return CD3DX12_SHADER_BYTECODE(Code.GetData(), Code.Num());
	}

	ShaderBytecodeHash GetBytecodeHash() const
	{
		ShaderBytecodeHash Hash;
		if (Code.Num() == 0)
		{
			Hash.Hash[0] = Hash.Hash[1] = 0;
		}
		else
		{
			// D3D shader bytecode contains a 128bit checksum in DWORD 1-4. We can just use that directly instead of hashing the whole shader bytecode ourselves.
			const uint8* pData = Code.GetData() + 4;
			Hash = *reinterpret_cast<const ShaderBytecodeHash*>(pData);
		}
		return Hash;
	}

#if D3D12RHI_NEEDS_SHADER_FEATURE_CHECKS
	FORCEINLINE EShaderCodeFeatures GetFeatures() const { return Features; }
#else
	FORCEINLINE EShaderCodeFeatures GetFeatures() const { return EShaderCodeFeatures::None; }
#endif

	FORCEINLINE bool UsesDiagnosticBuffer() const { return EnumHasAnyFlags(ResourceCounts.UsageFlags, EShaderResourceUsageFlags::DiagnosticBuffer); }
	FORCEINLINE bool UsesGlobalUniformBuffer() const { return EnumHasAnyFlags(ResourceCounts.UsageFlags, EShaderResourceUsageFlags::GlobalUniformBuffer); }
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
	FORCEINLINE bool UsesBindlessResources() const { return EnumHasAnyFlags(ResourceCounts.UsageFlags, EShaderResourceUsageFlags::BindlessResources); }
	FORCEINLINE bool UsesBindlessSamplers() const { return EnumHasAnyFlags(ResourceCounts.UsageFlags, EShaderResourceUsageFlags::BindlessSamplers); }
#endif
	FORCEINLINE bool UsesRootConstants() const { return EnumHasAnyFlags(ResourceCounts.UsageFlags, EShaderResourceUsageFlags::RootConstants); }

	bool InitCommon(TArrayView<const uint8> InCode);

};

/** This represents a vertex shader that hasn't been combined with a specific declaration to create a bound shader. */
class FD3D12VertexShader : public FRHIVertexShader, public FD3D12ShaderData
{
public:
	enum { StaticFrequency = SF_Vertex };

#if D3D12_SUPPORTS_PARTIAL_PROGRAMS
	FString EntryPoint;

	// Collections of the non-default variants, indexed by variant - 1 (every subset of the pipeline usage flags, e.g.
	// ExcludePS for SupportsNullPixelShader). Fixed slots so they can be read without a lock once resolved.
	// Only vertex shaders have variants (GetSupportedShaderPipelineUsageFlags).
	static constexpr uint32 NumPartialStateObjectVariants = static_cast<uint32>(EShaderPipelineUsageFlags::All);
	TRefCountPtr<ID3D12StateObject> PartialStateObjectVariants[NumPartialStateObjectVariants];
#endif
};

class FD3D12MeshShader : public FRHIMeshShader, public FD3D12ShaderData
{
public:
	enum { StaticFrequency = SF_Mesh };

#if D3D12_SUPPORTS_PARTIAL_PROGRAMS
	FString EntryPoint;
#endif
};

class FD3D12AmplificationShader : public FRHIAmplificationShader, public FD3D12ShaderData
{
public:
	enum { StaticFrequency = SF_Amplification };
};

class FD3D12GeometryShader : public FRHIGeometryShader, public FD3D12ShaderData
{
public:
	enum { StaticFrequency = SF_Geometry };
};

class FD3D12PixelShader : public FRHIPixelShader, public FD3D12ShaderData
{
public:
	enum { StaticFrequency = SF_Pixel };

#if D3D12_SUPPORTS_PARTIAL_PROGRAMS
	FString EntryPoint;
#endif // D3D12_SUPPORTS_PARTIAL_PROGRAMS
};

#if D3D12_SUPPORTS_PARTIAL_PROGRAMS
// Return the partial program collection of a vertex, mesh or pixel shader, creating it on first use. Frequency must
// match the shader's class. Variant selects a non-default collection and is only valid for vertex shaders (see
// ForEachPartialProgramVariant). Null when the shader can't use partial programs or creation failed; the result is
// cached either way. Thread safe: concurrent callers for the same shader wait for the first one to finish creating it.
ID3D12StateObject* GetOrCreatePartialStateObject(FD3D12ShaderData& Shader, EShaderFrequency Frequency, EShaderPipelineUsageFlags Variant = EShaderPipelineUsageFlags::None);

// Return the root signature baked into the partial program collections of a shader. The generic program that links
// them adds no root signature of its own, so a PSO may only take the partial path when it binds this same signature.
const FD3D12RootSignature* GetPartialProgramRootSignature(const FD3D12Adapter& Adapter, const FD3D12ShaderData& Shader);
#endif // D3D12_SUPPORTS_PARTIAL_PROGRAMS

class FD3D12ComputeShader : public FRHIComputeShader, public FD3D12ShaderData
{
public:
	enum { StaticFrequency = SF_Compute };

	const FD3D12RootSignature* RootSignature = nullptr;
};

#if D3D12_RHI_RAYTRACING

class FD3D12RayTracingShader : public FRHIRayTracingShader, public FD3D12ShaderData
{
public:
	explicit FD3D12RayTracingShader(EShaderFrequency InFrequency) : FRHIRayTracingShader(InFrequency) {}

	const FD3D12RootSignature* LocalRootSignature = nullptr;

	/** The shader's DXIL entrypoint & base export name for DXR (required for RTPSO creation) */
	FString EntryPoint; // Primary entry point for all ray tracing shaders. Assumed to be closest hit shader for SF_RayHitGroup.
	FString AnyHitEntryPoint; // Optional any-hit shader entry point for SF_RayHitGroup.
	FString IntersectionEntryPoint; // Optional intersection shader entry point for SF_RayHitGroup.
	bool bPrecompiledPSO = false;
};

#endif // D3D12_RHI_RAYTRACING

template<>
struct TD3D12ResourceTraits<FRHIVertexShader>
{
	typedef FD3D12VertexShader TConcreteType;
};
template<>
struct TD3D12ResourceTraits<FRHIMeshShader>
{
	typedef FD3D12MeshShader TConcreteType;
};
template<>
struct TD3D12ResourceTraits<FRHIAmplificationShader>
{
	typedef FD3D12AmplificationShader TConcreteType;
};
template<>
struct TD3D12ResourceTraits<FRHIGeometryShader>
{
	typedef FD3D12GeometryShader TConcreteType;
};
template<>
struct TD3D12ResourceTraits<FRHIPixelShader>
{
	typedef FD3D12PixelShader TConcreteType;
};
template<>
struct TD3D12ResourceTraits<FRHIComputeShader>
{
	typedef FD3D12ComputeShader TConcreteType;
};
template<>
struct TD3D12ResourceTraits<FRHIVertexDeclaration>
{
	typedef FD3D12VertexDeclaration TConcreteType;
};
