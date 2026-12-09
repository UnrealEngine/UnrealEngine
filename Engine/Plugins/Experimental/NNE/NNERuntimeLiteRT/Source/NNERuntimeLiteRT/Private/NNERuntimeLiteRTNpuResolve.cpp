// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NNERuntimeLiteRTNpuResolve.h"

#include "NNERuntimeLiteRTNpuVendor.h"

namespace UE::NNERuntimeLiteRT::Private
{
	// A variant is selected only if its manifest matches the runtime's facts (checked in this order):
	//   #1 VendorManufacturer matches the runtime vendor.
	//   #2 TargetPlatform/TargetAbi match the running binary.
	//   #3 RuntimeCompatibilityVersion matches the runtime's LiteRT version.
	// The manifest hashes are cook-side provenance, not re-verified here: the same engine build writes and reads the blob.
	// On failure OutReason carries a one-line diagnostic and the resolver proceeds down the JIT/unavailable ladder.
	static bool ValidateVariantManifest(const FAotVariant& Variant, const FNpuResolveInputs& Inputs, FString& OutReason)
	{
		const FAotVariantManifest& Manifest = Variant.Manifest;
		if (!Manifest.VendorManufacturer.Equals(Inputs.VendorManufacturer, ESearchCase::CaseSensitive))
		{
			OutReason = FString::Printf(TEXT("manifest vendor '%ls' does not match runtime vendor '%ls'"),
				*Manifest.VendorManufacturer, *Inputs.VendorManufacturer);
			return false;
		}
		if (!Manifest.TargetPlatform.Equals(Inputs.TargetPlatform, ESearchCase::CaseSensitive)
			|| !Manifest.TargetAbi.Equals(Inputs.TargetAbi, ESearchCase::CaseSensitive))
		{
			OutReason = FString::Printf(TEXT("manifest target %ls/%ls does not match running %ls/%ls"),
				*Manifest.TargetPlatform, *Manifest.TargetAbi, *Inputs.TargetPlatform, *Inputs.TargetAbi);
			return false;
		}
		if (!Manifest.RuntimeCompatibilityVersion.Equals(Inputs.RuntimeVersion, ESearchCase::CaseSensitive))
		{
			OutReason = FString::Printf(TEXT("variant requires LiteRT '%ls', runtime is '%ls'"),
				*Manifest.RuntimeCompatibilityVersion, *Inputs.RuntimeVersion);
			return false;
		}
		return true;
	}

	FNpuResolveResult ResolveNpuPayload(const FModelData& ModelData, const FNpuResolveInputs& Inputs)
	{
		const bool bAllowJitFallback = !ModelData.bRequireAot && Inputs.bVendorSupportsJit && Inputs.bJitLibsPresent;

		// Count SoC matches. Zero is a plain no-match; two-or-more is ambiguous and also treated as no
		// match (a wrong pick could run the wrong binary), never a silent selection.
		const FString& DeviceSoc = Inputs.DeviceSocModel;
		int32 MatchIndex = INDEX_NONE;
		int32 MatchCount = 0;
		if (!DeviceSoc.IsEmpty())
		{
			for (int32 Index = 0; Index < ModelData.AotVariants.Num(); ++Index)
			{
				if (ModelData.AotVariants[Index].Manifest.SocModel.Equals(DeviceSoc, ESearchCase::CaseSensitive))
				{
					MatchIndex = Index;
					++MatchCount;
				}
			}
		}

		FString NoMatchDetail;
		if (MatchCount == 1)
		{
			FString RejectReason;
			if (ValidateVariantManifest(ModelData.AotVariants[MatchIndex], Inputs, RejectReason))
			{
				return FNpuResolveResult{
					ENpuResolveAction::UseAotVariant,
					MatchIndex,
					FString::Printf(TEXT("matched AOT variant (soc=%ls)"), *DeviceSoc) };
			}
			NoMatchDetail = FString::Printf(TEXT("AOT variant for soc='%ls' rejected: %ls"), *DeviceSoc, *RejectReason);
		}
		else if (MatchCount > 1)
		{
			NoMatchDetail = FString::Printf(TEXT("ambiguous: %d AOT variants match device soc='%ls'"), MatchCount, *DeviceSoc);
		}
		else
		{
			NoMatchDetail = FString::Printf(TEXT("no matching AOT variant (device soc='%ls')"), *Inputs.DeviceSocModel);
		}

		if (bAllowJitFallback)
		{
			return FNpuResolveResult{
				ENpuResolveAction::UseJitPlain,
				INDEX_NONE,
				MoveTemp(NoMatchDetail) + TEXT("; JIT fallback permitted") };
		}

		// Unavailable: report which of the three JIT-fallback preconditions failed, most decisive first.
		FString Reason;
		if (ModelData.bRequireAot)
		{
			Reason = MoveTemp(NoMatchDetail) + TEXT("; AOT required (bRequireAot), JIT fallback disallowed");
		}
		else if (!Inputs.bVendorSupportsJit)
		{
			Reason = MoveTemp(NoMatchDetail) + TEXT("; vendor is AOT-only (no JIT runtime)");
		}
		else
		{
			Reason = MoveTemp(NoMatchDetail) + TEXT("; JIT compiler libraries not present");
		}

		return FNpuResolveResult{ ENpuResolveAction::Unavailable, INDEX_NONE, MoveTemp(Reason) };
	}

	FString ReconcileDeviceSoc(TConstArrayView<FString> RawCandidates)
	{
		FString Agreed;
		for (const FString& Raw : RawCandidates)
		{
			const FString Canonical = CanonicalizeSocModel(Raw);
			// 'unknown' is Build.UNKNOWN surfacing through a pre-Android-12 vendor partition, not a model tag.
			if (Canonical.IsEmpty() || Canonical.Equals(TEXT("UNKNOWN"), ESearchCase::CaseSensitive))
			{
				continue;
			}
			if (Agreed.IsEmpty())
			{
				Agreed = Canonical;
			}
			else if (!Agreed.Equals(Canonical, ESearchCase::CaseSensitive))
			{
				return FString();   // conflicting SoC models -> no reliable match
			}
		}
		return Agreed;
	}
}
