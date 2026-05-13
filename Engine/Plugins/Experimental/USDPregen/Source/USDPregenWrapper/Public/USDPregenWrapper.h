// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include "USDMemory.h"
#include "UsdWrappers/ForwardDeclarations.h"
#include "UsdWrappers/SdfPath.h"

#include <memory>

#if USE_USD_SDK

#include "UsdPregen/pregen.h"

PREGEN_NAMESPACE_OPEN_SCOPE

	class StorageInterface;
	using StorageInterfaceRefPtr = std::shared_ptr<StorageInterface>;
	using StorageInterfaceWeakPtr = std::weak_ptr<StorageInterface>;

	class SceneTracker;
	using SceneTrackerRefPtr = std::shared_ptr<SceneTracker>;
	using SceneTrackerWeakPtr = std::weak_ptr<SceneTracker>;

	class TargetData;
	using TargetDataRefPtr = std::shared_ptr<TargetData>;
	using TargetDataWeakPtr = std::weak_ptr<TargetData>;

PREGEN_NAMESPACE_CLOSE_SCOPE

#endif // USE_USD_SDK

namespace UE
{
	namespace UsdPregen
	{
		template<typename PtrType>
		class FSceneTrackerBase;

#if USE_USD_SDK
		using FSceneTracker = FSceneTrackerBase<PREGEN_NS::SceneTrackerRefPtr>;
		using FSceneTrackerWeak = FSceneTrackerBase<PREGEN_NS::SceneTrackerWeakPtr>;
#else
		using FSceneTracker = FSceneTrackerBase<FDummyRefPtrType>;
		using FSceneTrackerWeak = FSceneTrackerBase<FDummyWeakPtrType>;
#endif

		enum class EDiscoveryMode : uint8
		{
			AllPermutations,
			ComposedPermutationOnly
		};

		enum class EVersionFallbackMode : uint8
		{
			None,
			LayerStackFilesAndTimestamps,
			ResolvedLayerStackFilesAndTimestamps
		};

		enum class EIdentifierFallbackMode : uint8
		{
			None,
			FirstDirectReferenceOrPayload
		};


		struct FDiscoveryOptions
		{
			EDiscoveryMode DiscoveryMode = EDiscoveryMode::AllPermutations;
			FString DiscoveryPluginName;
			FString DefinitionPrefix;
			UE::FSdfPath InitialPath;
			TArray<FString> Purposes;
			TArray<FString> ExcludeVariantSets;
			EIdentifierFallbackMode AssetIdentifierFallback = EIdentifierFallbackMode::None;
			EVersionFallbackMode AssetVersionFallback = EVersionFallbackMode::None;

			USDPREGENWRAPPER_API FDiscoveryOptions(
				const EDiscoveryMode& DiscoveryMode = {},
				const FString& DiscoveryPluginName = {}
			);

			bool operator==(const FDiscoveryOptions& Other) const = default;
		};

		namespace Internal
		{
			// Helpers for std::shared_ptr and std::weak_ptr conversions

			template<typename T, typename = void>
			struct HasLock : std::false_type {};

			template<typename T>
			struct HasLock<T, std::void_t<decltype(std::declval<T>().lock())>> : std::true_type {};

			template<typename T>
			auto ToStrongPtr(const T& Ptr) -> std::enable_if_t<!HasLock<T>::value, T>
			{
				return Ptr;
			}

			template<typename T>
			auto ToStrongPtr(const T& Ptr) -> decltype(Ptr.lock())
			{
				return Ptr.lock();
			}

			template<typename To, typename From>
			To ConvertPtr(From&& Ptr)
			{
				return To{ std::forward<From>(Ptr) };
			}

			template<typename T>
			std::shared_ptr<T> ConvertPtr(const std::weak_ptr<T>& Ptr)
			{
				return Ptr.lock();
			}

		}	// namespace UE::UsdPregen::Internal
	}	// namespace UE::UsdPregen
}	// namespace UE

class USDPregenWrapper
{
public:
	USDPREGENWRAPPER_API static UE::UsdPregen::FSceneTracker CreateSceneTracker(
		const UE::FUsdStage& Stage);

	USDPREGENWRAPPER_API static UE::UsdPregen::FSceneTracker CreateSceneTracker(
		const UE::FUsdStage& Stage,
		const UE::UsdPregen::FDiscoveryOptions& Options);
};