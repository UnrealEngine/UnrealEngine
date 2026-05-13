// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "USDPregenWrapper.h"

#include "Templates/UniquePtr.h"

#define UE_API USDPREGENWRAPPER_API

#if USE_USD_SDK
namespace PREGEN_NS
{
	class StorageInterface;

	using StorageInterfaceRefPtr = std::shared_ptr<StorageInterface>;
	using StorageInterfaceWeakPtr = std::weak_ptr<StorageInterface>;
}
#endif	  // #if USE_USD_SDK

namespace UE::UsdPregen
{
	struct FManifestPayload;
	struct FManifestLoadResult;
	struct FManifestSaveResult;

	class FExtAssetDefinition;
	class FManifest;
	class FTargetUid;

	namespace Internal
	{
		template<typename PtrType>
		class FStorageInterfaceImpl;
	}

	template<typename PtrType>
	class FStorageInterfaceBase;

#if USE_USD_SDK
	using FStorageInterface = FStorageInterfaceBase<PREGEN_NS::StorageInterfaceRefPtr>;
	using FStorageInterfaceWeak = FStorageInterfaceBase<PREGEN_NS::StorageInterfaceWeakPtr>;
#else
	using FStorageInterface = FStorageInterfaceBase<FDummyRefPtrType>;
	using FStorageInterfaceWeak = FStorageInterfaceBase<FDummyWeakPtrType>;
#endif	  // #if USE_USD_SDK

	template<typename PtrType>
	class FStorageInterfaceBase
	{
	public:
		UE_API FStorageInterfaceBase();

		UE_API FStorageInterfaceBase(const FStorageInterface& Other);
		UE_API FStorageInterfaceBase(FStorageInterface&& Other);
		UE_API FStorageInterfaceBase(const FStorageInterfaceWeak& Other);
		UE_API FStorageInterfaceBase(FStorageInterfaceWeak&& Other);

		UE_API FStorageInterfaceBase& operator=(const FStorageInterface& Other);
		UE_API FStorageInterfaceBase& operator=(FStorageInterface&& Other);
		UE_API FStorageInterfaceBase& operator=(const FStorageInterfaceWeak& Other);
		UE_API FStorageInterfaceBase& operator=(FStorageInterfaceWeak&& Other);

		UE_API ~FStorageInterfaceBase();

		UE_API explicit operator bool() const;

		template<typename OtherPtrType>
		UE_API bool operator==(const FStorageInterfaceBase<OtherPtrType>& Other) const;

#if USE_USD_SDK
		UE_API explicit FStorageInterfaceBase(const PREGEN_NS::StorageInterfaceRefPtr& InStorage);
		UE_API explicit FStorageInterfaceBase(PREGEN_NS::StorageInterfaceRefPtr&& InStorage);
		UE_API explicit FStorageInterfaceBase(const PREGEN_NS::StorageInterfaceWeakPtr& InStorage);
		UE_API explicit FStorageInterfaceBase(PREGEN_NS::StorageInterfaceWeakPtr&& InStorage);

		UE_API operator PtrType& ();
		UE_API operator const PtrType& () const;

		UE_API operator PREGEN_NS::StorageInterfaceRefPtr() const;
		UE_API operator PREGEN_NS::StorageInterfaceWeakPtr() const;
#endif	  // #if USE_USD_SDK

	public:
		UE_API bool IsValid() const;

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

		UE_API FString GetPathForManifest(const FTargetUid& TargetUid) const;

	private:
		friend FStorageInterface;
		friend FStorageInterfaceWeak;

		TUniquePtr<Internal::FStorageInterfaceImpl<PtrType>> Impl;
	};
}	 // namespace UE::UsdPregen

#undef UE_API