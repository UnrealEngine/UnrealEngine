// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InterchangeUsdTraversalInfo.h"
#include "Objects/USDSchemaTranslator.h"
#include "SchemaHandlers/HandlerAccumulatedInfo.h"
#include "UsdWrappers/UsdStage.h"

#include "USDMaterialXShaderGraph.h"

#include "CoreMinimal.h"

#include "InterchangeUsdContext.generated.h"

class FScopedUsdMessageLog;
class FUsdInfoCache;
class UInterchangeAnimationTrackSetNode;
class UInterchangeBaseNodeContainer;
class UInterchangeResultsContainer;
class UInterchangeTranslatorBase;
class UInterchangeUSDTranslator;
class UInterchangeUsdTranslatorSettings;
class FTokenizedMessage;

UCLASS(BlueprintType)
class INTERCHANGEOPENUSDIMPORT_API UInterchangeUsdContext : public UObject
{
	GENERATED_BODY()

public:
	UInterchangeUsdContext();
	virtual void BeginDestroy() override;

	void InitializeForTranslation(const UE::FUsdStage& InStage, UInterchangeUSDTranslator* Translator, UInterchangeBaseNodeContainer* NodeContainer);

	// Returns the ID the provided stage has within the USDUtils' singleton StageCache.
	UFUNCTION(BlueprintCallable, Category = "Interchange | USD")
	int64 GetStageId() const;

	// Sets the ID of a particular stage from the UsdUtils' singleton StageCache.
	// If this corresponds to a valid USD Stage, that stage will be used for the Interchange import.
	UFUNCTION(BlueprintCallable, Category = "Interchange | USD")
	void SetStageId(int64 InStageId);

	// Convenience functions to get/set the stage directly, although it will internally just
	// get/set the stage into the UsdUtils' singleton StageCache and track it's Id instead.
	UE::FUsdStage GetUsdStage() const;
	bool SetUsdStage(const UE::FUsdStage& InStage);

	// Returns the current info cache, whether it is one we fully own, or just an external reference we're tracking
	FUsdInfoCache* GetInfoCache() const;

	// Receive a reference to an info cache that is external to this object and set it as the current info cache.
	// Note that this will discard our owned info cache if we had one before.
	void SetExternalInfoCache(FUsdInfoCache& InInfoCache);

	// Create an info cache that is fully owned by this UInterchangeUsdContext object, and set it as the current info cache.
	FUsdInfoCache* CreateOwnedInfoCache();

	void BuildInfoCache();

	// Properly releases the reference to the current stage cache, whether owned or not (deleting it if owned)
	void ReleaseInfoCache();

	void Reset();

	void SetupTrackSetNode();

	void SetupScopedMessageLog();

	UInterchangeUSDTranslator* GetTranslator() const;
	UInterchangeUsdTranslatorSettings* GetTranslatorSettings() const;
	UInterchangeResultsContainer* GetResultsContainer() const;
	UInterchangeBaseNodeContainer* GetNodeContainer() const;

private:
	void SetupMeshConversionOptions();

	void DisplayUsdLogMessages(const TArray<TSharedRef<FTokenizedMessage>>& Messages) const;

public:
#if USE_USD_SDK
	// Unique identifier to other translators that we spawn in the process of translating the file and producing payloads,
	// in order to handle other format types (MaterialX, OpenVDB, etc.)
	TMap<FString, TStrongObjectPtr<UInterchangeTranslatorBase>> SubTranslators;

	// This node eventually becomes a LevelSequence, and all track nodes are connected to it.
	// For now we only generate a single LevelSequence per stage though, so we'll keep track of this
	// here for easy access when parsing tracks
	TObjectPtr<UInterchangeAnimationTrackSetNode> CurrentTrackSet = nullptr;

	// When traversing we'll generate FTraversalInfo objects. If we need to (e.g. for skinned meshes),
	// we'll store the info for that translated node here, so we don't have to recompute it when returning
	// the payload data.
	// Note: We only do this when needed: This shouldn't have data for every prim in the stage.
	TMap<FString, UE::Interchange::USD::FTraversalInfo> NodeUidToCachedTraversalInfo;
	mutable FRWLock NodeUidToCachedTraversalInfoLock;

	// We store temp stages in here that we open in order to parse stuff inside of inactive variants of our main UsdStage.
	// We do this because the payload data are retrieved concurrently, and toggling variants mutates the current stage.
	mutable FRWLock PrimPathToVariantToStageLock;
	TMap<FString, TMap<FString, UE::FUsdStage>> PrimPathToVariantToStage;

	// On UInterchangeUSDTranslator::Translate we set this up based on our TranslatorSettings, and then
	// we can reuse it (otherwise we have to keep converting the FNames into Tokens all the time)
	UsdToUnreal::FUsdMeshConversionOptions CachedMeshConversionOptions;

	TMap<FString, UsdUtils::FUsdPrimMaterialAssignmentInfo> CachedMaterialAssignments;

	FString USDZFilePath;
	FString DecompressedUSDZRoot;

	// Additional information extracted from MaterialX materials.
	// We stash these here because we need both materials and meshes to process the geomprop into primvars properly, but
	// we may run into the Materials first during parsing.
	// TODO: Maybe remove and use info cache?
	TMap<FString, TArray<FUsdMaterialXShaderGraph::FGeomProp>> MaterialUidToGeomProps;

	// The regular UsdTranslator traversal will not translate prims whose paths are in this map.
	// The UsdTranslator will also automatically mark prims as visited during its regular traversal.
	//
	// This can be use to prevent the regular traversal from visiting prims that a schema handler for a parent prim may have
	// already processed
	TMap<UE::FSdfPath, UE::Interchange::USD::FHandlerAccumulatedInfo> HandledPrimInfo;

private:
	TObjectPtr<UInterchangeUSDTranslator> Translator;
	TObjectPtr<UInterchangeBaseNodeContainer> NodeContainer;

	// We never store the stage itself, but only it's Id within the UsdUtils' singleton StageCache.
	// The intent here is to allow Python stages to be passed in and manipulated via Python in case of Python imports or pipelines.
	int64 StageIdInUsdUtilsStageCache = INDEX_NONE;
	bool bShouldCleanUpFromStageCache = false;

	FUsdInfoCache* InfoCache = nullptr;
	TUniquePtr<FUsdInfoCache> OwnedInfoCache;

	TUniquePtr<FScopedUsdMessageLog> ScopedUsdMessageLog;
#endif	  // USE_USD_SDK
};
