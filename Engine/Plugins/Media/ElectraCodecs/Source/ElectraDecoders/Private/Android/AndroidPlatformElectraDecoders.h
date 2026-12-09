// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"

class IElectraCodecRegistry;

namespace Electra
{
	struct FCodecTypeFormat;
}

class FPlatformElectraDecodersAndroid
{
public:
	/**
	 * Applies CPU-YUV output restrictions to factory selection; returns true when that mode is disabled.
	 * bSupportsCpuYuvOutput describes the calling decoder implementation. Unknown format details are checked at creation.
	 */
	static bool IsOutputFormatSupported(const Electra::FCodecTypeFormat& InCodecFormat, bool bSupportsCpuYuvOutput);

	static void Startup();
	static void Shutdown();
	static void RegisterWithCodecFactory(IElectraCodecRegistry* InCodecFactoryToRegisterWith);
};

using FPlatformElectraDecoders = FPlatformElectraDecodersAndroid;
