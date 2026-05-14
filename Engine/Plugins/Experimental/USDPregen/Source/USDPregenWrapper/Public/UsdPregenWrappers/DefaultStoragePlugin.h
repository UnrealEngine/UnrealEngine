// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "USDPregenWrapper.h"

#include "Templates/UniquePtr.h"

#define UE_API USDPREGENWRAPPER_API

#if USE_USD_SDK
namespace PREGEN_NS
{
	class DefaultStoragePlugin;

	using DefaultStoragePluginRefPtr = std::shared_ptr<DefaultStoragePlugin>;
}
#endif	  // #if USE_USD_SDK

namespace UE::UsdPregen
{
	namespace Internal
	{
		template<typename PtrType>
		class FDefaultStoragePluginImpl;
	}

	struct FManifestPayload;
	struct FManifestLoadResult;
	struct FManifestSaveResult;

	class FExtAssetDefinition;
	class FManifest;
	class FTargetUid;

	template<typename PtrType>
	class FDefaultStoragePluginBase;

#if USE_USD_SDK
	using FDefaultStoragePlugin = FDefaultStoragePluginBase<PREGEN_NS::DefaultStoragePluginRefPtr>;
#else
	using FDefaultStoragePlugin = FDefaultStoragePluginBase<FDummyRefPtrType>;
#endif	  // #if USE_USD_SDK

	template<typename PtrType>
	class FDefaultStoragePluginBase
	{
	public:
		UE_API FDefaultStoragePluginBase();

		UE_API explicit FDefaultStoragePluginBase(const FPregenStoragePluginOptions& Options);

		UE_API FDefaultStoragePluginBase(const FDefaultStoragePlugin& Other);
		UE_API FDefaultStoragePluginBase(FDefaultStoragePlugin&& Other);

		UE_API FDefaultStoragePluginBase& operator=(const FDefaultStoragePlugin& Other);
		UE_API FDefaultStoragePluginBase& operator=(FDefaultStoragePlugin&& Other);

		UE_API ~FDefaultStoragePluginBase();

		UE_API explicit operator bool() const;

#if USE_USD_SDK
		UE_API explicit FDefaultStoragePluginBase(const PREGEN_NS::DefaultStoragePluginRefPtr& InPtr);
		UE_API explicit FDefaultStoragePluginBase(PREGEN_NS::DefaultStoragePluginRefPtr&& InPtr);

		UE_API operator PtrType& ();
		UE_API operator const PtrType& () const;

		UE_API operator PREGEN_NS::DefaultStoragePluginRefPtr() const;
#endif	  // #if USE_USD_SDK

	public:
		UE_API FManifestLoadResult LoadManifestPayload(const FTargetUid& TargetUid) const;

		UE_API FManifestSaveResult StoreManifestPayload(
			const FTargetUid& TargetUid,
			const FManifestPayload& Payload
		) const;

		UE_API FManifestSaveResult PersistManifestPayload(const FTargetUid& TargetUid) const;

		UE_API FManifestPayload SerializeManifest(const FManifest& Manifest) const;

		UE_API FManifest DeserializeManifestPayload(const FManifestPayload& Payload) const;

		UE_API FString GetNameForUAsset(
			const FTargetUid& TargetUid,
			const TArray<FExtAssetDefinition>& Definitions,
			const FString& AssetType
		) const;

		UE_API FString GetPackageSubPathForUAsset(
			const FTargetUid& TargetUid,
			const TArray<FExtAssetDefinition>& Definitions,
			const FString& AssetType
		) const;

	private:
		TUniquePtr<Internal::FDefaultStoragePluginImpl<PtrType>> Impl;
	};
}	 // namespace UE::UsdPregen

#undef UE_API