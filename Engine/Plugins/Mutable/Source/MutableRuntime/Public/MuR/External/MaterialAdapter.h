// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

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
		
		TSharedPtr<const FFloatAdapter> GetFloat(const FName& ParameterName) const;

		bool SetFloat(const FName& ParameterName, const TSharedPtr<const FFloatAdapter>& Adapter);
		
		TSharedPtr<const FVectorAdapter> GetVector(const FName& ParameterName) const;
		
		bool SetVector(const FName& ParameterName, const TSharedPtr<const FVectorAdapter>& Adapter);
		
		TSharedPtr<const FTextureAdapter> GetTexture(const FName& ParameterName) const;

		void SetTexture(const FName& ParameterName, const TSharedPtr<FTextureAdapter>& Adapter);
	
	private:
		TSharedPtr<Private::FMaterial> Material;
	};
}
