// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NNEDenoiserLog.h"
#include "NNEDenoiserParameters.h"
#include "NNEDenoiserShadersMappedCopyCS.h"
#include "NNETypes.h"
#include "PixelFormat.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHICommandList.h"
#include "RHIGPUReadback.h"
#include "RHIResources.h"
#include "RHITypes.h"

namespace UE::NNEDenoiser::Private
{
	// Returns ceil(a / b) for non-negative integers
	template<typename Int, typename IntB>
	Int CeilDiv(Int a, IntB b)
	{
		return (a + b - 1) / b;
	}

	// Returns a rounded up to multiple of b
	template<typename Int, typename IntB>
	Int RoundUp(Int a, IntB b)
	{
		return CeilDiv(a, b) * b;
	}

	template<class IntType>
	bool IsTensorShapeValid(TConstArrayView<IntType> ShapeData, TConstArrayView<int32> RequiredShapeData, const FString& Label)
	{
		static_assert(std::is_integral_v<IntType>);

		if (ShapeData.Num() != RequiredShapeData.Num())
		{
			UE_LOGF(LogNNEDenoiser, Error, "%ls has wrong rank (expected %d, got %d)!", *Label, RequiredShapeData.Num(), ShapeData.Num())
			return false;
		}

		for (int32 I = 0; I < RequiredShapeData.Num(); I++)
		{
			if (RequiredShapeData[I] >= 0 && (int32)ShapeData[I] != RequiredShapeData[I])
			{
				UE_LOGF(LogNNEDenoiser, Error, "%ls does not have required shape (expected %d, got %d)!", *Label, RequiredShapeData[I], ShapeData[I])
				return false;
			}
		}

		return true;
	}

	template <typename ElementType>
	void CopyBufferFromGPUToCPU(FRHICommandListImmediate& RHICmdList, FRHIBuffer* SrcBuffer, int32 Count, TArray<ElementType>& DstArray)
	{
		SCOPED_NAMED_EVENT_TEXT("NNEDenoiser.CopyBufferFromGPUToCPU", FColor::Magenta);

		const int32 NumBytes = Count * sizeof(ElementType);

		FRHIGPUBufferReadback Readback(TEXT("NNEDenoiser.CopyBufferFromGPUToCPU"));
		Readback.EnqueueCopy(RHICmdList, SrcBuffer, NumBytes);

		RHICmdList.SubmitAndBlockUntilGPUIdle();

		const ElementType* Src = static_cast<ElementType*>(Readback.Lock(NumBytes));
		ElementType* Dst = DstArray.GetData();
		
		FPlatformMemory::Memcpy(Dst, Src, NumBytes);

		Readback.Unlock();
	}

	template <typename ElementType>
	void CopyBufferFromCPUToGPU(FRHICommandListImmediate& RHICmdList, const TArray<ElementType>& SrcArray, int32 Count, FRHIBuffer* DstBuffer)
	{
		SCOPED_NAMED_EVENT_TEXT("NNEDenoiser.CopyBufferFromCPUToGPU", FColor::Magenta);

		ElementType* Dst = static_cast<ElementType*>(RHICmdList.LockBuffer(DstBuffer, 0, Count * sizeof(ElementType), RLM_WriteOnly));
		const ElementType* Src = SrcArray.GetData();
		
		FPlatformMemory::Memcpy(Dst, Src, Count * sizeof(ElementType));

		RHICmdList.UnlockBuffer(DstBuffer);
	}

	inline EPixelFormat GetBufferFormat(ENNETensorDataType TensorDataType)
	{
		switch (TensorDataType)
		{
			case ENNETensorDataType::Half: return EPixelFormat::PF_R16F;
			case ENNETensorDataType::Float: return EPixelFormat::PF_R32_FLOAT;
			default:
				unimplemented();
		}
		return EPixelFormat::PF_Unknown;
	}

	inline UE::NNEDenoiserShaders::Internal::EDataType GetDenoiserShaderDataType(ENNETensorDataType TensorDataType)
	{
		using UE::NNEDenoiserShaders::Internal::EDataType;

		switch (TensorDataType)
		{
			case ENNETensorDataType::Half: return EDataType::Half;
			case ENNETensorDataType::Float: return EDataType::Float;
			default:
				unimplemented();
		}
		return EDataType::None;
	}

	inline UE::NNEDenoiserShaders::Internal::EDataType GetDenoiserShaderDataType(EPixelFormat Format)
	{
		using UE::NNEDenoiserShaders::Internal::EDataType;

		switch (Format)
		{
			case EPixelFormat::PF_R16F:
			case EPixelFormat::PF_FloatRGBA: return EDataType::Half;

			case EPixelFormat::PF_R32_FLOAT:
			case EPixelFormat::PF_A32B32G32R32F: return EDataType::Float;
			
			default:
				unimplemented();
		}
		return EDataType::None;
	}

	/**
	 * Returns the texture a per-pixel pass writing OutputTexture through a UAV should bind as its SRV input,
	 * or nullptr if the pass should use its in-place permutation and read OutputTexture through the UAV.
	 * RDG can't keep one texture in SRV and UAV state within a pass, so an aliased input whose format
	 * lacks typed UAV loads is copied to a transient texture instead.
	 */
	inline FRDGTextureRef GetPerPixelPassInputTexture(FRDGBuilder& GraphBuilder, FRDGTextureRef InputTexture, FRDGTextureRef OutputTexture)
	{
		if (InputTexture != OutputTexture)
		{
			return InputTexture;
		}

		if (UE::PixelFormat::HasCapabilities(OutputTexture->Desc.Format, EPixelFormatCapabilities::TypedUAVLoad))
		{
			return nullptr;
		}

		// Not expected to run: the formats this plugin handles (see GetDenoiserShaderDataType) support typed UAV loads
		// on every GPU that can path trace. Kept as a safety net for platforms that don't, at the cost of a copy.
		FRDGTextureRef InputCopy = GraphBuilder.CreateTexture(OutputTexture->Desc, TEXT("NNEDenoiser.InPlaceInputCopy"));
		AddCopyTexturePass(GraphBuilder, InputTexture, InputCopy);
		return InputCopy;
	}

}
