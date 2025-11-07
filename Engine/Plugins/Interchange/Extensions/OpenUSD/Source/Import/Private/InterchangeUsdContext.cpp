// Copyright Epic Games, Inc. All Rights Reserved.

#include "InterchangeUsdContext.h"

#include "InterchangeUsdTranslator.h"
#include "Objects/USDInfoCache.h"
#include "SchemaHandlers/SchemaHandlerUtils.h"
#include "USDErrorUtils.h"
#include "Usd/InterchangeUsdDefinitions.h"
#include "USDConversionUtils.h"
#include "UsdWrappers/UsdStage.h"

#include "InterchangeAnimationTrackSetNode.h"
#include "Logging/TokenizedMessage.h"

#if USE_USD_SDK
#include "USDIncludesStart.h"
#include "pxr/base/tf/token.h"
#include "pxr/usd/usdShade/tokens.h"
#include "USDIncludesEnd.h"
#endif	  // USE_USD_SDK

#include UE_INLINE_GENERATED_CPP_BY_NAME(InterchangeUsdContext)

#define LOCTEXT_NAMESPACE "InterchangeUSDContext"

UInterchangeUsdContext::UInterchangeUsdContext()
{
}

void UInterchangeUsdContext::Reset()
{
#if USE_USD_SDK
	// Reset this first as we may still need some of our references to emit all the errors
	ScopedUsdMessageLog.Reset();

	// We should manually close all our stages right away, as the UInterchangeUsdContext object itself
	// may live for a while longer until the next GC, but we may run into weirdness if we leave
	// our stages open until then

	SubTranslators.Reset();
	CurrentTrackSet = nullptr;
	{
		FWriteScopeLock Lock{NodeUidToCachedTraversalInfoLock};
		NodeUidToCachedTraversalInfo.Reset();
	}
	{
		FWriteScopeLock Lock{PrimPathToVariantToStageLock};
		PrimPathToVariantToStage.Reset();
	}
	CachedMeshConversionOptions = {};
	CachedMaterialAssignments.Reset();
	USDZFilePath.Reset();
	DecompressedUSDZRoot.Reset();
	MaterialUidToGeomProps.Reset();
	HandledPrimInfo.Reset();
	Translator = nullptr;
	NodeContainer = nullptr;
	if (bShouldCleanUpFromStageCache && StageIdInUsdUtilsStageCache != INDEX_NONE)
	{
		UsdUtils::RemoveStageFromUsdUtilsStageCache(StageIdInUsdUtilsStageCache);
		StageIdInUsdUtilsStageCache = INDEX_NONE;
	}
	ReleaseInfoCache();
#endif	  // USE_USD_SDK
}

void UInterchangeUsdContext::BeginDestroy()
{
	Reset();

	Super::BeginDestroy();
}

void UInterchangeUsdContext::Initialize(UInterchangeUSDTranslator* InTranslator, UInterchangeBaseNodeContainer* InNodeContainer)
{
#if USE_USD_SDK
	Reset();

	Translator = InTranslator;
	NodeContainer = InNodeContainer;

	SetupMeshConversionOptions();
	SetupScopedMessageLog();
#endif	  // USE_USD_SDK
}

int64 UInterchangeUsdContext::GetStageId() const
{
#if USE_USD_SDK
	return StageIdInUsdUtilsStageCache;
#else
	return 0;
#endif	  // USE_USD_SDK
}

void UInterchangeUsdContext::SetStageId(int64 InStageId)
{
#if USE_USD_SDK
	StageIdInUsdUtilsStageCache = InStageId;
#endif	  // USE_USD_SDK
}

UE::FUsdStage UInterchangeUsdContext::GetUsdStage() const
{
#if USE_USD_SDK
	return UsdUtils::FindUsdUtilsStageCacheStageId(StageIdInUsdUtilsStageCache);
#else
	return {};
#endif	  // USE_USD_SDK
}

bool UInterchangeUsdContext::SetUsdStage(const UE::FUsdStage& InStage)
{
#if USE_USD_SDK
	UE::FUsdStage OurStage = GetUsdStage();
	if (OurStage == InStage)
	{
		return true;
	}

	// This stage is already in the stage cache somehow. Just take its existing id,
	// but let's remember to not remove it from the stage cache whenever we're done, because
	// it wasn't us that put it there in the first place
	int64 ExistingId = UsdUtils::GetUsdUtilsStageCacheStageId(InStage);
	if (ExistingId != INDEX_NONE)
	{
		bShouldCleanUpFromStageCache = false;
		StageIdInUsdUtilsStageCache = ExistingId;
		return true;
	}

	// We're adding this stage to the stage cache, so let's make sure it's cleaned
	// up whenever we're released or else it will remain there forever
	bShouldCleanUpFromStageCache = true;
	StageIdInUsdUtilsStageCache = UsdUtils::InsertStageIntoUsdUtilsStageCache(InStage);

	return StageIdInUsdUtilsStageCache != INDEX_NONE;
#else
	return false;
#endif	  // USE_USD_SDK
}

FUsdInfoCache* UInterchangeUsdContext::GetInfoCache() const
{
#if USE_USD_SDK
	return InfoCache;
#else
	return nullptr;
#endif	  // USE_USD_SDK
}

void UInterchangeUsdContext::SetExternalInfoCache(FUsdInfoCache& InInfoCache)
{
#if USE_USD_SDK
	if (&InInfoCache == GetInfoCache())
	{
		return;
	}

	ReleaseInfoCache();

	InfoCache = &InInfoCache;
#endif	  // USE_USD_SDK
}

FUsdInfoCache* UInterchangeUsdContext::CreateOwnedInfoCache()
{
#if USE_USD_SDK
	if (OwnedInfoCache.IsValid())
	{
		return GetInfoCache();
	}

	OwnedInfoCache = MakeUnique<FUsdInfoCache>();
	InfoCache = OwnedInfoCache.Get();
	return GetInfoCache();
#else
	return nullptr;
#endif	  // USE_USD_SDK
}

void UInterchangeUsdContext::BuildInfoCache()
{
#if USE_USD_SDK
	// Ensure we have an info cache to build
	if (!GetInfoCache())
	{
		ensure(CreateOwnedInfoCache());
	}

	TSharedPtr<FUsdSchemaTranslationContext> TranslationContext = MakeShared<FUsdSchemaTranslationContext>(GetUsdStage());
	TranslationContext->bIsImporting = true;
	TranslationContext->Time = UsdUtils::GetDefaultTimeCode();
	TranslationContext->bMergeIdenticalMaterialSlots = true;	// Interchange always does this
	TranslationContext->bAllowInterpretingLODs = true;			// This only refers to variant set LODs, and its only used for the info cache
	TranslationContext->PurposesToLoad = EUsdPurpose::Default | EUsdPurpose::Proxy | EUsdPurpose::Render | EUsdPurpose::Guide;
	if (UInterchangeUsdTranslatorSettings* Settings = GetTranslatorSettings())
	{
		TranslationContext->RenderContext = Settings->RenderContext;
		TranslationContext->MaterialPurpose = Settings->MaterialPurpose;
	}
	TranslationContext->UsdInfoCache = InfoCache;

	InfoCache->RebuildCacheForSubtrees({UE::FSdfPath::AbsoluteRootPath()}, *TranslationContext);
#endif	  // USE_USD_SDK
}

void UInterchangeUsdContext::ReleaseInfoCache()
{
#if USE_USD_SDK
	InfoCache = nullptr;
	OwnedInfoCache.Reset();
#endif	  // USE_USD_SDK
}

void UInterchangeUsdContext::SetupTrackSetNode()
{
#if USE_USD_SDK
	using namespace UE::Interchange::USD;

	// For now we only want a single track set (i.e. LevelSequence) per stage.
	// TODO: One track set per layer, and add the tracks to the tracksets that correspond to layers where the opinions came from
	// (similar to LevelSequenceHelper). Then we can use UInterchangeAnimationTrackSetInstanceNode to create "subsequences"
	if (CurrentTrackSet)
	{
		return;
	}

	UInterchangeBaseNodeContainer* ThisNodeContainer = GetNodeContainer();
	if (!ThisNodeContainer)
	{
		return;
	}

	UE::FSdfLayer Layer = GetUsdStage().GetRootLayer();
	const FString AnimTrackSetNodeUid = MakeNodeUid(AnimationPrefix + Layer.GetIdentifier());
	const FString AnimTrackSetNodeDisplayName = FPaths::GetBaseFilename(Layer.GetDisplayName());	// Strip extension

	// We should only have one track set node per scene for now
	UInterchangeAnimationTrackSetNode* ExistingNode = GetExistingNode<UInterchangeAnimationTrackSetNode>(*ThisNodeContainer, AnimTrackSetNodeUid);
	if (ExistingNode)
	{
		CurrentTrackSet = ExistingNode;
		return;
	};

	UInterchangeAnimationTrackSetNode* TrackSetNode = NewObject<UInterchangeAnimationTrackSetNode>(ThisNodeContainer);
	ThisNodeContainer->SetupNode(TrackSetNode, AnimTrackSetNodeUid, AnimTrackSetNodeDisplayName, EInterchangeNodeContainerType::TranslatedAsset);

	// This ends up as the LevelSequence frame rate, so it should probably match the stage's frame rate like legacy USD does
	TrackSetNode->SetCustomFrameRate(Layer.GetFramesPerSecond());

	CurrentTrackSet = TrackSetNode;
#endif	  // USE_USD_SDK
}

UInterchangeUSDTranslator* UInterchangeUsdContext::GetTranslator() const
{
#if USE_USD_SDK
	return Translator;
#else
	return nullptr;
#endif	  // USE_USD_SDK
}

UInterchangeUsdTranslatorSettings* UInterchangeUsdContext::GetTranslatorSettings() const
{
#if USE_USD_SDK
	if (UInterchangeUSDTranslator* TranslatorPtr = GetTranslator())
	{
		return Cast<UInterchangeUsdTranslatorSettings>(TranslatorPtr->GetSettings());
	}
#endif	  // USE_USD_SDK

	return nullptr;
}

UInterchangeResultsContainer* UInterchangeUsdContext::GetResultsContainer() const
{
#if USE_USD_SDK
	if (UInterchangeUSDTranslator* TranslatorPtr = GetTranslator())
	{
		return TranslatorPtr->Results;
	}
#endif	  // USE_USD_SDK

	return nullptr;
}

UInterchangeBaseNodeContainer* UInterchangeUsdContext::GetNodeContainer() const
{
#if USE_USD_SDK
	return NodeContainer;
#else
	return nullptr;
#endif	  // USE_USD_SDK
}

void UInterchangeUsdContext::SetupMeshConversionOptions()
{
#if USE_USD_SDK
	// We filter for this on the pipeline now
	CachedMeshConversionOptions.PurposesToLoad = EUsdPurpose::Default | EUsdPurpose::Proxy | EUsdPurpose::Render | EUsdPurpose::Guide;

	if (UInterchangeUsdTranslatorSettings* Settings = GetTranslatorSettings())
	{
		// TODO: Change FUsdMeshConversionOptions to not hold USD types directly, so we don't have to the conversion below everywhere.
		// We can't use UsdToUnreal::ConvertToken() here because it returns a TUsdStore, and the template instantiation created in this module doesn't
		// really do anything anyway as the module doesn't use IMPLEMENT_MODULE_USD!
		// Luckily we can get around this here because pxr::TfToken doesn't allocate on its own: At most USD makes a copy of the string, which it
		// should allocate/deallocate on its own allocator.
		CachedMeshConversionOptions.RenderContext = Settings->RenderContext == UnrealIdentifiers::UniversalRenderContext
														? pxr::UsdShadeTokens->universalRenderContext
														: pxr::TfToken{TCHAR_TO_UTF8(*Settings->RenderContext.ToString())};
		CachedMeshConversionOptions.MaterialPurpose = Settings->MaterialPurpose.IsNone()
														  ? pxr::UsdShadeTokens->allPurpose
														  : pxr::TfToken{TCHAR_TO_UTF8(*Settings->MaterialPurpose.ToString())};
	}
#endif	  // USE_USD_SDK
}

void UInterchangeUsdContext::SetupScopedMessageLog()
{
#if USE_USD_SDK
	ScopedUsdMessageLog = MakeUnique<FScopedUsdMessageLog>(
		[this](const TArray<TSharedRef<FTokenizedMessage>>& Messages)
		{
			DisplayUsdLogMessages(Messages);
		}
	);
#endif	  // USE_USD_SDK
}

void UInterchangeUsdContext::DisplayUsdLogMessages(const TArray<TSharedRef<FTokenizedMessage>>& Messages) const
{
#if USE_USD_SDK
	UInterchangeResultsContainer* ResultsContainer = GetResultsContainer();
	if (!ResultsContainer)
	{
		return;
	}

	FString SourceAssetName;
	if (UE::FUsdStage UsdStage = GetUsdStage())
	{
		SourceAssetName = UsdStage.GetRootLayer().GetIdentifier();
	}

	for (const TSharedRef<FTokenizedMessage>& Message : Messages)
	{
		switch (Message->GetSeverity())
		{
			case EMessageSeverity::Error:
			{
				UInterchangeResultError_Generic* Result = ResultsContainer->Add<UInterchangeResultError_Generic>();
				Result->Text = Message->ToText();
				Result->SourceAssetName = SourceAssetName;
				break;
			}
			case EMessageSeverity::Warning:
			case EMessageSeverity::PerformanceWarning:
			{
				UInterchangeResultWarning_Generic* Result = ResultsContainer->Add<UInterchangeResultWarning_Generic>();
				Result->Text = Message->ToText();
				Result->SourceAssetName = SourceAssetName;
				break;
			}
			case EMessageSeverity::Info:
			default:
			{
				UInterchangeResultDisplay_Generic* Result = ResultsContainer->Add<UInterchangeResultDisplay_Generic>();
				Result->Text = Message->ToText();
				Result->SourceAssetName = SourceAssetName;
				break;
			}
		}
	}
#endif	  // USE_USD_SDK
}

#undef LOCTEXT_NAMESPACE
