// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "RHIFwd.h"

#define UE_API RENDERASSETS_API

class FCompactUniformExpressionSet;
class FMemStackBase;
class FRHICommandListBase;

/**
 * The content of a uniform buffer while it is filled: primitive values addressed in words, resources addressed by
 * their offset in the buffer.
 */
class FMaterialUniformBuffer
{
public:
	/**
	 * Allocates the content from Allocator, which must outlive this object. The buffer starts with NumPrimitiveFloat4s
	 * float4s of primitive values. NumTemporaryFloat4s more follow them as scratch space and are never uploaded.
	 */
	UE_API FMaterialUniformBuffer(FMemStackBase& Allocator, const FRHIUniformBufferLayout& InLayout, uint32 NumPrimitiveFloat4s, uint32 NumTemporaryFloat4s);

	/** The words of the primitive values, followed by the temporary ones. */
	TArrayView<float> GetPrimitiveWords() { return PrimitiveWords; }

	/** Copies NumWords words to the primitive or temporary values, starting at the given word. */
	UE_API void WriteWords(uint32 WordOffset, const void* Words, uint32 NumWords);

	/** Sets NumBits consecutive bits of one word. BitOffset is 32 times the word plus the first bit. */
	UE_API void WriteBits(uint32 BitOffset, uint32 Bits, uint32 NumBits);

	/** Sets the resource at the given offset in bytes. */
	UE_API void WriteResource(uint32 Offset, FRHIResource* Resource);

	/** Updates InOutUniformBuffer with the content, creating it first when null. */
	UE_API void Upload(FRHICommandListBase& RHICmdList, FUniformBufferRHIRef& InOutUniformBuffer);

	/** Updates the buffer of CompactLayout with the parts of the content CompactUniforms lists, creating it first when null. */
	UE_API void UploadCompact(FRHICommandListBase& RHICmdList, FMemStackBase& Allocator, const FRHIUniformBufferLayout& CompactLayout, const FCompactUniformExpressionSet& CompactUniforms, FUniformBufferRHIRef& InOutUniformBuffer);

private:
	/** Copies the primitive values to the content when they are kept apart from it. */
	void CommitPrimitives();

	const FRHIUniformBufferLayout& Layout;

	/** What is uploaded. */
	uint8* Contents = nullptr;

	/** Inside Contents without temporaries, a block of its own otherwise. */
	TArrayView<float> PrimitiveWords;

	uint32 NumPrimitiveWords = 0;
};

#undef UE_API
