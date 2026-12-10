// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/MaterialUniformBuffer.h"

#include "DynamicRHI.h"
#include "HAL/UnrealMemory.h"
#include "MaterialShared.h"
#include "Math/Vector4.h"
#include "Misc/MemStack.h"
#include "RHICommandList.h"
#include "RHIDefinitions.h"
#include "RHIResources.h"

FMaterialUniformBuffer::FMaterialUniformBuffer(FMemStackBase& Allocator, const FRHIUniformBufferLayout& InLayout, uint32 NumPrimitiveFloat4s, uint32 NumTemporaryFloat4s)
	: Layout(InLayout)
	, NumPrimitiveWords(NumPrimitiveFloat4s * 4)
{
	check(NumPrimitiveWords * sizeof(float) <= Layout.ConstantBufferSize);

	Contents = (uint8*)Allocator.PushBytes(Layout.ConstantBufferSize, SHADER_PARAMETER_STRUCT_ALIGNMENT);

	// The temporaries would overlap what follows the primitive values in the content, so with any the words are kept apart.
	const uint32 NumWords = NumPrimitiveWords + NumTemporaryFloat4s * 4;
	float* Words = NumTemporaryFloat4s == 0
		? (float*)Contents
		: (float*)Allocator.PushBytes(NumWords * sizeof(float), alignof(FVector4f));
	FMemory::Memzero(Words, NumWords * sizeof(float));
	PrimitiveWords = MakeArrayView(Words, NumWords);
}

void FMaterialUniformBuffer::WriteWords(uint32 WordOffset, const void* Words, uint32 NumWords)
{
	check(WordOffset + NumWords <= (uint32)PrimitiveWords.Num());
	FMemory::Memcpy(PrimitiveWords.GetData() + WordOffset, Words, NumWords * sizeof(float));
}

void FMaterialUniformBuffer::WriteBits(uint32 BitOffset, uint32 Bits, uint32 NumBits)
{
	const uint32 WordOffset = BitOffset / 32;
	const uint32 FirstBit = BitOffset % 32;
	check(WordOffset < (uint32)PrimitiveWords.Num() && NumBits >= 1 && FirstBit + NumBits <= 32);

	const uint32 Mask = (NumBits == 32 ? MAX_uint32 : (1u << NumBits) - 1u) << FirstBit;
	uint32& Word = *(uint32*)(PrimitiveWords.GetData() + WordOffset);
	Word = (Word & ~Mask) | ((Bits << FirstBit) & Mask);
}

void FMaterialUniformBuffer::WriteResource(uint32 Offset, FRHIResource* Resource)
{
	check(Offset >= NumPrimitiveWords * sizeof(float) && Offset + sizeof(FRHIResource*) <= Layout.ConstantBufferSize);
	*(FRHIResource**)(Contents + Offset) = Resource;
}

void FMaterialUniformBuffer::CommitPrimitives()
{
	if ((uint8*)PrimitiveWords.GetData() != Contents)
	{
		FMemory::Memcpy(Contents, PrimitiveWords.GetData(), NumPrimitiveWords * sizeof(float));
	}
}

static void CreateOrUpdateUniformBuffer(FRHICommandListBase& RHICmdList, FUniformBufferRHIRef& InOutUniformBuffer, const FRHIUniformBufferLayout& Layout, const uint8* Contents)
{
	if (IsValidRef(InOutUniformBuffer))
	{
		RHICmdList.UpdateUniformBuffer(InOutUniformBuffer, Contents);
	}
	else
	{
		InOutUniformBuffer = RHICreateUniformBuffer(Contents, &Layout, UniformBuffer_MultiFrame);
	}
}

void FMaterialUniformBuffer::Upload(FRHICommandListBase& RHICmdList, FUniformBufferRHIRef& InOutUniformBuffer)
{
	CommitPrimitives();
	CreateOrUpdateUniformBuffer(RHICmdList, InOutUniformBuffer, Layout, Contents);
}

void FMaterialUniformBuffer::UploadCompact(FRHICommandListBase& RHICmdList, FMemStackBase& Allocator, const FRHIUniformBufferLayout& CompactLayout, const FCompactUniformExpressionSet& CompactUniforms, FUniformBufferRHIRef& InOutUniformBuffer)
{
	CommitPrimitives();

	uint8* CompactContents = (uint8*)Allocator.PushBytes(CompactLayout.ConstantBufferSize, SHADER_PARAMETER_STRUCT_ALIGNMENT);
	FUniformExpressionSet::CompactUniformBuffer(CompactContents, CompactLayout.ConstantBufferSize, Contents, Layout.ConstantBufferSize, CompactUniforms);
	CreateOrUpdateUniformBuffer(RHICmdList, InOutUniformBuffer, CompactLayout, CompactContents);
}
