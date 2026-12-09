// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "USDPregenWrapper.h"

#include "USDLog.h"
#include "USDMemory.h"

#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/UsdStage.h"

#include "UsdPregenWrappers/SceneTracker.h"

#define LOCTEXT_NAMESPACE "USDPregenWrapper"

#if USE_USD_SDK

#include "UsdPregen/discoveryOptions.h"
#include "UsdPregen/sceneTracker.h"

#include "USDIncludesStart.h"
#if !USE_USD_MEMORY_MANAGER
#include "pxr/base/arch/memoryOverloads.h"
#endif // USE_USD_MEMORY_MANAGER
#include "pxr/base/tf/token.h"
#include "pxr/usd/sdf/path.h"
#include "USDIncludesEnd.h"

using std::string;
using std::vector;

using namespace pxr;

PREGEN_NAMESPACE_USING_DIRECTIVE

namespace UE::UsdPregen
{
	PREGEN_NS::DiscoveryOptions ToNativeDiscoveryOptions(const FPregenDiscoveryOptions& Options)
	{
		FScopedUsdAllocs UsdAllocs;

		pxr::TfTokenVector Purposes;
		Purposes.reserve(Options.Purposes.Num());
		for (const FString& Purpose : Options.Purposes)
		{
			Purposes.emplace_back(TCHAR_TO_UTF8(*Purpose));
		}

		pxr::TfTokenVector ExcludeVariantSets;
		ExcludeVariantSets.reserve(Options.ExcludeVariantSets.Num());
		for (const FString& Entry : Options.ExcludeVariantSets)
		{
			ExcludeVariantSets.emplace_back(TCHAR_TO_UTF8(*Entry));
		}

		pxr::TfTokenVector KindsToCollapse;
		KindsToCollapse.reserve(Options.KindsToCollapse.Num());
		for (const FString& Kind : Options.KindsToCollapse)
		{
			KindsToCollapse.emplace_back(TCHAR_TO_UTF8(*Kind));
		}

		PREGEN_NS::DiscoveryOptions Result;
		Result.discoveryMode = static_cast<DiscoveryMode>(Options.DiscoveryMode);
		Result.discoveryPluginName = TCHAR_TO_UTF8(*Options.DiscoveryPluginName);
		Result.definitionPrefix = TCHAR_TO_UTF8(*Options.DefinitionPrefix);
		Result.initialPath = UE::FSdfPath{ *Options.InitialPath };
		Result.purposes = MoveTemp(Purposes);
		Result.kindsToCollapse = MoveTemp(KindsToCollapse);
		Result.useSchemaForCollapsing = Options.bUseSchemaForCollapsing;
		Result.usePrimKindsForCollapsing = Options.bUsePrimKindsForCollapsing;
		Result.importSettingsIdentifier = TCHAR_TO_UTF8(*Options.ImportSettingsIdentifier);
		Result.excludeVariantSets = MoveTemp(ExcludeVariantSets);
		Result.assetIdentifierFallback = static_cast<IdentifierFallbackMode>(Options.AssetIdentifierFallback);
		Result.assetVersionFallback = static_cast<VersionFallbackMode>(Options.AssetVersionFallback);
		// traversalPredicate left at its default (UsdPrimDefaultPredicate).
		return Result;
	}

	FPregenDiscoveryOptions ToWrapperDiscoveryOptions(const PREGEN_NS::DiscoveryOptions& Options)
	{
		FPregenDiscoveryOptions Result;
		Result.DiscoveryMode = static_cast<EPregenDiscoveryMode>(Options.discoveryMode);
		Result.DiscoveryPluginName = UTF8_TO_TCHAR(Options.discoveryPluginName.c_str());
		Result.DefinitionPrefix = UTF8_TO_TCHAR(Options.definitionPrefix.c_str());
		Result.InitialPath = UTF8_TO_TCHAR(Options.initialPath.GetString().c_str());

		Result.Purposes.Reserve(Options.purposes.size());
		for (const pxr::TfToken& Purpose : Options.purposes)
		{
			Result.Purposes.Add(UTF8_TO_TCHAR(Purpose.GetString().c_str()));
		}

		Result.KindsToCollapse.Reserve(Options.kindsToCollapse.size());
		for (const pxr::TfToken& Kind : Options.kindsToCollapse)
		{
			Result.KindsToCollapse.Add(UTF8_TO_TCHAR(Kind.GetString().c_str()));
		}

		Result.bUseSchemaForCollapsing = Options.useSchemaForCollapsing;
		Result.bUsePrimKindsForCollapsing = Options.usePrimKindsForCollapsing;
		Result.ImportSettingsIdentifier = UTF8_TO_TCHAR(Options.importSettingsIdentifier.c_str());

		Result.ExcludeVariantSets.Reserve(Options.excludeVariantSets.size());
		for (const pxr::TfToken& Entry : Options.excludeVariantSets)
		{
			Result.ExcludeVariantSets.Add(UTF8_TO_TCHAR(Entry.GetString().c_str()));
		}

		Result.AssetIdentifierFallback = static_cast<EPregenIdentifierFallbackMode>(Options.assetIdentifierFallback);
		Result.AssetVersionFallback = static_cast<EPregenVersionFallbackMode>(Options.assetVersionFallback);
		// traversalPredicate has no reflected counterpart and is dropped.
		return Result;
	}
}	 // namespace UE::UsdPregen

#endif	  // USE_USD_SDK

namespace UE::USDPregenWrapper::Private
{
	UE::UsdPregen::FSceneTracker CreateSceneTrackerImpl(const UE::FUsdStage& Stage, const FPregenDiscoveryOptions& Options)
	{
#if USE_USD_SDK
		SceneTrackerRefPtr NativeSceneTracker = [&]() -> SceneTrackerRefPtr
		{
			FScopedUsdAllocs UsdAllocs;
			PREGEN_NS::DiscoveryOptions NativeOptions = UE::UsdPregen::ToNativeDiscoveryOptions(Options);
			return SceneTracker::Create(Stage, NativeOptions);
		}();

		FScopedUnrealAllocs UnrealAllocs;
		return UE::UsdPregen::FSceneTracker(NativeSceneTracker);
#else
		return UE::UsdPregen::FSceneTracker();
#endif // #if USE_USD_SDK
	}
} // namespace UE::UsdPregenWrapper::Private

UE::UsdPregen::FSceneTracker USDPregenWrapper::CreateSceneTracker(
	const UE::FUsdStage& Stage)
{
	const FPregenDiscoveryOptions Options;
	return UE::USDPregenWrapper::Private::CreateSceneTrackerImpl(Stage, Options);
}

UE::UsdPregen::FSceneTracker USDPregenWrapper::CreateSceneTracker(
	const UE::FUsdStage& Stage,
	const FPregenDiscoveryOptions& Options)
{
	return UE::USDPregenWrapper::Private::CreateSceneTrackerImpl(Stage, Options);
}

#undef LOCTEXT_NAMESPACE
