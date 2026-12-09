// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"

#include "NNERuntimeLiteRTModelData.h"

namespace UE::NNERuntimeLiteRT::Private
{
	// What the NPU model instance does with a loaded blob.
	enum class ENpuResolveAction : uint8
	{
		UseAotVariant,
		UseJitPlain,
		Unavailable, // the NPU leaf fails; it never runs the plain model silently
	};

	inline const TCHAR* ToString(ENpuResolveAction Action)
	{
		switch (Action)
		{
		case ENpuResolveAction::UseAotVariant: return TEXT("UseAotVariant");
		case ENpuResolveAction::UseJitPlain:   return TEXT("UseJitPlain");
		default:                               return TEXT("Unavailable");
		}
	}

	// Must equal the litert_version reported by the LiteRtAot.dll wrapper.
	inline constexpr const TCHAR* LiteRTRuntimeCompatibilityVersion = TEXT("2.1.5");

	struct FNpuResolveInputs
	{
		FString DeviceSocModel; // canonical; empty if unknown
		FString VendorTag; // diagnostics only

		// Matched exactly against the variant manifest.
		FString VendorManufacturer;
		FString TargetPlatform;
		FString TargetAbi;
		FString RuntimeVersion;

		bool bVendorSupportsJit = false;
		bool bJitLibsPresent = false;
	};

	struct FNpuResolveResult
	{
		ENpuResolveAction Action = ENpuResolveAction::Unavailable;
		int32 VariantIndex = INDEX_NONE; // valid only for UseAotVariant
		FString Reason; // always set; single-line diagnostic
	};

	// Pure function (no LiteRT calls). The match key is the canonical SoC.
	// UseAotVariant: exactly one variant matches the device SoC and passes the manifest checks; 2+ matches = no match.
	// UseJitPlain: no variant selected and JIT is permitted (!bRequireAot, vendor can JIT, JIT libraries present).
	// Unavailable: anything else; Reason says why.
	FNpuResolveResult ResolveNpuPayload(const FModelData& ModelData, const FNpuResolveInputs& Inputs);

	// Canonical SoC shared by every usable candidate; empty if none remain or they disagree.
	// Empty and "unknown" (Android Build.UNKNOWN) candidates are skipped.
	FString ReconcileDeviceSoc(TConstArrayView<FString> RawCandidates);
}
