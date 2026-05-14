// Copyright Epic Games, Inc. All Rights Reserved.

#include "UsdPregenWrappers/StoragePluginRegistry.h"

#include "UsdPregenWrappers/IStorageInterface.h"
#include "UsdPregenWrappers/StorageInterfaceAdapter.h"

#include "USDMemory.h"

#if USE_USD_SDK
#include "UsdPregen/storageInterface.h"
#include "UsdPregen/storageOptions.h"
#include "UsdPregen/storagePluginRegistry.h"
#endif	  // #if USE_USD_SDK

namespace UE::UsdPregen
{
#if USE_USD_SDK
	namespace
	{
		PREGEN_NS::StorageOptions ToNativeOptions(const FPregenStorageOptions& Options)
		{
			PREGEN_NS::StorageOptions NativeOptions;
			NativeOptions.storagePluginName = TCHAR_TO_UTF8(*Options.StoragePluginName);
			NativeOptions.manifestDir = TCHAR_TO_UTF8(*Options.ManifestDir);
			NativeOptions.packageSubPathTemplate = TCHAR_TO_UTF8(*Options.PackageSubPathTemplate);
			return NativeOptions;
		}

		FPregenStorageOptions ToWrappedOptions(const PREGEN_NS::StorageOptions& NativeOptions)
		{
			FPregenStorageOptions Options;
			Options.StoragePluginName = UTF8_TO_TCHAR(NativeOptions.storagePluginName.c_str());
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
			[SharedFactory](const PREGEN_NS::StorageOptions& NativeOptions) -> PREGEN_NS::StorageInterface*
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
		const FPregenStorageOptions& Options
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
