// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"

namespace UE::NNERuntimeLiteRT::Private
{
	/**
	 * Host-visible NPU vendor identity. Compiled on every platform the plugin supports because the cook host
	 * (a desktop editor) needs it to drive ahead-of-time compilation. Deliberately separate from the
	 * Android-only vendor runtime-asset descriptor (FNpuVendor in NNERuntimeLiteRTNpuSupport.cpp) so the two
	 * never share a platform-dependent struct layout.
	 */
	struct FNpuVendorIdentity
	{
		const TCHAR* VendorTag = nullptr;        // registry key and config section suffix, e.g. TEXT("Qualcomm")
		const TCHAR* ManufacturerTag = nullptr;  // value handed to the AOT compiler's soc_manufacturer
		bool bSupportsJit = false;               // can the on-device runtime run a plain model without an AOT variant?
	};

	/** The compile-time vendor registry; each entry is guarded by that vendor's WITH_NNE_LITERT_NPU_<VENDOR> define. */
	TConstArrayView<FNpuVendorIdentity> GetNpuVendorRegistry();

	/** Canonical SoC tag for matching and storage: trimmed and upper-cased. */
	FString CanonicalizeSocModel(FStringView RawSocModel);

	/** Canonicalizes each tag, drops empties, and removes duplicates keeping first-seen order. */
	TArray<FString> CanonicalizeSocModels(TConstArrayView<FString> RawSocModels);
}
