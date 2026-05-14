// Copyright Epic Games, Inc. All Rights Reserved.

#include "UsdPregenWrappers/DefaultStoragePlugin.h"

#include "UsdPregenWrappers/ExtAssetDefinition.h"
#include "UsdPregenWrappers/Manifest.h"
#include "UsdPregenWrappers/ManifestTypes.h"
#include "UsdPregenWrappers/Target.h"

#include "USDMemory.h"

#if USE_USD_SDK
#include "UsdPregen/defaultStoragePlugin.h"
#include "UsdPregen/extAssetDefinition.h"
#include "UsdPregen/manifest.h"
#include "UsdPregen/manifestTypes.h"
#include "UsdPregen/storagePluginOptions.h"
#endif	  // #if USE_USD_SDK

namespace UE::UsdPregen
{
	namespace Internal
	{
		template<typename PtrType>
		class FDefaultStoragePluginImpl
		{
		public:
			FDefaultStoragePluginImpl() = default;

			explicit FDefaultStoragePluginImpl(const PtrType& InPtr)
				: PregenPtr(InPtr)
			{
			}

			explicit FDefaultStoragePluginImpl(PtrType&& InPtr)
				: PregenPtr(MoveTemp(InPtr))
			{
			}

			PtrType& GetInner()
			{
				return PregenPtr.Get();
			}

			const PtrType& GetInner() const
			{
				return PregenPtr.Get();
			}

		private:
			TUsdStore<PtrType> PregenPtr;
		};
	}	 // namespace Internal

	template<typename PtrType>
	FDefaultStoragePluginBase<PtrType>::FDefaultStoragePluginBase()
	{
		FScopedUnrealAllocs UnrealAllocs;
		Impl = MakeUnique<Internal::FDefaultStoragePluginImpl<PtrType>>();
	}

	template<typename PtrType>
	FDefaultStoragePluginBase<PtrType>::FDefaultStoragePluginBase(const FPregenStoragePluginOptions& Options)
	{
#if USE_USD_SDK
		PtrType NativePlugin;
		{
			FScopedUsdAllocs UsdAllocs;
			PREGEN_NS::StoragePluginOptions NativeOptions;
			NativeOptions.manifestDir = TCHAR_TO_UTF8(*Options.ManifestDir);
			NativeOptions.packageSubPathTemplate = TCHAR_TO_UTF8(*Options.PackageSubPathTemplate);
			NativePlugin = PtrType{ new PREGEN_NS::DefaultStoragePlugin{ NativeOptions } };
		}

		FScopedUnrealAllocs UnrealAllocs;
		Impl = MakeUnique<Internal::FDefaultStoragePluginImpl<PtrType>>(MoveTemp(NativePlugin));
#else
		FScopedUnrealAllocs UnrealAllocs;
		Impl = MakeUnique<Internal::FDefaultStoragePluginImpl<PtrType>>();
#endif	  // #if USE_USD_SDK
	}

	template<typename PtrType>
	FDefaultStoragePluginBase<PtrType>::FDefaultStoragePluginBase(const FDefaultStoragePlugin& Other)
	{
		FScopedUnrealAllocs UnrealAllocs;
		Impl = MakeUnique<Internal::FDefaultStoragePluginImpl<PtrType>>(Other.Impl->GetInner());
	}

	template<typename PtrType>
	FDefaultStoragePluginBase<PtrType>::FDefaultStoragePluginBase(FDefaultStoragePlugin&& Other)
	{
		FScopedUnrealAllocs UnrealAllocs;
		Impl = MakeUnique<Internal::FDefaultStoragePluginImpl<PtrType>>(MoveTemp(Other.Impl->GetInner()));
	}

	template<typename PtrType>
	FDefaultStoragePluginBase<PtrType>& FDefaultStoragePluginBase<PtrType>::operator=(const FDefaultStoragePlugin& Other)
	{
		FScopedUnrealAllocs UnrealAllocs;
		Impl = MakeUnique<Internal::FDefaultStoragePluginImpl<PtrType>>(Other.Impl->GetInner());
		return *this;
	}

	template<typename PtrType>
	FDefaultStoragePluginBase<PtrType>& FDefaultStoragePluginBase<PtrType>::operator=(FDefaultStoragePlugin&& Other)
	{
		FScopedUnrealAllocs UnrealAllocs;
		Impl = MakeUnique<Internal::FDefaultStoragePluginImpl<PtrType>>(MoveTemp(Other.Impl->GetInner()));
		return *this;
	}

	template<typename PtrType>
	FDefaultStoragePluginBase<PtrType>::~FDefaultStoragePluginBase()
	{
		FScopedUnrealAllocs UnrealAllocs;
		Impl.Reset();
	}

	template<typename PtrType>
	FDefaultStoragePluginBase<PtrType>::operator bool() const
	{
#if USE_USD_SDK
		return static_cast<bool>(Impl->GetInner());
#else
		return false;
#endif	  // #if USE_USD_SDK
	}

#if USE_USD_SDK
	template<typename PtrType>
	FDefaultStoragePluginBase<PtrType>::FDefaultStoragePluginBase(const PREGEN_NS::DefaultStoragePluginRefPtr& InPtr)
	{
		FScopedUnrealAllocs UnrealAllocs;
		Impl = MakeUnique<Internal::FDefaultStoragePluginImpl<PtrType>>(PtrType{ InPtr });
	}

	template<typename PtrType>
	FDefaultStoragePluginBase<PtrType>::FDefaultStoragePluginBase(PREGEN_NS::DefaultStoragePluginRefPtr&& InPtr)
	{
		FScopedUnrealAllocs UnrealAllocs;
		Impl = MakeUnique<Internal::FDefaultStoragePluginImpl<PtrType>>(PtrType{ MoveTemp(InPtr) });
	}

	template<typename PtrType>
	FDefaultStoragePluginBase<PtrType>::operator PtrType& ()
	{
		return Impl->GetInner();
	}

	template<typename PtrType>
	FDefaultStoragePluginBase<PtrType>::operator const PtrType& () const
	{
		return Impl->GetInner();
	}

	template<typename PtrType>
	FDefaultStoragePluginBase<PtrType>::operator PREGEN_NS::DefaultStoragePluginRefPtr() const
	{
		return Impl->GetInner();
	}
#endif	  // #if USE_USD_SDK

	template<typename PtrType>
	FManifestLoadResult FDefaultStoragePluginBase<PtrType>::LoadManifestPayload(const FTargetUid& TargetUid) const
	{
#if USE_USD_SDK
		if (Impl->GetInner())
		{
			auto NativeResult = [&]()
				{
					FScopedUsdAllocs UsdAllocs;
					return Impl->GetInner()->LoadManifestPayload(TargetUid);
				}();

			return FManifestLoadResult{ NativeResult };
		}
#endif	  // #if USE_USD_SDK

		return FManifestLoadResult{};
	}

	template<typename PtrType>
	FManifestSaveResult FDefaultStoragePluginBase<PtrType>::StoreManifestPayload(
		const FTargetUid& TargetUid,
		const FManifestPayload& Payload
	) const
	{
#if USE_USD_SDK
		if (Impl->GetInner())
		{
			auto NativeResult = [&]()
				{
					FScopedUsdAllocs UsdAllocs;
					return Impl->GetInner()->StoreManifestPayload(TargetUid, Payload);
				}();

			return FManifestSaveResult{ NativeResult };
		}
#endif	  // #if USE_USD_SDK

		return FManifestSaveResult{};
	}

	template<typename PtrType>
	FManifestSaveResult FDefaultStoragePluginBase<PtrType>::PersistManifestPayload(const FTargetUid& TargetUid) const
	{
#if USE_USD_SDK
		if (Impl->GetInner())
		{
			auto NativeResult = [&]()
				{
					FScopedUsdAllocs UsdAllocs;
					return Impl->GetInner()->PersistManifestPayload(TargetUid);
				}();

			return FManifestSaveResult{ NativeResult };
		}
#endif	  // #if USE_USD_SDK

		return FManifestSaveResult{};
	}

	template<typename PtrType>
	FManifestPayload FDefaultStoragePluginBase<PtrType>::SerializeManifest(const FManifest& Manifest) const
	{
#if USE_USD_SDK
		if (Impl->GetInner())
		{
			auto NativeResult = [&]()
				{
					FScopedUsdAllocs UsdAllocs;
					return Impl->GetInner()->SerializeManifest(Manifest);
				}();

			return FManifestPayload{ NativeResult };
		}
#endif	  // #if USE_USD_SDK

		return FManifestPayload{};
	}

	template<typename PtrType>
	FManifest FDefaultStoragePluginBase<PtrType>::DeserializeManifestPayload(const FManifestPayload& Payload) const
	{
#if USE_USD_SDK
		if (Impl->GetInner())
		{
			auto NativeResult = [&]()
				{
					FScopedUsdAllocs UsdAllocs;
					return Impl->GetInner()->DeserializeManifestPayload(Payload);
				}();
			return FManifest{ NativeResult };
		}
#endif	  // #if USE_USD_SDK

		return FManifest{};
	}

	template<typename PtrType>
	FString FDefaultStoragePluginBase<PtrType>::GetNameForUAsset(
		const FTargetUid& TargetUid,
		const TArray<FExtAssetDefinition>& Definitions,
		const FString& AssetType
	) const
	{
#if USE_USD_SDK
		if (Impl->GetInner())
		{
			auto NativeResult = [&]()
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

					return Impl->GetInner()->GetNameForUAsset(
						TargetUid,
						NativeDefinitions,
						TCHAR_TO_UTF8(*AssetType));
				}();

			FScopedUnrealAllocs UnrealAllocs;
			return UTF8_TO_TCHAR(NativeResult.c_str());
		}
#endif	  // #if USE_USD_SDK

		return FString{};
	}

	template<typename PtrType>
	FString FDefaultStoragePluginBase<PtrType>::GetPackageSubPathForUAsset(
		const FTargetUid& TargetUid,
		const TArray<FExtAssetDefinition>& Definitions,
		const FString& AssetType
	) const
	{
#if USE_USD_SDK
		if (Impl->GetInner())
		{
			auto NativeResult = [&]()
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

					return Impl->GetInner()->GetPackageSubPathForUAsset(
						TargetUid,
						NativeDefinitions,
						TCHAR_TO_UTF8(*AssetType));
				}();

			FScopedUnrealAllocs UnrealAllocs;
			return UTF8_TO_TCHAR(NativeResult.c_str());
		}
#endif	  // #if USE_USD_SDK

		return FString{};
	}

#if USE_USD_SDK
	template class FDefaultStoragePluginBase<PREGEN_NS::DefaultStoragePluginRefPtr>;
#else
	template class FDefaultStoragePluginBase<FDummyRefPtrType>;
#endif	  // #if USE_USD_SDK
}	 // namespace UE::UsdPregen