// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuR/External/MaterialAdapter.h"

#include "MuR/Material.h"
#include "MuR/Image.h"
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
		Material = MakeShared<Private::FMaterial>();
		*Material = *Other.Material;
	}

	
	FMaterialAdapter& FMaterialAdapter::operator=(const FMaterialAdapter& Other)
	{
		*Material = *Other.Material;
		return *this;
	}


	TOptional<TValueConst<FFloatAdapter>> FMaterialAdapter::GetFloat(const FName& ParameterName) const
	{
		float* Result = Material->ScalarParameters.Find(ParameterName);
		if (!Result)
		{
			return {};
		}

		TValue<FFloatAdapter> Value;
		Value.Ptr = MakeShared<FInstancedStruct>();
		Value.Ptr->InitializeAs(FFloatAdapter::StaticStruct());
		Value.Ptr->GetMutable<FFloatAdapter>().Value = *Result;
		
		return TOptional<TValueConst<FFloatAdapter>>(MoveTemp(Value));
	}


	bool FMaterialAdapter::SetFloat(const FName& ParameterName, const TValueConst<FFloatAdapter>* Value)
	{
		if (!Material->ScalarParameters.Contains(ParameterName))
		{
			return false;
		}

		if (Value)
		{
			Material->ScalarParameters.Add(ParameterName, Value->Get().GetValue());
		}
		else
		{
			Material->ScalarParameters.Remove(ParameterName);
		}
		
		return true;
	}


	TOptional<TValueConst<FVectorAdapter>> FMaterialAdapter::GetVector(const FName& ParameterName) const
	{
		FVector4f* Result = Material->ColorParameters.Find(ParameterName);
		if (!Result)
		{
			return {};
		}

		TValue<FVectorAdapter> Value;
		Value.Ptr = MakeShared<FInstancedStruct>();
		Value.Ptr->InitializeAs(FVectorAdapter::StaticStruct());
		Value.Ptr->GetMutable<FVectorAdapter>().Value = *Result;
		
		return TOptional<TValueConst<FVectorAdapter>>(MoveTemp(Value));
	}


	bool FMaterialAdapter::SetVector(const FName& ParameterName, const TValueConst<FVectorAdapter>* Value)
	{
		if (!Material->ColorParameters.Contains(ParameterName))
		{
			return false;
		}

		if (Value)
		{
			Material->ColorParameters.Add(ParameterName, Value->Get().GetValue());
		}
		else
		{
			Material->ColorParameters.Remove(ParameterName);
		}
		
		return true;
	}


	TOptional<TValueConst<FTextureAdapter>> FMaterialAdapter::GetTexture(const FName& ParameterName) const
	{
		TVariant<Private::OP::ADDRESS, TSharedPtr<const Private::FImage>>* Result = Material->ImageParameters.Find(ParameterName);
		if (!Result)
		{
			return {};
		}

		if (ensure(Result->IsType<TSharedPtr<const Private::FImage>>()))
		{
			TValue<FTextureAdapter> Value;
			Value.Ptr = MakeShared<FInstancedStruct>();
			Value.Ptr->InitializeAs(FTextureAdapter::StaticStruct());
			Value.Ptr->GetMutable<FTextureAdapter>().Image = ConstCastSharedPtr<Private::FImage>(Result->Get<TSharedPtr<const Private::FImage>>()); // TODO GMT If lazy wait
			
			return TOptional<TValueConst<FTextureAdapter>>(MoveTemp(Value));
		}
		else
		{
			return {};
		}
	}

	
	bool FMaterialAdapter::SetTexture(const FName& ParameterName, const TValueConst<FTextureAdapter>* Value)
	{
		if (!Material->ImageParameters.Contains(ParameterName))
		{
			return false;
		}

		if (Value)
		{
			TVariant<Private::OP::ADDRESS, TSharedPtr<const Private::FImage>> Image;
			Image.Set<TSharedPtr<const Private::FImage>>(Value->Get().Image);
			
			Material->ImageParameters.Add(ParameterName, Image);
		}
		else
		{
			Material->ImageParameters.Remove(ParameterName);
		}
		
		return true;
	}
}
