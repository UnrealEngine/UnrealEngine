// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"

#if WITH_NNE_RUNTIME_LITERT_NPU && PLATFORM_ANDROID
struct AAssetManager;
#endif

namespace UE::NNERuntimeLiteRT::Private
{
	/**
	 * NPU vendor identity, compiled on every platform because the cook host drives AOT compilation with it.
	 * Kept apart from the Android-only FNpuVendor so neither struct has a platform-dependent layout.
	 */
	struct FNpuVendorIdentity
	{
		const TCHAR* VendorTag = nullptr; // names the [NNERuntimeLiteRT.<VendorTag>] config section and the vendor's folders
		const TCHAR* ManufacturerTag = nullptr; // value handed to the AOT compiler's soc_manufacturer
		bool bSupportsJit = false; // can the on-device runtime run a plain model without an AOT variant?
		bool (*IsSocDeployable)(FStringView CanonicalSoc) = nullptr; // null = no vendor deployment restriction beyond the compiler's list
	};

#if WITH_NNE_RUNTIME_LITERT_NPU && PLATFORM_ANDROID
	enum class ENpuDeviceDecision : uint8
	{
		Ready, // vendor prerequisites in place; OutSummary describes them
		Unsupported, // this device cannot run the vendor's NPU path; expected, logged at Display
		Failed // a prerequisite could not be established; logged at Warning
	};

	/**
	 * A vendor's Android runtime assets. The LiteRT shims ship as APK assets under AssetDirectory and are copied
	 * into app storage at startup; libraries the system linker loads stay in lib/<abi>/.
	 */
	struct FNpuVendor
	{
		const FNpuVendorIdentity* Identity; // static storage
		const TCHAR* AssetDirectory; // APK asset folder, e.g. TEXT("NNERuntimeLiteRT/Npu/Qualcomm")
		const TCHAR* DispatchLibrary; // required for any NPU use
		const TCHAR* CompilerPluginLibrary; // JIT compiler plugin; optional, absent = AOT-only
		const char* RequiredSystemLibrary; // bare system library name the vendor's libraries link against; null if none
		/** Null = nothing beyond the shims. Runs before the shared leaf directory is reset, so the vendor must stage outside it. */
		ENpuDeviceDecision (*PrepareDevice)(AAssetManager& Manager, FStringView DeviceSocModel, const FString& CodeCacheDir, FString& OutSummary, FString& OutReason);
	};
#endif // WITH_NNE_RUNTIME_LITERT_NPU && PLATFORM_ANDROID

	/**
	 * Every compiled-in vendor, never null, for cook-side enumeration.
	 * On device the active vendor comes from FNpuDispatchSetup, not from this list.
	 */
	TConstArrayView<const FNpuVendorIdentity*> GetNpuVendorRegistry();

	/** Canonical SoC tag for matching and storage: trimmed and upper-cased. */
	FString CanonicalizeSocModel(FStringView RawSocModel);

	/** Canonicalizes each tag, drops empties, and removes duplicates keeping first-seen order. */
	TArray<FString> CanonicalizeSocModels(TConstArrayView<FString> RawSocModels);

	struct FSocDeployability
	{
		TArray<FString> Deployable;
		TArray<FString> Undeployable;
	};

	/** Preserves input order; a vendor without a predicate keeps every SoC deployable. */
	FSocDeployability PartitionDeployableSocs(TArray<FString> CanonicalSocs, const FNpuVendorIdentity& Vendor);
}
