// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "Interfaces/IEmbeddingProvider.h"
#include "Interfaces/IVectorIndex.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

namespace UE::SemanticSearch
{
	class ISemanticSearchModule : public IModuleInterface
	{ 
	public:
		static ISemanticSearchModule& Get()
		{
			static const FName ModuleName = "SemanticSearch";
			return FModuleManager::LoadModuleChecked<ISemanticSearchModule>(ModuleName);
		}

		virtual void RegisterEmbeddingProvider(TUniquePtr<IEmbeddingProvider>&& EmbeddingProvider) = 0;

		/** Returns the active embedding provider, or nullptr if none has been registered. */
		virtual TSharedPtr<IEmbeddingProvider> GetEmbeddingProvider() const = 0;

		/** Set the vector index used for similarity search. Replaces any existing index. */
		virtual void SetVectorIndex(TSharedPtr<IVectorIndex> InIndex) = 0;

		/** Index a single asset, always building from the backend if not already cached. */
		virtual void IndexAsset(const FAssetData& AssetData) = 0;
	};
}