// Copyright Epic Games, Inc. All Rights Reserved.

#include "UsdPregenWrappers/StorageInterface.h"

#include "UsdPregenWrappers/ExtAssetDefinition.h"
#include "UsdPregenWrappers/Manifest.h"
#include "UsdPregenWrappers/ManifestTypes.h"
#include "UsdPregenWrappers/Target.h"

#include "USDMemory.h"

#if USE_USD_SDK
#include "UsdPregen/extAssetDefinition.h"
#include "UsdPregen/manifest.h"
#include "UsdPregen/manifestTypes.h"
#include "UsdPregen/storageInterface.h"
#endif	  // #if USE_USD_SDK

namespace UE::UsdPregen
{
	namespace Internal
	{
		template<typename PtrType>
		class FStorageInterfaceImpl
		{
		public:
			FStorageInterfaceImpl() = default;

			explicit FStorageInterfaceImpl(const PtrType& InStorage)
				: PregenStorage(InStorage)
			{
			}

			explicit FStorageInterfaceImpl(PtrType&& InStorage)
				: PregenStorage(MoveTemp(InStorage))
			{
			}

			PtrType& GetInner()
			{
				return PregenStorage.Get();
			}

			const PtrType& GetInner() const
			{
				return PregenStorage.Get();
			}

		private:
			TUsdStore<PtrType> PregenStorage;
		};
	}	 // namespace Internal

	template<typename PtrType>
	FStorageInterfaceBase<PtrType>::FStorageInterfaceBase()
	{
		FScopedUnrealAllocs UnrealAllocs;
		Impl = MakeUnique<Internal::FStorageInterfaceImpl<PtrType>>();
	}

	template<typename PtrType>
	FStorageInterfaceBase<PtrType>::FStorageInterfaceBase(const FStorageInterface& Other)
	{
		FScopedUnrealAllocs UnrealAllocs;
		Impl = MakeUnique<Internal::FStorageInterfaceImpl<PtrType>>(
			Internal::ConvertPtr<PtrType>(Other.Impl->GetInner())
		);
	}

	template<typename PtrType>
	FStorageInterfaceBase<PtrType>::FStorageInterfaceBase(FStorageInterface&& Other)
	{
		FScopedUnrealAllocs UnrealAllocs;
		Impl = MakeUnique<Internal::FStorageInterfaceImpl<PtrType>>(
			Internal::ConvertPtr<PtrType>(MoveTemp(Other.Impl->GetInner()))
		);
	}

	template<typename PtrType>
	FStorageInterfaceBase<PtrType>::FStorageInterfaceBase(const FStorageInterfaceWeak& Other)
	{
		FScopedUnrealAllocs UnrealAllocs;
		Impl = MakeUnique<Internal::FStorageInterfaceImpl<PtrType>>(
			Internal::ConvertPtr<PtrType>(Other.Impl->GetInner())
		);
	}

	template<typename PtrType>
	FStorageInterfaceBase<PtrType>::FStorageInterfaceBase(FStorageInterfaceWeak&& Other)
	{
		FScopedUnrealAllocs UnrealAllocs;
		Impl = MakeUnique<Internal::FStorageInterfaceImpl<PtrType>>(
			Internal::ConvertPtr<PtrType>(MoveTemp(Other.Impl->GetInner()))
		);
	}

	template<typename PtrType>
	FStorageInterfaceBase<PtrType>& FStorageInterfaceBase<PtrType>::operator=(const FStorageInterface& Other)
	{
		FScopedUnrealAllocs UnrealAllocs;
		Impl = MakeUnique<Internal::FStorageInterfaceImpl<PtrType>>(
			Internal::ConvertPtr<PtrType>(Other.Impl->GetInner())
		);
		return *this;
	}

	template<typename PtrType>
	FStorageInterfaceBase<PtrType>& FStorageInterfaceBase<PtrType>::operator=(FStorageInterface&& Other)
	{
		FScopedUnrealAllocs UnrealAllocs;
		Impl = MakeUnique<Internal::FStorageInterfaceImpl<PtrType>>(
			Internal::ConvertPtr<PtrType>(MoveTemp(Other.Impl->GetInner()))
		);
		return *this;
	}

	template<typename PtrType>
	FStorageInterfaceBase<PtrType>& FStorageInterfaceBase<PtrType>::operator=(const FStorageInterfaceWeak& Other)
	{
		FScopedUnrealAllocs UnrealAllocs;
		Impl = MakeUnique<Internal::FStorageInterfaceImpl<PtrType>>(
			Internal::ConvertPtr<PtrType>(Other.Impl->GetInner())
		);
		return *this;
	}

	template<typename PtrType>
	FStorageInterfaceBase<PtrType>& FStorageInterfaceBase<PtrType>::operator=(FStorageInterfaceWeak&& Other)
	{
		FScopedUnrealAllocs UnrealAllocs;
		Impl = MakeUnique<Internal::FStorageInterfaceImpl<PtrType>>(
			Internal::ConvertPtr<PtrType>(MoveTemp(Other.Impl->GetInner()))
		);
		return *this;
	}

	template<typename PtrType>
	FStorageInterfaceBase<PtrType>::~FStorageInterfaceBase()
	{
		FScopedUnrealAllocs UnrealAllocs;
		Impl.Reset();
	}

	template<typename PtrType>
	FStorageInterfaceBase<PtrType>::operator bool() const
	{
#if USE_USD_SDK
		return static_cast<bool>(Internal::ToStrongPtr(Impl->GetInner()));
#else
		return false;
#endif	  // #if USE_USD_SDK
	}

	template<typename PtrType>
	template<typename OtherPtrType>
	bool FStorageInterfaceBase<PtrType>::operator==(const FStorageInterfaceBase<OtherPtrType>& Other) const
	{
#if USE_USD_SDK
		return Internal::ToStrongPtr(Impl->GetInner()) == Internal::ToStrongPtr(Other.Impl->GetInner());
#else
		return false;
#endif	  // #if USE_USD_SDK
	}

	template USDPREGENWRAPPER_API bool FStorageInterface::operator==(const FStorageInterface& Other) const;
	template USDPREGENWRAPPER_API bool FStorageInterface::operator==(const FStorageInterfaceWeak& Other) const;
	template USDPREGENWRAPPER_API bool FStorageInterfaceWeak::operator==(const FStorageInterface& Other) const;
	template USDPREGENWRAPPER_API bool FStorageInterfaceWeak::operator==(const FStorageInterfaceWeak& Other) const;

#if USE_USD_SDK
	template<typename PtrType>
	FStorageInterfaceBase<PtrType>::FStorageInterfaceBase(const PREGEN_NS::StorageInterfaceRefPtr& InStorage)
	{
		FScopedUnrealAllocs UnrealAllocs;
		Impl = MakeUnique<Internal::FStorageInterfaceImpl<PtrType>>(
			Internal::ConvertPtr<PtrType>(InStorage)
		);
	}

	template<typename PtrType>
	FStorageInterfaceBase<PtrType>::FStorageInterfaceBase(PREGEN_NS::StorageInterfaceRefPtr&& InStorage)
	{
		FScopedUnrealAllocs UnrealAllocs;
		Impl = MakeUnique<Internal::FStorageInterfaceImpl<PtrType>>(
			Internal::ConvertPtr<PtrType>(MoveTemp(InStorage))
		);
	}

	template<typename PtrType>
	FStorageInterfaceBase<PtrType>::FStorageInterfaceBase(const PREGEN_NS::StorageInterfaceWeakPtr& InStorage)
	{
		FScopedUnrealAllocs UnrealAllocs;
		Impl = MakeUnique<Internal::FStorageInterfaceImpl<PtrType>>(
			Internal::ConvertPtr<PtrType>(InStorage)
		);
	}

	template<typename PtrType>
	FStorageInterfaceBase<PtrType>::FStorageInterfaceBase(PREGEN_NS::StorageInterfaceWeakPtr&& InStorage)
	{
		FScopedUnrealAllocs UnrealAllocs;
		Impl = MakeUnique<Internal::FStorageInterfaceImpl<PtrType>>(
			Internal::ConvertPtr<PtrType>(MoveTemp(InStorage))
		);
	}

	template<typename PtrType>
	FStorageInterfaceBase<PtrType>::operator PtrType& ()
	{
		return Impl->GetInner();
	}

	template<typename PtrType>
	FStorageInterfaceBase<PtrType>::operator const PtrType& () const
	{
		return Impl->GetInner();
	}

	template<typename PtrType>
	FStorageInterfaceBase<PtrType>::operator PREGEN_NS::StorageInterfaceRefPtr() const
	{
		return Internal::ToStrongPtr(Impl->GetInner());
	}

	template<typename PtrType>
	FStorageInterfaceBase<PtrType>::operator PREGEN_NS::StorageInterfaceWeakPtr() const
	{
		if constexpr (std::is_same_v<PtrType, PREGEN_NS::StorageInterfaceWeakPtr>)
		{
			return Impl->GetInner();
		}
		else
		{
			return PREGEN_NS::StorageInterfaceWeakPtr{ Impl->GetInner() };
		}
	}
#endif	  // #if USE_USD_SDK

	template<typename PtrType>
	bool FStorageInterfaceBase<PtrType>::IsValid() const
	{
#if USE_USD_SDK
		return static_cast<bool>(Internal::ToStrongPtr(Impl->GetInner()));
#else
		return false;
#endif	  // #if USE_USD_SDK
	}

	template<typename PtrType>
	FManifestLoadResult FStorageInterfaceBase<PtrType>::LoadManifestPayload(const FTargetUid& TargetUid) const
	{
#if USE_USD_SDK
		if (PREGEN_NS::StorageInterfaceRefPtr Ptr = Internal::ToStrongPtr(Impl->GetInner()))
		{
			return FManifestLoadResult{ Ptr->LoadManifestPayload(TargetUid) };
		}
#endif	  // #if USE_USD_SDK

		return FManifestLoadResult{};
	}

	template<typename PtrType>
	FManifestSaveResult FStorageInterfaceBase<PtrType>::StoreManifestPayload(
		const FTargetUid& TargetUid,
		const FManifestPayload& Payload
	) const
	{
#if USE_USD_SDK
		if (PREGEN_NS::StorageInterfaceRefPtr Ptr = Internal::ToStrongPtr(Impl->GetInner()))
		{
			return FManifestSaveResult{ Ptr->StoreManifestPayload(TargetUid, Payload) };
		}
#endif	  // #if USE_USD_SDK

		return FManifestSaveResult{};
	}

	template<typename PtrType>
	FManifestSaveResult FStorageInterfaceBase<PtrType>::PersistManifestPayload(const FTargetUid& TargetUid) const
	{
#if USE_USD_SDK
		if (PREGEN_NS::StorageInterfaceRefPtr Ptr = Internal::ToStrongPtr(Impl->GetInner()))
		{
			return FManifestSaveResult{ Ptr->PersistManifestPayload(TargetUid) };
		}
#endif	  // #if USE_USD_SDK

		return FManifestSaveResult{};
	}

	template<typename PtrType>
	FManifestPayload FStorageInterfaceBase<PtrType>::SerializeManifest(const FManifest& Manifest) const
	{
#if USE_USD_SDK
		if (PREGEN_NS::StorageInterfaceRefPtr Ptr = Internal::ToStrongPtr(Impl->GetInner()))
		{
			return FManifestPayload{ Ptr->SerializeManifest(Manifest) };
		}
#endif	  // #if USE_USD_SDK

		return FManifestPayload{};
	}

	template<typename PtrType>
	FManifest FStorageInterfaceBase<PtrType>::DeserializeManifestPayload(const FManifestPayload& Payload) const
	{
#if USE_USD_SDK
		if (PREGEN_NS::StorageInterfaceRefPtr Ptr = Internal::ToStrongPtr(Impl->GetInner()))
		{
			return FManifest{ Ptr->DeserializeManifestPayload(Payload) };
		}
#endif	  // #if USE_USD_SDK

		return FManifest{};
	}

	template<typename PtrType>
	FString FStorageInterfaceBase<PtrType>::GetNameForUAsset(
		const FTargetUid& TargetUid,
		const TArray<FExtAssetDefinition>& Definitions,
		const FString& AssetType
	) const
	{
#if USE_USD_SDK
		if (PREGEN_NS::StorageInterfaceRefPtr Ptr = Internal::ToStrongPtr(Impl->GetInner()))
		{
			FScopedUsdAllocs UsdAllocs;

			std::vector<const PREGEN_NS::ExtAssetDefinition*> NativeDefinitions;
			NativeDefinitions.reserve(Definitions.Num());

			for (const FExtAssetDefinition& Definition : Definitions)
			{
				if (const PREGEN_NS::ExtAssetDefinition* NativeDefinition = Definition)
				{
					NativeDefinitions.push_back(NativeDefinition);
				}
			}

			return UTF8_TO_TCHAR(
				Ptr->GetNameForUAsset(
					TargetUid,
					NativeDefinitions,
					TCHAR_TO_UTF8(*AssetType)
				).c_str()
			);
		}
#endif	  // #if USE_USD_SDK

		return FString{};
	}

	template<typename PtrType>
	FString FStorageInterfaceBase<PtrType>::GetPackageSubPathForUAsset(
		const FTargetUid& TargetUid,
		const TArray<FExtAssetDefinition>& Definitions,
		const FString& AssetType
	) const
	{
#if USE_USD_SDK
		if (PREGEN_NS::StorageInterfaceRefPtr Ptr = Internal::ToStrongPtr(Impl->GetInner()))
		{
			FScopedUsdAllocs UsdAllocs;

			std::vector<const PREGEN_NS::ExtAssetDefinition*> NativeDefinitions;
			NativeDefinitions.reserve(Definitions.Num());

			for (const FExtAssetDefinition& Definition : Definitions)
			{
				if (const PREGEN_NS::ExtAssetDefinition* NativeDefinition = Definition)
				{
					NativeDefinitions.push_back(NativeDefinition);
				}
			}

			return UTF8_TO_TCHAR(
				Ptr->GetPackageSubPathForUAsset(
					TargetUid,
					NativeDefinitions,
					TCHAR_TO_UTF8(*AssetType)
				).c_str()
			);
		}
#endif	  // #if USE_USD_SDK

		return FString{};
	}

	template<typename PtrType>
	FString FStorageInterfaceBase<PtrType>::GetPathForManifest(const FTargetUid& TargetUid) const
	{
#if USE_USD_SDK
		if (PREGEN_NS::StorageInterfaceRefPtr Ptr = Internal::ToStrongPtr(Impl->GetInner()))
		{
			FScopedUsdAllocs UsdAllocs;
			return UTF8_TO_TCHAR(Ptr->GetPathForManifest(TargetUid).c_str());
		}
#endif	  // #if USE_USD_SDK

		return FString{};
	}

#if USE_USD_SDK
	template class FStorageInterfaceBase<PREGEN_NS::StorageInterfaceRefPtr>;
	template class FStorageInterfaceBase<PREGEN_NS::StorageInterfaceWeakPtr>;
#else
	template class FStorageInterfaceBase<FDummyRefPtrType>;
	template class FStorageInterfaceBase<FDummyWeakPtrType>;
#endif	  // #if USE_USD_SDK
}	 // namespace UE::UsdPregen