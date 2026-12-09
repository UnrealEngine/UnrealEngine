// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_NNE_RUNTIME_LITERT

#include "Containers/UnrealString.h"
#include "Misc/Optional.h"

#if WITH_NNE_RUNTIME_LITERT_NPU && PLATFORM_ANDROID
struct AAssetManager;
#endif

namespace UE::NNERuntimeLiteRT::Private
{
	struct FNpuVendorIdentity;

	struct FNpuDispatchSetup
	{
		const FNpuVendorIdentity* Vendor = nullptr; // never null once the optional is set; static storage
		FString DeviceSocModel; // canonical, probed once at startup; empty when the SoC properties are missing or disagree
		FString Directory; // handed to LiteRT as its dispatch and compiler-plugin library dir
		bool bJitCompilerPresent = false; // compiler plugin staged; false = AOT-only deployment
	};

	/**
	 * Picks the device's NPU vendor, runs its PrepareDevice and stages the LiteRT shims into a fresh directory.
	 * Unset when this device cannot run the NPU path; the reason is logged.
	 * Must run before the LiteRT environment is created.
	 */
	TOptional<FNpuDispatchSetup> PrepareNpuDispatchDirectory();

#if WITH_NNE_RUNTIME_LITERT_NPU && PLATFORM_ANDROID
	/** Empty if the property does not exist. */
	FString ReadSystemProperty(const char* Name);

	/** Symlinks are removed, never followed; true only if Path no longer exists afterwards. */
	bool RemovePathRecursively(const FString& Path);
	bool EnsureDirectory(const FString& Directory, FString& OutError);
	/** Overwrites DestinationPath with the asset; on failure the file may be left partial. */
	bool CopyAssetToFile(AAssetManager& Manager, const FString& AssetPath, const FString& DestinationPath, FString& OutError);
#endif // WITH_NNE_RUNTIME_LITERT_NPU && PLATFORM_ANDROID
}

#endif // WITH_NNE_RUNTIME_LITERT
