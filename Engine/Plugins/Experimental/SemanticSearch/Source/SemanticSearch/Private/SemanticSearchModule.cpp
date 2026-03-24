// Copyright Epic Games, Inc. All Rights Reserved.

#include "SemanticSearchModule.h"

#include "AssetProcessorManager.h"
#include "AssetProcessors/AssetProcessorUtils.h"
#include "VectorIndex/FlatVectorIndex.h"

#include "Modules/ModuleManager.h"
#include "RemoteEmbeddingProvider.h"

DEFINE_LOG_CATEGORY(LogSemanticSearch);

namespace UE::SemanticSearch::Private
{
IMPLEMENT_MODULE(FSemanticSearchModule, SemanticSearch)

FSemanticSearchModule& FSemanticSearchModule::Get()
{
	static const FName ModuleName(TEXT("SemanticSearch"));
	return FModuleManager::Get().GetModuleChecked<FSemanticSearchModule>(ModuleName);
}

void FSemanticSearchModule::StartupModule()
{
	UE_LOG(LogSemanticSearch, Log, TEXT("SemanticSearch module starting up"));
	RegisteredEmbeddingProvider = MakeShared<FRemoteEmbeddingProvider>();
	RegisterDefaultAssetProcessors();

	// Default to a flat index. Dimension is set when first embedding arrives.
	// Callers can replace this with a PQ index via SetVectorIndex().
	constexpr int32 DefaultDimension = 768;
	FAssetProcessorManager::Get().SetVectorIndex(MakeShared<FFlatVectorIndex>(DefaultDimension));
}

void FSemanticSearchModule::ShutdownModule()
{
	UE_LOG(LogSemanticSearch, Log, TEXT("SemanticSearch module shutting down"));
}

TSharedPtr<IEmbeddingProvider> FSemanticSearchModule::GetRegisteredEmbeddingProvider()
{
	return RegisteredEmbeddingProvider;
}

void FSemanticSearchModule::RegisterEmbeddingProvider(TUniquePtr<IEmbeddingProvider>&& EmbeddingProvider)
{
	RegisteredEmbeddingProvider = MakeShareable<IEmbeddingProvider>(EmbeddingProvider.Release());
}

void FSemanticSearchModule::SetVectorIndex(TSharedPtr<IVectorIndex> InIndex)
{
	FAssetProcessorManager::Get().SetVectorIndex(MoveTemp(InIndex));
}

}

