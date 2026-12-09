// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

namespace UE::NNERuntimeLiteRT::Private
{
	struct FNpuVendorIdentity;

	/**
	 * Identity of the LiteRtAot host toolchain and the vendor compiler plugin it resolved.
	 */
	struct FAotToolchainManifest
	{
		FString WrapperVersion;
		FString LiteRTVersion;
		FString SocManufacturer;
		FString PluginApiVersion;
		FString PluginSdkVersion;
		TArray<FString> SocModels;
	};

#if WITH_NNE_LITERT_AOT_HOST
	/**
	 * Queries the vendor compiler plugin identity through the LiteRtAot library (loads it on first
	 * use). Thread-safe. Not a passive query: it loads and runs vendor plugin code, and therefore
	 * participates in the per-process vendor-directory pin (one directory per process; a call for
	 * a different vendor directory fails deterministically).
	 */
	bool GetAotToolchainManifest(const FNpuVendorIdentity& Vendor, FAotToolchainManifest& OutManifest, FString& OutError);

	/**
	 * Thread-safe (calls are serialized); loads the LiteRtAot host library lazily on first use.
	 * The process is pinned to the first vendor host-tools directory that reaches the wrapper;
	 * a call for a different vendor directory fails deterministically (one directory per process).
	 * OutAot must not alias InTflite's storage: the output is reset before the input is consumed.
	 */
	bool CompileTfliteForNpu(TConstArrayView64<uint8> InTflite, const FNpuVendorIdentity& Vendor, const FString& SocModel, TArray64<uint8>& OutAot, FAotToolchainManifest* OutToolchain, FString& OutError);
#endif // WITH_NNE_LITERT_AOT_HOST
}
