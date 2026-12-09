// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Misc/SecureHash.h"

class FArchive;

namespace UE::NNERuntimeLiteRT::Private
{
	/**
	 * Identity and integrity record of one AOT variant.
	 */
	struct FAotVariantManifest
	{
		/** Canonical registry manufacturer tag, e.g. "Qualcomm". */
		FString VendorManufacturer;

		/** Canonical SoC tag, e.g. "SM8850"; the variant's match key. */
		FString SocModel;

		/** Cook target platform, e.g. "Android". */
		FString TargetPlatform;

		/** Cook target ABI, e.g. "arm64-v8a". */
		FString TargetAbi;

		/** Host toolchain provenance (wrapper version string). */
		FString CompilerVersion;

		/** Vendor compiler plugin api/sdk versions. */
		FString CompilerPluginVersion;

		/** LiteRT runtime version the variant requires on device. */
		FString RuntimeCompatibilityVersion;

		/** Hash of the plain .tflite this variant was compiled from. */
		FSHAHash SourceTfliteHash;

		/** Hash of the canonical compile-request descriptor (see HashCompileOptions). */
		FSHAHash CompileOptionsHash;

		/** Hash of the variant bytes. */
		FSHAHash PayloadHash;
	};

	FArchive& operator<<(FArchive& Ar, FAotVariantManifest& Manifest);

	/**
	 * One ahead-of-time-compiled variant of the model, targeting a specific SoC.
	 */
	struct FAotVariant
	{
		FAotVariantManifest Manifest;

		/** AOT .tflite (vendor bytecode embedded as DISPATCH_OP). */
		TConstArrayView64<uint8> Bytes;
	};

	/** Hash used for every manifest hash field. */
	FSHAHash HashModelBytes(TConstArrayView64<uint8> Bytes);

	/**
	 * Hash of the canonical compile-request descriptor for FAotVariantManifest::CompileOptionsHash.
	 * Cook computes it from ITS OWN request (never trusted from the wrapper); resolve recomputes the
	 * expected value from the same inputs, so a variant compiled under different options mismatches.
	 */
	FSHAHash HashCompileOptions(const FString& VendorManufacturer, const FString& CanonicalSocModel);

	/**
	 * Cooked model-data blob.
	 */
	struct FModelData
	{
		static constexpr uint32 FormatMagic = uint32('L') | (uint32('R') << 8) | (uint32('T') << 16) | (uint32('0') << 24);
		static constexpr int32 FormatVersion = 1;

		static constexpr uint32 MaxAotVariants = 64;

		static bool IsTflite(TConstArrayView64<uint8> Payload);

		[[nodiscard]] bool Store(TArray64<uint8>& OutData) const;

		[[nodiscard]] bool Load(TConstArrayView64<uint8> Data);

		/** Cheap header/format check. */
		static bool IsCompatible(TConstArrayView64<uint8> Data);

		/** Plain .tflite payload (view). */
		TConstArrayView64<uint8> FileData;

		/** AOT variants (views). */
		TArray<FAotVariant> AotVariants;

		/** The model demands an AOT variant, no silent fall back to plain/JIT. */
		bool bRequireAot = false;
	};
}
