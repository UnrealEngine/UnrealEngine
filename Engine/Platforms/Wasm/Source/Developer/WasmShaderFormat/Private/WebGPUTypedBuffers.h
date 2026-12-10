// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

namespace UE::WebGPUShaderFormat
{
	enum class EScalarClass : uint8
	{
		Float,
		Uint,
		Sint,
	};

	struct FLoweredTypedBufferFunction
	{
		enum class EKind : uint8
		{
			Load,
			Store,
			Size,
		};
		EKind Kind = EKind::Load;
		FString Name;
		// Load: the result class (vec4); Store: the texel's class; Size: the result class (scalar)
		EScalarClass Class = EScalarClass::Float;
		// Store: the texel's component count
		uint32 NumComponents = 4;
	};

	struct FLoweredTypedBuffer
	{
		uint32 Variable = 0;
		uint32 DescriptorSet = 0;
		uint32 Binding = 0;
		bool bWritable = false;
		bool bSignedWords = false;
		// Addressed by atomics: only these buffers have atomic words, so every access to them is atomic
		bool bAtomic = false;
		int32 Slot = 0;
		// The format code (UE::WebShaderCode::MakeTypedBufferFormat) the module is made for: the format hint, else 32-bit
		// components of the declared type, as many as the shader reads or writes
		uint32 DefaultFormat = 0;
		TArray<FLoweredTypedBufferFunction> Functions;
	};

	// Turns every texel buffer (Buffer<T>, RWBuffer<T>) into a storage buffer of 32-bit words. Fetches, reads, writes and size
	// queries become calls to functions whose placeholder bodies GenerateTypedBufferWgsl replaces after Tint; atomics address
	// the words directly.
	bool LowerTypedBuffers(TArray<uint32>& Spirv, TArray<FLoweredTypedBuffer>& OutBuffers, FString& OutError);

	// Replaces the placeholder functions in Tint's WGSL with pack and unpack code driven by one format constant per buffer
	// (GetTypedBufferFormatConstant), declared with the buffer's default format; the RHI makes a module for other formats by
	// rewriting the constant's literal
	bool GenerateTypedBufferWgsl(FString& Wgsl, TConstArrayView<FLoweredTypedBuffer> Buffers, TConstArrayView<FString> VariableNames, FString& OutError);

	// "const ue_tb_fmt_<Slot> : u32 = ", followed by the format code's literal, "0x%08xu"
	FString GetTypedBufferFormatConstant(int32 Slot);
}
