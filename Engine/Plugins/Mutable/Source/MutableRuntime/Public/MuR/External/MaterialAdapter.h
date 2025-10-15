// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Value.h"
#include "MuR/Image.h"

#include "MaterialAdapter.generated.h"

namespace UE::Mutable
{
	struct FFloatAdapter;
	struct FVectorAdapter;
	struct FTextureAdapter;

	namespace Private
	{
		class FMaterial;
		class CodeRunner;
	}

	
	USTRUCT()
	struct FMaterialAdapter
	{
		GENERATED_BODY()
		
		friend Private::CodeRunner;

		FMaterialAdapter();
		
		FMaterialAdapter(const FMaterialAdapter& Other);
		
		FMaterialAdapter(FMaterialAdapter&& Other) = delete;

		FMaterialAdapter& operator=(const FMaterialAdapter& Other);
		
		FMaterialAdapter& operator=(FMaterialAdapter&& Other) = delete;

		MUTABLERUNTIME_API TOptional<TValueConst<FFloatAdapter>> GetFloat(const FName& ParameterName) const;

		MUTABLERUNTIME_API bool SetFloat(const FName& ParameterName, const TValueConst<FFloatAdapter>* Value);
		
		MUTABLERUNTIME_API TOptional<TValueConst<FVectorAdapter>> GetVector(const FName& ParameterName) const;
		
		MUTABLERUNTIME_API bool SetVector(const FName& ParameterName, const TValueConst<FVectorAdapter>* Value);
		
		MUTABLERUNTIME_API TOptional<TValueConst<FTextureAdapter>> GetTexture(const FName& ParameterName) const;

		MUTABLERUNTIME_API bool SetTexture(const FName& ParameterName, const TValueConst<FTextureAdapter>* Value);
	
	private:
		TSharedPtr<Private::FMaterial> Material;
	};
}
