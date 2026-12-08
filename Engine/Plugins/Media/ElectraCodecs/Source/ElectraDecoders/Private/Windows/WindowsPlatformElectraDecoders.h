// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"

class IElectraCodecRegistry;

class FPlatformElectraDecodersWindows
{
public:
	static void Startup();
	static void Shutdown();
	static void RegisterWithCodecFactory(IElectraCodecRegistry* InCodecFactoryToRegisterWith);

	enum class EDecoderTransformType
	{
		H_264,
		H_265,
		AAC
	};
	static bool IsDecoderTransformAvailable(EDecoderTransformType InDecoderTransformType);
};

using FPlatformElectraDecoders = FPlatformElectraDecodersWindows;
