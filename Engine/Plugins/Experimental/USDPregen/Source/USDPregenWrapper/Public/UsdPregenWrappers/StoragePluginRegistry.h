// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "USDPregenWrapper.h"
#include "UsdPregenWrappers/StorageInterface.h"

#define UE_API USDPREGENWRAPPER_API

#if USE_USD_SDK
namespace PREGEN_NS
{
	class StoragePluginRegistry;
}
#endif	  // #if USE_USD_SDK

namespace UE::UsdPregen
{
	class IStorageInterface;

	using FCreateStorageInterfaceFunction =
		TFunction<TSharedRef<IStorageInterface, ESPMode::ThreadSafe>(const FPregenStoragePluginOptions& Options)>;

	class FStoragePluginRegistry
	{
	public:
		UE_API FStoragePluginRegistry() = default;

#if USE_USD_SDK
		UE_API explicit FStoragePluginRegistry(PREGEN_NS::StoragePluginRegistry* InRegistry);

		UE_API operator PREGEN_NS::StoragePluginRegistry* ();
		UE_API operator const PREGEN_NS::StoragePluginRegistry* () const;
#endif	  // #if USE_USD_SDK

	public:
		UE_API static FStoragePluginRegistry GetInstance();

		UE_API bool RegisterFactory(
			const FString& Name,
			FCreateStorageInterfaceFunction Factory
		);

		UE_API FStorageInterface Create(
			const FPregenStoragePluginOptions& Options
		) const;

#if USE_USD_SDK
	private:
		PREGEN_NS::StoragePluginRegistry* PregenRegistry = nullptr;
#endif	  // #if USE_USD_SDK
	};
}	 // namespace UE::UsdPregen

#undef UE_API
