// Copyright Epic Games, Inc. All Rights Reserved.

#include "NNERuntimeLiteRTNpuVendor.h"

namespace UE::NNERuntimeLiteRT::Private
{
	namespace Detail
	{
		static const FNpuVendorIdentity GVendors[] =
		{
#if WITH_NNE_LITERT_NPU_QUALCOMM
			{ TEXT("Qualcomm"), TEXT("Qualcomm"), /*bSupportsJit=*/ true },
#endif
			{} // The trailing sentinel keeps this a valid C++ array with zero vendors defined and the view excludes it.
		};
	}

	TConstArrayView<FNpuVendorIdentity> GetNpuVendorRegistry()
	{
		return MakeArrayView(Detail::GVendors, UE_ARRAY_COUNT(Detail::GVendors) - 1);
	}

	FString CanonicalizeSocModel(FStringView RawSocModel)
	{
		FString Canonical(RawSocModel);
		Canonical.TrimStartAndEndInline();
		Canonical.ToUpperInline();
		return Canonical;
	}

	TArray<FString> CanonicalizeSocModels(TConstArrayView<FString> RawSocModels)
	{
		TArray<FString> Result;
		Result.Reserve(RawSocModels.Num());
		for (const FString& Raw : RawSocModels)
		{
			FString Canonical = CanonicalizeSocModel(Raw);
			if (!Canonical.IsEmpty())
			{
				Result.AddUnique(MoveTemp(Canonical));
			}
		}
		return Result;
	}
}
