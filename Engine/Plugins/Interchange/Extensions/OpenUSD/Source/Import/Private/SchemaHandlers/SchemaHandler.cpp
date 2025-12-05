// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "SchemaHandlers/SchemaHandler.h"

#include "InterchangeUsdTraversalInfo.h"
#include "SchemaHandlers/HandlerAccumulatedInfo.h"
#include "SchemaHandlers/SchemaHandlerUtils.h"
#include "USDLog.h"
#include "UsdWrappers/SdfPath.h"

#include "InterchangeSceneNode.h"
#include "Nodes/InterchangeBaseNodeContainer.h"

namespace UE::USDSchemaHandler::Private
{
	// 0 means invalid/unused
	static UE::Interchange::USD::FSchemaHandlerIdentifier LastUsedIdentifier = 0;
}

namespace UE::Interchange::USD
{
	TArray<FSchemaHandlerEntry> FSchemaHandlerRegistry::RegisteredHandlerEntries;

	FSchemaHandler::~FSchemaHandler()
	{
	}

	const FString& FSchemaHandler::GetTargetSchemaName() const
	{
		const static FString Empty;
		return Empty;
	}

	bool FSchemaHandler::CanHandlePrim(const UE::FUsdPrim& Prim, const UInterchangeUsdContext& UsdContext) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSchemaHandler::CanHandlePrim)

		const FString& SchemaName = GetTargetSchemaName();
		return Prim.IsA(*SchemaName);
	}

	TOptional<bool> FSchemaHandler::CanBeCollapsed(const UE::FUsdPrim& Prim, UInterchangeUsdContext& UsdContext) const
	{
		return {};
	}

	TOptional<bool> FSchemaHandler::CollapsesChildren(const UE::FUsdPrim& Prim, UInterchangeUsdContext& UsdContext) const
	{
		return {};
	}

	bool FSchemaHandler::OnTranslate(
		const UE::FUsdPrim& Prim,
		FTraversalInfo& TraversalInfo,
		FHandlerAccumulatedInfo& AccumulatedInfo,
		UInterchangeUsdContext& UsdContext
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSchemaHandler::OnTranslate)

		return false;
	}

	bool FSchemaHandler::OnGetMeshPayloadData(
		const FInterchangeMeshPayLoadKey& PayLoadKey,
		const UE::Interchange::FAttributeStorage& PayloadAttributes,
		UInterchangeUsdContext& UsdContext,

		TOptional<UE::Interchange::FMeshPayloadData>& OutPayloadData
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSchemaHandler::OnGetMeshPayloadData)

		return false;
	}

	bool FSchemaHandler::OnGetTexturePayloadData(
		const FString& PayloadKey,
		TOptional<FString>& AlternateTexturePath,
		UInterchangeUsdContext& UsdContext,
		TOptional<UE::Interchange::FImportImage>& OutPayloadData
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSchemaHandler::OnGetTexturePayloadData)

		return false;
	}

	bool FSchemaHandler::OnGetBlockedTexturePayloadData(
		const FString& PayloadKey,
		TOptional<FString>& AlternateTexturePath,
		UInterchangeUsdContext& UsdContext,
		TOptional<UE::Interchange::FImportBlockedImage>& OutPayloadData
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSchemaHandler::OnGetBlockedTexturePayloadData)

		return false;
	}

	bool FSchemaHandler::OnGetAnimationPayloadData(
		const TArray<UE::Interchange::FAnimationPayloadQuery>& PayloadQueries,
		UInterchangeUsdContext& UsdContext,
		TArray<UE::Interchange::FAnimationPayloadData>& OutPayloadData
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSchemaHandler::OnGetAnimationPayloadData)

		return false;
	}

	bool FSchemaHandler::OnGetVolumePayloadData(
		const UE::Interchange::FVolumePayloadKey& PayloadKey,
		UInterchangeUsdContext& UsdContext,
		TOptional<UE::Interchange::FVolumePayloadData>& InOutPayloadData
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSchemaHandler::OnGetVolumePayloadData)

		return false;
	}

	bool FSchemaHandler::OnGetGroomPayloadData(
		const FInterchangeGroomPayloadKey& PayloadKey,
		UInterchangeUsdContext& UsdContext,
		TOptional<UE::Interchange::FGroomPayloadData>& InOutPayloadData
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSchemaHandler::OnGetGroomPayloadData)

		return false;
	}

	bool FSchemaHandler::OnGetAudioPayloadData(
		const FString& PayloadKey,
		UInterchangeUsdContext& UsdContext,
		TOptional<UE::Interchange::FInterchangeAudioPayloadData>& InOutPayloadData
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSchemaHandler::OnGetAudioPayloadData)

		return false;
	}

	FSchemaHandlerEntry::FSchemaHandlerEntry(const FString& InHandlerName, const FString& InSchemaName, FSchemaHandlerGenerator InHandlerGenerator)
		: Identifier(++UE::USDSchemaHandler::Private::LastUsedIdentifier)
		, HandlerName(InHandlerName)
		, SchemaName(InSchemaName)
		, HandlerGenerator(InHandlerGenerator)
	{
	}

	FSchemaHandlerIdentifier FSchemaHandlerEntry::GetIdentifier() const
	{
		return Identifier;
	}

	const FString& FSchemaHandlerEntry::GetHandlerName() const
	{
		return HandlerName;
	}

	const FString& FSchemaHandlerEntry::GetTargetSchemaName() const
	{
		return SchemaName;
	}

	FSchemaHandlerGenerator FSchemaHandlerEntry::GetHandlerGenerator() const
	{
		return HandlerGenerator;
	}

	bool FSchemaHandlerRegistry::Unregister(FSchemaHandlerIdentifier Identifier)
	{
		uint64 NumRemoved = RegisteredHandlerEntries.RemoveAll(
			[Identifier](const FSchemaHandlerEntry& Rec)
			{
				return Rec.GetIdentifier() == Identifier;
			}
		);
		return NumRemoved > 0;
	}

	TArray<TSharedRef<FSchemaHandler>> FSchemaHandlerRegistry::GenerateHandlers()
	{
		TArray<TSharedRef<FSchemaHandler>> Result;
		Result.Reserve(RegisteredHandlerEntries.Num());

		for (const FSchemaHandlerEntry& Entry : RegisteredHandlerEntries)
		{
			FSchemaHandlerGenerator Generator = Entry.GetHandlerGenerator();
			TSharedRef<FSchemaHandler> NewHandler = Generator();
			Result.Add(NewHandler);
		}

		return Result;
	};
}	 // namespace UE::Interchange::USD

#endif	  // USE_USD_SDK
