// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NNERuntimeLiteRTNpuVendor.h"

#include "Templates/UnrealTemplate.h"

#if WITH_NNE_LITERT_NPU_QUALCOMM
#include "NNERuntimeLiteRTNpuQualcomm.h"
#endif

namespace UE::NNERuntimeLiteRT::Private
{
	namespace NpuVendorDetail
	{
		static const FNpuVendorIdentity* const GVendors[] =
		{
#if WITH_NNE_LITERT_NPU_QUALCOMM
			&GQualcommVendorIdentity,
#endif
			nullptr // The trailing sentinel keeps this a valid C++ array with zero vendors defined and the view excludes it.
		};
	}

	TConstArrayView<const FNpuVendorIdentity*> GetNpuVendorRegistry()
	{
		return MakeArrayView(NpuVendorDetail::GVendors, UE_ARRAY_COUNT(NpuVendorDetail::GVendors) - 1);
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

	FSocDeployability PartitionDeployableSocs(TArray<FString> CanonicalSocs, const FNpuVendorIdentity& Vendor)
	{
		FSocDeployability Result;
		for (FString& Soc : CanonicalSocs)
		{
			if (!Vendor.IsSocDeployable || Vendor.IsSocDeployable(Soc))
			{
				Result.Deployable.Add(MoveTemp(Soc));
			}
			else
			{
				Result.Undeployable.Add(MoveTemp(Soc));
			}
		}
		return Result;
	}
}
