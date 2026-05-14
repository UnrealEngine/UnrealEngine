// Copyright Epic Games, Inc. All Rights Reserved.

#include "UsdPregenWrappers/StoragePluginRegistry.h"

#include "UsdPregenWrappers/IStorageInterface.h"
#include "UsdPregenWrappers/StorageInterfaceAdapter.h"

#include "USDMemory.h"

#if USE_USD_SDK
#include "UsdPregen/storageInterface.h"
#include "UsdPregen/storagePluginOptions.h"
#include "UsdPregen/storagePluginRegistry.h"
#endif	  // #if USE_USD_SDK

namespace UE::UsdPregen
{
#if USE_USD_SDK
	namespace
	{
		PREGEN_NS::StoragePluginOptions ToNativeOptions(const FPregenStoragePluginOptions& Options)
		{
			PREGEN_NS::StoragePluginOptions NativeOptions;
			NativeOptions.pluginName = TCHAR_TO_UTF8(*Options.PluginName);
			NativeOptions.manifestDir = TCHAR_TO_UTF8(*Options.ManifestDir);
			NativeOptions.packageSubPathTemplate = TCHAR_TO_UTF8(*Options.PackageSubPathTemplate);
			return NativeOptions;
		}

		FPregenStoragePluginOptions ToWrappedOptions(const PREGEN_NS::StoragePluginOptions& NativeOptions)
		{
			FPregenStoragePluginOptions Options;
			Options.PluginName = UTF8_TO_TCHAR(NativeOptions.pluginName.c_str());
			Options.ManifestDir = UTF8_TO_TCHAR(NativeOptions.manifestDir.c_str());
			Options.PackageSubPathTemplate = UTF8_TO_TCHAR(NativeOptions.packageSubPathTemplate.c_str());
			return Options;
		}
	}

	FStoragePluginRegistry::FStoragePluginRegistry(PREGEN_NS::StoragePluginRegistry* InRegistry)
		: PregenRegistry(InRegistry)
	{
	}

	FStoragePluginRegistry::operator PREGEN_NS::StoragePluginRegistry* ()
	{
		return PregenRegistry;
	}

	FStoragePluginRegistry::operator const PREGEN_NS::StoragePluginRegistry* () const
	{
		return PregenRegistry;
	}
#endif	  // #if USE_USD_SDK

	// static
	FStoragePluginRegistry FStoragePluginRegistry::GetInstance()
	{
#if USE_USD_SDK
		FScopedUsdAllocs UsdAllocs;
		return FStoragePluginRegistry{ &PREGEN_NS::StoragePluginRegistry::GetInstance() };
#else
		return FStoragePluginRegistry{};
#endif	  // #if USE_USD_SDK
	}

	bool FStoragePluginRegistry::RegisterFactory(
		const FString& Name,
		FCreateStorageInterfaceFunction Factory
	)
	{
#if USE_USD_SDK
		if (!PregenRegistry)
		{
			return false;
		}

		FScopedUsdAllocs UsdAllocs;

		TSharedRef<FCreateStorageInterfaceFunction, ESPMode::ThreadSafe> SharedFactory =
			MakeShared<FCreateStorageInterfaceFunction, ESPMode::ThreadSafe>(MoveTemp(Factory));

		return PregenRegistry->RegisterFactory(
			TCHAR_TO_UTF8(*Name),
			[SharedFactory](const PREGEN_NS::StoragePluginOptions& NativeOptions) -> PREGEN_NS::StorageInterface*
			{
				// The native registry invokes us with native-allocator
				// scope; flip back to Unreal allocs while we run the
				// user's factory and build the adapter wrapper, then
				// switch back to native to return the raw pointer.
				TSharedRef<IStorageInterface, ESPMode::ThreadSafe> StorageInterface = [&]()
					{
						FScopedUnrealAllocs UnrealAllocs;
						return (*SharedFactory)(ToWrappedOptions(NativeOptions));
					}();
				FScopedUsdAllocs UsdAllocs;
				return new FStorageInterfaceAdapter{ StorageInterface };
			}
		);
#else
		return false;
#endif	  // #if USE_USD_SDK
	}

	FStorageInterface FStoragePluginRegistry::Create(
		const FPregenStoragePluginOptions& Options
	) const
	{
#if USE_USD_SDK
		if (!PregenRegistry)
		{
			return FStorageInterface{};
		}

		FScopedUsdAllocs UsdAllocs;
		return FStorageInterface{ PregenRegistry->Create(ToNativeOptions(Options)) };
#else
		return FStorageInterface{};
#endif	  // #if USE_USD_SDK
	}
}	 // namespace UE::UsdPregen
