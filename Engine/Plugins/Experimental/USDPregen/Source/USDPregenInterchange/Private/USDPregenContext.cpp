// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "USDPregenContext.h"

#include "SchemaHandlers/SchemaHandlerUtils.h"
#include "USDConversionUtils.h"
#include "USDPregenInterchangeModule.h"
#include "UsdPregenWrappers/Target.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"

#include "InterchangeUsdTranslator.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(USDPregenContext)

void UUSDPregenContext::Reset()
{
	Super::Reset();

	SceneDiscovery.Reset();
	SceneDiscoveryResults.Reset();
	EffectiveDiscoveryOptions = FPregenDiscoveryOptions{};
	bDiscoveryComplete = false;
}

bool UUSDPregenContext::EnsureDiscoveryComplete() const
{
#if USE_USD_SDK
	TRACE_CPUPROFILER_EVENT_SCOPE(UUSDPregenContext::EnsureDiscoveryComplete)

	if (bDiscoveryComplete)
	{
		return SceneDiscovery.IsValid();
	}

	UE::FUsdStage Stage = GetUsdStage();
	if (!Stage)
	{
		// Without a stage we can't run discovery. Don't flip the
		// completion flag because a later call with a populated stage
		// could still succeed.
		return false;
	}

	// Build the final DiscoveryOptions by starting from the pregen-side inputs
	// cached at ImportFile time and overlaying the settings the user landed on
	// in the Interchange import dialog (Purposes, KindsToCollapse, the two
	// collapsing bools). We read these from the per-instance translator
	// settings -- the exact object the dialog edits and the schema handlers
	// read during translation -- rather than the CDO, so discovery and the
	// actual translation always agree on the active settings.
	FPregenDiscoveryOptions LiveOptions = InputDiscoveryOptions;
	const FPregenDiscoveryOptions FromTranslator = FUSDPregenInterchangeModule::ReadDiscoveryOptionsFromTranslatorSettings(GetTranslatorSettings());
	LiveOptions.Purposes = FromTranslator.Purposes;
	LiveOptions.KindsToCollapse = FromTranslator.KindsToCollapse;
	LiveOptions.bUseSchemaForCollapsing = FromTranslator.bUseSchemaForCollapsing;
	LiveOptions.bUsePrimKindsForCollapsing = FromTranslator.bUsePrimKindsForCollapsing;

	// Cache the effective options so downstream code (e.g. manifest stamping)
	// records exactly what discovery ran with, not just the pre-overlay inputs.
	EffectiveDiscoveryOptions = LiveOptions;

	UE::UsdPregen::FSceneDiscovery Discovery{Stage, LiveOptions};

	UE::UsdPregen::FSceneDiscovery::ResultMap Results;
	const bool bTraversalOk = Discovery.TraverseAndFindTargets(Results);

	SceneDiscovery = MakeShared<UE::UsdPregen::FSceneDiscovery>(MoveTemp(Discovery));
	SceneDiscoveryResults = MoveTemp(Results);
	bDiscoveryComplete = true;

	return bTraversalOk;
#else
	return false;
#endif
}

TSharedPtr<UE::UsdPregen::FSceneDiscovery> UUSDPregenContext::GetSceneDiscovery() const
{
	return SceneDiscovery;
}

const UE::UsdPregen::FSceneDiscovery::ResultMap& UUSDPregenContext::GetSceneDiscoveryResults() const
{
	return SceneDiscoveryResults;
}

const FPregenDiscoveryOptions& UUSDPregenContext::GetEffectiveDiscoveryOptions() const
{
	return EffectiveDiscoveryOptions;
}

FString UUSDPregenContext::MakeAssetNodeUid(const UE::FUsdPrim& Prim, const FString& Prefix, const FString& Suffix) const
{
#if USE_USD_SDK
	using namespace UE::Interchange::USD;

	TRACE_CPUPROFILER_EVENT_SCOPE(UUSDPregenContext::MakeAssetNodeUid)

	// Lazy-trigger discovery so it picks up post-dialog translator settings.
	// All schema-handler invocations come through this method, so by the
	// time anything reads SceneDiscovery / SceneDiscoveryResults the
	// traversal has completed.
	EnsureDiscoveryComplete();	

	if (SceneDiscovery)
	{
		UE::FSdfPath PrimPath = Prim.GetPrimPath();

		// Ancestor walk to find the owning pregen target
		const TArray<UE::UsdPregen::FTargetUid>* TargetUids = nullptr;
		int32 IntroDepth = 0;
		for (UE::FSdfPath SearchPath = PrimPath; !SearchPath.IsEmpty(); SearchPath = SearchPath.GetParentPath())
		{
			TargetUids = SceneDiscoveryResults.Find(SearchPath);
			if (TargetUids && !TargetUids->IsEmpty())
			{
				IntroDepth = SearchPath.GetPathElementCount();
				break;
			}
			TargetUids = nullptr;
		}

		if (TargetUids)
		{
			const UE::UsdPregen::FTargetUid& TargetUid = (*TargetUids)[0];
			UE::UsdPregen::FTargetData TargetData = SceneDiscovery->GetTargetData(TargetUid);

			if (TargetData.IsValid())
			{
				TArray<UE::UsdPregen::FTargetDefinitionEntry> Infos = TargetData.GetDefinitionEntries();

				if (!Infos.IsEmpty())
				{
					TRACE_CPUPROFILER_EVENT_SCOPE(BuildingNodeUid)

					UE::FSdfPath ScenePath = Infos.Last().GetScenePath();

					// Remap: strip the scene-specific prefix (up to intro depth), replace with scene path
					UE::FSdfPath PrefixPath = PrimPath;
					while (PrefixPath.GetPathElementCount() > IntroDepth)
					{
						PrefixPath = PrefixPath.GetParentPath();
					}
					UE::FSdfPath RemappedPath = PrimPath.ReplacePrefix(PrefixPath, ScenePath);

					// Build UID with target UID embedded for uniqueness across different targets
					return MakeNodeUid(FString::Printf(
						TEXT("%s<%s>%s%s"),
						*Prefix,
						*TargetUid.GetString(),
						*RemappedPath.GetString(),
						*Suffix
					));
				}
			}
		}
	}
#endif

	return Super::MakeAssetNodeUid(Prim, Prefix, Suffix);
}
