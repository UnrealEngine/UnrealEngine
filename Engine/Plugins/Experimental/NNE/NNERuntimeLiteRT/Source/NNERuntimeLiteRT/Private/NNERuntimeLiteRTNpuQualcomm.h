// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_NNE_LITERT_NPU_QUALCOMM

#include "NNERuntimeLiteRTNpuVendor.h"

namespace UE::NNERuntimeLiteRT::Private
{
	/** One row of the staged support table: a canonical SoC model and the Hexagon architecture that serves it. */
	struct FQualcommSoc
	{
		const TCHAR* Model; // canonical tag, upper-case, as produced by CanonicalizeSocModel
		int32 HexagonArch; // QNN DspArch number, e.g. 73 for libQnnHtpV73Skel.so
	};

	extern const FNpuVendorIdentity GQualcommVendorIdentity;

#if WITH_NNE_RUNTIME_LITERT_NPU && PLATFORM_ANDROID
	bool IsQualcommSoc();

	extern const FNpuVendor GQualcommVendor;
#endif // WITH_NNE_RUNTIME_LITERT_NPU && PLATFORM_ANDROID
}

#endif // WITH_NNE_LITERT_NPU_QUALCOMM
