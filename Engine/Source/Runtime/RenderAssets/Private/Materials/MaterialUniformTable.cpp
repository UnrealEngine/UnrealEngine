// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialShared.h"

#include "Containers/Map.h"
#include "Engine/Texture.h"
#include "HAL/CriticalSection.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialSharedInternal.h"
#include "Misc/ScopeLock.h"
#include "RHIDefinitions.h"
#include "Shader/ShaderTypes.h"
#include "ShaderParameterMetadata.h"
#include "Templates/UniquePtr.h"
#include "Textures/TextureResource.h"
#include "VirtualTexturingFwd.h"

IMPLEMENT_TYPE_LAYOUT(FMaterialTextureValueInfo);
IMPLEMENT_TYPE_LAYOUT(FMaterialUniformValueInfo);
IMPLEMENT_TYPE_LAYOUT(FMaterialUniformTable);

#if WITH_EDITOR

uint32 FMaterialUniformTable::AddDefaultParameterValue(const UE::Shader::FValue& Value)
{
	const uint32 Offset = DefaultValues.Num();
	const UE::Shader::FMemoryImageValue DefaultValueMemory = Value.AsMemoryImage();
	DefaultValues.Append(DefaultValueMemory.Bytes, DefaultValueMemory.Size);
	return Offset;
}

int32 FMaterialUniformTable::FindOrAddNumericParameter(EMaterialParameterType Type, const FMaterialParameterInfo& ParameterInfo, uint32 DefaultValueOffset)
{
	for (int32 Index = 0; Index < NumericParameters.Num(); ++Index)
	{
		const FMaterialNumericParameterInfo& Parameter = NumericParameters[Index];
		if (Parameter.ParameterType == Type && Parameter.DefaultValueOffset == DefaultValueOffset && Parameter.ParameterInfo == ParameterInfo)
		{
			return Index;
		}
	}

	FMaterialNumericParameterInfo& Parameter = NumericParameters.AddDefaulted_GetRef();
	Parameter.ParameterType = Type;
	Parameter.ParameterInfo = ParameterInfo;
	Parameter.DefaultValueOffset = DefaultValueOffset;
	return NumericParameters.Num() - 1;
}

namespace
{

// The structs keep a pointer to the names of their members, so the names are never freed.
const TCHAR* GetMemberName(const TCHAR* Prefix, int32 Index, const TCHAR* Suffix = TEXT(""))
{
	static FCriticalSection Lock;
	static TMap<FString, TUniquePtr<FString>> Names;

	FString Name = FString::Printf(TEXT("%s%d%s"), Prefix, Index, Suffix);

	FScopeLock ScopeLock(&Lock);
	TUniquePtr<FString>& StoredName = Names.FindOrAdd(Name);
	if (!StoredName)
	{
		StoredName = MakeUnique<FString>(MoveTemp(Name));
	}
	return **StoredName;
}

// Lays out the members of the uniform buffer, and of the buffer the ones the vertex stage reads are copied to.
struct FUniformBufferStructBuilder
{
	TArray<FShaderParametersMetadata::FMember> Members;
	TArray<FShaderParametersMetadata::FMember> MembersVS;
	TArray<FCompactionMetaDataSegment> CopySegments;
	uint32 NextMemberOffset = 0;
	uint32 NextMemberOffsetVS = 0;
	bool bCompactVS = false;
	bool bHasResourcesVS = false;

	// Adds an array of float4s, the first NumElementsVS of which the vertex stage reads.
	void AddFloat4Array(const TCHAR* Name, EShaderPrecisionModifier::Type Precision, uint32 NumElements, uint32 NumElementsVS)
	{
		new(Members) FShaderParametersMetadata::FMember(Name, TEXT(""), __LINE__, NextMemberOffset, UBMT_FLOAT32, Precision, 1, 4, NumElements, nullptr);
		NextMemberOffset += NumElements * sizeof(FVector4f);
		if (bCompactVS && NumElementsVS > 0)
		{
			AddLastMemberToVS(NumElementsVS, NumElementsVS * sizeof(FVector4f));
		}
	}

	uint32 AddResource(const TCHAR* Name, const TCHAR* ShaderType, EUniformBufferBaseType BaseType, bool bReadByVS)
	{
		const uint32 Offset = NextMemberOffset;
		new(Members) FShaderParametersMetadata::FMember(Name, ShaderType, __LINE__, NextMemberOffset, BaseType, EShaderPrecisionModifier::Float, 1, 1, 0, nullptr);
		NextMemberOffset += SHADER_PARAMETER_POINTER_ALIGNMENT;
		if (bCompactVS && bReadByVS)
		{
			AddLastMemberToVS(0, SHADER_PARAMETER_POINTER_ALIGNMENT);
			bHasResourcesVS = true;
		}
		return Offset;
	}

private:
	void AddLastMemberToVS(uint32 NumElements, uint32 NumBytes)
	{
		const FShaderParametersMetadata::FMember& Member = Members.Last();
		new(MembersVS) FShaderParametersMetadata::FMember(Member.GetName(), Member.GetShaderType(), Member.GetFileLine(), NextMemberOffsetVS, Member.GetBaseType(), Member.GetPrecision(), Member.GetNumRows(), Member.GetNumColumns(), NumElements, Member.GetStructMetadata());
		NextMemberOffsetVS += NumBytes;
		AddCopySegment(CopySegments, Member, MembersVS.Last(), NumBytes);
	}
};

struct FTextureDeclaration
{
	EMaterialTextureParameterType Type;
	const TCHAR* Name;
	const TCHAR* ShaderType;
	const TCHAR* LDRShaderType;
};

const FTextureDeclaration GTextureDeclarations[] =
{
	{ EMaterialTextureParameterType::Standard2D, TEXT("Texture2D_"), TEXT("Texture2D"), TEXT("Texture2D<UE_LDR_TEXTURE_ELEMENT>") },
	{ EMaterialTextureParameterType::Cube, TEXT("TextureCube_"), TEXT("TextureCube"), TEXT("TextureCube<UE_LDR_TEXTURE_ELEMENT>") },
	{ EMaterialTextureParameterType::Array2D, TEXT("Texture2DArray_"), TEXT("Texture2DArray"), TEXT("Texture2DArray<UE_LDR_TEXTURE_ELEMENT>") },
	{ EMaterialTextureParameterType::ArrayCube, TEXT("TextureCubeArray_"), TEXT("TextureCubeArray"), TEXT("TextureCubeArray<UE_LDR_TEXTURE_ELEMENT>") },
	{ EMaterialTextureParameterType::Volume, TEXT("VolumeTexture_"), TEXT("Texture3D"), TEXT("Texture3D<UE_LDR_TEXTURE_ELEMENT>") },
};

} // namespace

TArray<FShaderParametersMetadata*> FMaterialUniformTable::CreateBufferStructs()
{
	const EShaderFrequencyMask ShaderFrequencyMaskVS = 1;

	FCompactUniformExpressionSet* CompactUniforms = CompactUniformsVS.IsEmpty() ? nullptr : &CompactUniformsVS[0];
	const uint32 NumVertexStageFloat4s = CompactUniforms ? CompactUniforms->UniformPreshaderBufferSize : 0;

	FUniformBufferStructBuilder Builder;
	Builder.bCompactVS = CompactUniforms != nullptr;

	// The vertex stage reads a prefix of the primitive values.
	if (NumHalfHeadFloat4s || NumHalfTailFloat4s)
	{
		if (NumHalfHeadFloat4s)
		{
			Builder.AddFloat4Array(TEXT("PreshaderHalfHead"), EShaderPrecisionModifier::Half, NumHalfHeadFloat4s, NumHalfHeadFloat4s);
		}

		const uint32 NumFullFloat4s = NumPrimitiveFloat4s - NumHalfHeadFloat4s - NumHalfTailFloat4s;
		if (NumFullFloat4s)
		{
			const uint32 NumFullFloat4sVS = NumVertexStageFloat4s > NumHalfHeadFloat4s ? NumVertexStageFloat4s - NumHalfHeadFloat4s : 0;
			Builder.AddFloat4Array(TEXT("PreshaderBuffer"), EShaderPrecisionModifier::Float, NumFullFloat4s, NumFullFloat4sVS);
		}

		if (NumHalfTailFloat4s)
		{
			Builder.AddFloat4Array(TEXT("PreshaderHalfTail"), EShaderPrecisionModifier::Half, NumHalfTailFloat4s, 0);
		}
	}
	else if (NumPrimitiveFloat4s)
	{
		Builder.AddFloat4Array(TEXT("PreshaderBuffer"), EShaderPrecisionModifier::Float, NumPrimitiveFloat4s, NumVertexStageFloat4s);
	}

	check((Builder.NextMemberOffset % (2 * SHADER_PARAMETER_POINTER_ALIGNMENT)) == 0);
	check((Builder.NextMemberOffsetVS % (2 * SHADER_PARAMETER_POINTER_ALIGNMENT)) == 0);

	for (const FTextureDeclaration& Declaration : GTextureDeclarations)
	{
		TMemoryImageArray<FMaterialTextureParameterInfo>& Parameters = TextureParameters[(uint32)Declaration.Type];
		for (int32 Index = 0; Index < Parameters.Num(); ++Index)
		{
			FMaterialTextureParameterInfo& Parameter = Parameters[Index];
			const bool bReadByVS = (Parameter.ShaderFrequencyMask & ShaderFrequencyMaskVS) != 0;
			const TCHAR* ShaderType = Parameter.bResolvedHalfPrecision ? Declaration.LDRShaderType : Declaration.ShaderType;
			Parameter.ResourceOffset = IntCastChecked<uint16>(Builder.AddResource(GetMemberName(Declaration.Name, Index), ShaderType, UBMT_TEXTURE, bReadByVS));
			Builder.AddResource(GetMemberName(Declaration.Name, Index, TEXT("Sampler")), TEXT("SamplerState"), UBMT_SAMPLER, bReadByVS);
		}
	}

	{
		TMemoryImageArray<FMaterialTextureParameterInfo>& Parameters = TextureParameters[(uint32)EMaterialTextureParameterType::SparseVolume];
		for (int32 Index = 0; Index < Parameters.Num(); ++Index)
		{
			FMaterialTextureParameterInfo& Parameter = Parameters[Index];
			const bool bReadByVS = (Parameter.ShaderFrequencyMask & ShaderFrequencyMaskVS) != 0;
			Parameter.ResourceOffset = IntCastChecked<uint16>(Builder.AddResource(GetMemberName(TEXT("SparseVolumeTexturePageTable_"), Index), TEXT("Texture3D<uint>"), UBMT_TEXTURE, bReadByVS));
			Builder.AddResource(GetMemberName(TEXT("SparseVolumeTexturePhysicalA_"), Index), TEXT("Texture3D"), UBMT_TEXTURE, bReadByVS);
			Builder.AddResource(GetMemberName(TEXT("SparseVolumeTexturePhysicalB_"), Index), TEXT("Texture3D"), UBMT_TEXTURE, bReadByVS);
			Builder.AddResource(GetMemberName(TEXT("SparseVolumeTexturePhysical_"), Index, TEXT("Sampler")), TEXT("SamplerState"), UBMT_SAMPLER, bReadByVS);
		}
	}

	for (int32 Index = 0; Index < ExternalTextureParameters.Num(); ++Index)
	{
		FMaterialExternalTextureParameterInfo& Parameter = ExternalTextureParameters[Index];
		const bool bReadByVS = (Parameter.ShaderFrequencyMask & ShaderFrequencyMaskVS) != 0;
		Parameter.ResourceOffset = IntCastChecked<uint16>(Builder.AddResource(GetMemberName(TEXT("ExternalTexture_"), Index), TEXT("TextureExternal"), UBMT_TEXTURE, bReadByVS));
		Builder.AddResource(GetMemberName(TEXT("ExternalTexture_"), Index, TEXT("Sampler")), TEXT("SamplerState"), UBMT_SAMPLER, bReadByVS);
	}

	for (int32 Index = 0; Index < TextureCollectionParameters.Num(); ++Index)
	{
		FMaterialTextureCollectionParameterInfo& Parameter = TextureCollectionParameters[Index];
		const bool bReadByVS = (Parameter.ShaderFrequencyMask & ShaderFrequencyMaskVS) != 0;
		if (Parameter.bIsVirtualCollection)
		{
			Parameter.ResourceOffset = IntCastChecked<uint16>(Builder.AddResource(GetMemberName(TEXT("TextureCollection_"), Index), TEXT("FIndirectVirtualTexture"), UBMT_SRV, bReadByVS));
			Builder.AddResource(GetMemberName(TEXT("TextureCollectionPageTable_"), Index), TEXT("Texture2D<uint4>"), UBMT_TEXTURE, bReadByVS);
			Builder.AddResource(GetMemberName(TEXT("TextureCollectionPhysical_"), Index), TEXT("Texture2D"), UBMT_SRV, bReadByVS);
			Builder.AddResource(GetMemberName(TEXT("TextureCollectionSampler_"), Index), TEXT("SamplerState"), UBMT_SAMPLER, bReadByVS);
		}
		else
		{
			Parameter.ResourceOffset = IntCastChecked<uint16>(Builder.AddResource(GetMemberName(TEXT("TextureCollection_"), Index), TEXT("FResourceCollection"), UBMT_RESOURCE_COLLECTION, bReadByVS));
		}
	}

	for (int32 Index = 0; Index < VTStacks.Num(); ++Index)
	{
		FMaterialVirtualTextureStack& Stack = VTStacks[Index];
		const bool bReadByVS = (Stack.ShaderFrequencyMask & ShaderFrequencyMaskVS) != 0;
		Stack.ResourceOffset = IntCastChecked<uint16>(Builder.AddResource(GetMemberName(TEXT("VirtualTexturePageTable0_"), Index), TEXT("Texture2D<uint4>"), UBMT_TEXTURE, bReadByVS));
		if (Stack.GetNumLayers() > 4u)
		{
			Builder.AddResource(GetMemberName(TEXT("VirtualTexturePageTable1_"), Index), TEXT("Texture2D<uint4>"), UBMT_TEXTURE, bReadByVS);
		}
		Builder.AddResource(GetMemberName(TEXT("VirtualTexturePageTableIndirection_"), Index), TEXT("Texture2D<uint>"), UBMT_TEXTURE, bReadByVS);
	}

	for (int32 Index = 0; Index < MaterialCacheTagStacks.Num(); ++Index)
	{
		FMaterialCacheTagStack& Stack = MaterialCacheTagStacks[Index];
		if (!Stack.bHasResources)
		{
			continue;
		}

		const bool bReadByVS = (Stack.ShaderFrequencyMask & ShaderFrequencyMaskVS) != 0;
		Stack.ResourceOffset = IntCastChecked<uint16>(Builder.AddResource(GetMemberName(TEXT("MaterialCacheTagBuffer_"), Index), TEXT("StructuredBuffer<FMaterialCacheTagEntry>"), UBMT_SRV, bReadByVS));
		Builder.AddResource(GetMemberName(TEXT("MaterialCacheTagPageTable0_"), Index), TEXT("Texture2D<uint4>"), UBMT_TEXTURE, bReadByVS);
		for (uint32 LayerIndex = 0; LayerIndex < VIRTUALTEXTURE_SPACE_MAXLAYERS; ++LayerIndex)
		{
			Builder.AddResource(GetMemberName(TEXT("MaterialCacheTagPhysical_"), Index * VIRTUALTEXTURE_SPACE_MAXLAYERS + LayerIndex), TEXT("Texture2D"), UBMT_SRV, bReadByVS);
		}
	}

	{
		TMemoryImageArray<FMaterialTextureParameterInfo>& Parameters = TextureParameters[(uint32)EMaterialTextureParameterType::Virtual];
		for (int32 Index = 0; Index < Parameters.Num(); ++Index)
		{
			FMaterialTextureParameterInfo& Parameter = Parameters[Index];
			const bool bReadByVS = (Parameter.ShaderFrequencyMask & ShaderFrequencyMaskVS) != 0;
			Parameter.ResourceOffset = IntCastChecked<uint16>(Builder.AddResource(GetMemberName(TEXT("VirtualTexturePhysical_"), Index), TEXT("Texture2D"), UBMT_SRV, bReadByVS));
			Builder.AddResource(GetMemberName(TEXT("VirtualTexturePhysical_"), Index, TEXT("Sampler")), TEXT("SamplerState"), UBMT_SAMPLER, bReadByVS);
		}
	}

	// The vertex stage gets the shared samplers when it reads any texture.
	const bool bSharedSamplersReadByVS = Builder.bHasResourcesVS;
	SharedSamplersOffset = IntCastChecked<uint16>(Builder.AddResource(TEXT("Wrap_WorldGroupSettings"), TEXT("SamplerState"), UBMT_SAMPLER, bSharedSamplersReadByVS));
	Builder.AddResource(TEXT("Clamp_WorldGroupSettings"), TEXT("SamplerState"), UBMT_SAMPLER, bSharedSamplersReadByVS);

	const uint32 StructSize = Align(Builder.NextMemberOffset, SHADER_PARAMETER_STRUCT_ALIGNMENT);
	const uint32 StructSizeVS = Align(Builder.NextMemberOffsetVS, SHADER_PARAMETER_STRUCT_ALIGNMENT);

	UniformBufferLayoutInitializer = FRHIUniformBufferLayoutInitializer(TEXT("Material"));

	TArray<FShaderParametersMetadata*> Structs;
	Structs.Add(new FShaderParametersMetadata(
		FShaderParametersMetadata::EUseCase::DataDrivenUniformBuffer,
		EUniformBufferBindingFlags::Shader,
		TEXT("Material"),
		TEXT("MaterialUniforms"),
		TEXT("Material"),
		nullptr,
		UE_LOG_SOURCE_FILE(__FILE__),
		__LINE__,
		StructSize,
		Builder.Members,
		false,
		&UniformBufferLayoutInitializer,
		FShaderParametersMetadata::EUsageFlags::BindlessAccessible));

	if (StructSizeVS > 0)
	{
		Structs.Add(CreateCompactShaderParametersMetadata(CompactUniforms, TEXT("MaterialVS"), TEXT("MaterialVS"), TEXT("MaterialUniformsVS"), TEXT("MaterialVS"), Builder.MembersVS, StructSizeVS, Builder.CopySegments));
	}
	else
	{
		CompactUniformsVS.Empty();
	}

	return Structs;
}

#endif // WITH_EDITOR

FMaterialUniformView::FMaterialUniformView(const FMaterialCompilationOutput& InCompilationOutput)
	: UniformTable(InCompilationOutput.UsesUniformTable() ? &InCompilationOutput.UniformTable : nullptr)
	, UniformExpressionSet(InCompilationOutput.UniformExpressionSet)
{
}

TConstArrayView<FMaterialTextureParameterInfo> FMaterialUniformView::GetTextureParameters(EMaterialTextureParameterType Type) const
{
	return UniformTable ? UniformTable->TextureParameters[(uint32)Type] : UniformExpressionSet.UniformTextureParameters[(uint32)Type];
}

TConstArrayView<FMaterialTextureCollectionParameterInfo> FMaterialUniformView::GetTextureCollectionParameters() const
{
	return UniformTable ? UniformTable->TextureCollectionParameters : UniformExpressionSet.UniformTextureCollectionParameters;
}

TConstArrayView<FMaterialExternalTextureParameterInfo> FMaterialUniformView::GetExternalTextureParameters() const
{
	return UniformTable ? UniformTable->ExternalTextureParameters : UniformExpressionSet.UniformExternalTextureParameters;
}

TConstArrayView<FMaterialNumericParameterInfo> FMaterialUniformView::GetNumericParameters() const
{
	return UniformTable ? UniformTable->NumericParameters : UniformExpressionSet.UniformNumericParameters;
}

UE::Shader::FValue FMaterialUniformView::GetDefaultParameterValue(EMaterialParameterType Type, uint32 Offset) const
{
	return UniformTable ? UniformTable->GetDefaultParameterValue(Type, Offset) : UniformExpressionSet.GetDefaultParameterValue(Type, Offset);
}

TConstArrayView<FMaterialVirtualTextureStack> FMaterialUniformView::GetVTStacks() const
{
	return UniformTable ? UniformTable->VTStacks : UniformExpressionSet.GetVTStacks();
}

TConstArrayView<FMaterialCacheTagStack> FMaterialUniformView::GetMaterialCacheTagStacks() const
{
	return UniformTable ? UniformTable->MaterialCacheTagStacks : UniformExpressionSet.GetMaterialCacheTagStacks();
}

TConstArrayView<FMaterialCacheFieldStack> FMaterialUniformView::GetMaterialCacheFieldStacks() const
{
	return UniformTable ? UniformTable->MaterialCacheFieldStacks : UniformExpressionSet.GetMaterialCacheFieldStacks();
}

TConstArrayView<FGuid> FMaterialUniformView::GetParameterCollections() const
{
	return UniformTable ? UniformTable->ParameterCollections : UniformExpressionSet.ParameterCollections;
}

const FRHIUniformBufferLayoutInitializer& FMaterialUniformView::GetUniformBufferLayoutInitializer() const
{
	return UniformTable ? UniformTable->UniformBufferLayoutInitializer : UniformExpressionSet.GetUniformBufferLayoutInitializer();
}

const FCompactUniformExpressionSet* FMaterialUniformView::GetCompactUniformsVS() const
{
	return UniformTable ? UniformTable->GetCompactUniformsVS() : UniformExpressionSet.GetCompactUniformsVS();
}

int32 FMaterialUniformView::GetNumPreshaders() const
{
	return UniformTable ? 0 : UniformExpressionSet.UniformPreshaders.Num();
}

void FMaterialUniformView::GetGameThreadTextureValue(EMaterialTextureParameterType Type, int32 Index, const UMaterialInterface* MaterialInterface, const FMaterial& Material, UTexture*& OutValue, bool bAllowOverride) const
{
	check(IsInGameThread() || IsInParallelGameThread());
	OutValue = nullptr;
	const FMaterialTextureParameterInfo& Parameter = GetTextureParameter(Type, Index);
#if WITH_EDITOR
	if (bAllowOverride)
	{
		if (UTexture* OverrideTexture = Material.TransientOverrides.GetTextureOverride_GameThread(Type, Parameter))
		{
			OutValue = OverrideTexture;
			return;
		}
	}
#endif // WITH_EDITOR
	Parameter.GetGameThreadTextureValue(MaterialInterface, Material, OutValue);
}

void FMaterialUniformView::GetTextureValue(EMaterialTextureParameterType Type, int32 Index, const FMaterialRenderContext& Context, const FMaterial& Material, const UTexture*& OutValue) const
{
	check(IsInParallelRenderingThread());
	const FMaterialTextureParameterInfo& Parameter = GetTextureParameter(Type, Index);
#if WITH_EDITOR
	if (UTexture* OverrideTexture = Material.TransientOverrides.GetTextureOverride_RenderThread(Type, Parameter))
	{
		OutValue = OverrideTexture;
		return;
	}
#endif // WITH_EDITOR
	Context.GetTextureParameterValue(Parameter.ParameterInfo, Parameter.TextureIndex, OutValue);
}

void FMaterialUniformView::GetTextureValue(int32 Index, const FMaterialRenderContext& Context, const FMaterial& Material, const URuntimeVirtualTexture*& OutValue) const
{
	check(IsInParallelRenderingThread());
	OutValue = nullptr;
	if (ensure(Index < GetNumTextures(EMaterialTextureParameterType::Virtual)))
	{
		const FMaterialTextureParameterInfo& Parameter = GetTextureParameter(EMaterialTextureParameterType::Virtual, Index);
		Context.GetTextureParameterValue(Parameter.ParameterInfo, Parameter.TextureIndex, OutValue);
	}
}

void FMaterialUniformView::GetTextureValue(int32 Index, const FMaterialRenderContext& Context, const FMaterial& Material, const USparseVolumeTexture*& OutValue) const
{
	check(IsInParallelRenderingThread());
	OutValue = nullptr;
	if (ensure(Index < GetNumTextures(EMaterialTextureParameterType::SparseVolume)))
	{
		const FMaterialTextureParameterInfo& Parameter = GetTextureParameter(EMaterialTextureParameterType::SparseVolume, Index);
		Context.GetTextureParameterValue(Parameter.ParameterInfo, Parameter.TextureIndex, OutValue);
	}
}

void FMaterialUniformView::GetGameThreadTextureCollectionValue(int32 Index, const UMaterialInterface* MaterialInterface, const FMaterial& Material, UTextureCollection*& OutValue) const
{
	check(IsInGameThread() || IsInParallelGameThread());
	OutValue = nullptr;
	GetTextureCollectionParameters()[Index].GetGameThreadTextureCollectionValue(MaterialInterface, Material, OutValue);
}

void FMaterialUniformView::GetTextureCollectionValue(int32 Index, const FMaterialRenderContext& Context, const FMaterial& Material, const UTextureCollection*& OutValue) const
{
	check(IsInParallelRenderingThread());
	OutValue = nullptr;
	if (ensure(Index < GetNumTextureCollections()))
	{
		const FMaterialTextureCollectionParameterInfo& Parameter = GetTextureCollectionParameters()[Index];
		Context.GetTextureCollectionParameterValue(Parameter.ParameterInfo, Parameter.TextureCollectionIndex, OutValue);
	}
}

uint32 FMaterialUniformView::GetReferencedTexture2DRHIHash(const FMaterialRenderContext& MaterialRenderContext) const
{
	uint32 BaseHash = 0;
	for (int32 Index = 0; Index < GetNumTextures(EMaterialTextureParameterType::Standard2D); ++Index)
	{
		const UTexture* Value = nullptr;
		GetTextureValue(EMaterialTextureParameterType::Standard2D, Index, MaterialRenderContext, MaterialRenderContext.Material, Value);

		const uint32 ValidTextureTypes = MCT_Texture2D | MCT_TextureVirtual | MCT_TextureExternal;

		FRHITexture* TexturePtr = nullptr;
		if (Value && Value->GetResource() && Value->TextureReference.TextureReferenceRHI && (Value->GetMaterialType() & ValidTextureTypes) != 0u)
		{
			TexturePtr = Value->TextureReference.TextureReferenceRHI->GetReferencedTexture();
		}
		BaseHash = PointerHash(TexturePtr, BaseHash);
	}
	return BaseHash;
}
