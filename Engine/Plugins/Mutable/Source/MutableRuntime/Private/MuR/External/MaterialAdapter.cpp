// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuR/External/MaterialAdapter.h"

#include "MuR/Material.h"
#include "MuR/External/FloatAdapter.h"
#include "MuR/External/TextureAdapter.h"
#include "MuR/External/VectorAdapter.h"


namespace UE::Mutable
{
	FMaterialAdapter::FMaterialAdapter()
	{
		Material = MakeShared<Private::FMaterial>();
	}
	

	FMaterialAdapter::FMaterialAdapter(const FMaterialAdapter& Other)
	{
		*Material = *Other.Material;
	}

	
	FMaterialAdapter& FMaterialAdapter::operator=(const FMaterialAdapter& Other)
	{
		*Material = *Other.Material;
		return *this;
	}


	TSharedPtr<const FFloatAdapter> FMaterialAdapter::GetFloat(const FName& ParameterName) const
	{
		float* Result = Material->ScalarParameters.Find(ParameterName);
		if (!Result)
		{
			return nullptr;
		}

		TSharedPtr<FFloatAdapter> Adapter = MakeShared<FFloatAdapter>();
		Adapter->Value = *Result;
		
		return Adapter;
	}


	bool FMaterialAdapter::SetFloat(const FName& ParameterName, const TSharedPtr<const FFloatAdapter>& Adapter)
	{
		if (!Adapter)
		{
			return false;
		}

		Material->ScalarParameters.Add(ParameterName, Adapter->GetValue());
		return true;
	}


	TSharedPtr<const FVectorAdapter> FMaterialAdapter::GetVector(const FName& ParameterName) const
	{
		FVector4f* Result = Material->ColorParameters.Find(ParameterName);
		if (!Result)
		{
			return nullptr;
		}

		TSharedPtr<FVectorAdapter> Adapter = MakeShared<FVectorAdapter>();
		Adapter->Value = *Result;
		
		return Adapter;
	}


	bool FMaterialAdapter::SetVector(const FName& ParameterName, const TSharedPtr<const FVectorAdapter>& Adapter)
	{
		if (!Adapter)
		{
			return false;
		}
		
		Material->ColorParameters.Add(ParameterName, Adapter->GetValue());
		return true;
	}


	TSharedPtr<const FTextureAdapter> FMaterialAdapter::GetTexture(const FName& ParameterName) const
	{
		TVariant<Private::OP::ADDRESS, TSharedPtr<const Private::FImage>>* Result = Material->ImageParameters.Find(ParameterName);
		if (!Result)
		{
			return nullptr;
		}

		if (ensure(Result->IsType<TSharedPtr<const Private::FImage>>()))
		{
			TSharedPtr<FTextureAdapter> Adapter = MakeShared<FTextureAdapter>(); 
			Adapter->Image = ConstCastSharedPtr<Private::FImage>(Result->Get<TSharedPtr<const Private::FImage>>()); // TODO GMT If the image is lazy what should we do? Force eval before calling an UN_EXTERNAL?

			return Adapter;
		}
		else
		{
			return nullptr;
		}
	}

	
	void FMaterialAdapter::SetTexture(const FName& ParameterName, const TSharedPtr<FTextureAdapter>& Adapter)
	{
		if (Adapter)
		{
			TVariant<Private::OP::ADDRESS, TSharedPtr<const Private::FImage>> Image;
			Image.Set<TSharedPtr<const Private::FImage>>(Adapter->Image);
			
			Material->ImageParameters.Add(ParameterName, Image);
		}
	}
}
