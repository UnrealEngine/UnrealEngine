// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ISemanticSearchModule.h"

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Templates/SharedPointer.h"

DECLARE_LOG_CATEGORY_EXTERN(LogSemanticSearch, Log, All);

namespace UE::SemanticSearch::Private
{

class FSemanticSearchModule : public ISemanticSearchModule
{
public:
	static FSemanticSearchModule& Get();
	virtual TSharedPtr<IEmbeddingProvider> GetRegisteredEmbeddingProvider();

	virtual void StartupModule() override;
	virtual void ShutdownModule() override;


	virtual void RegisterEmbeddingProvider(TUniquePtr<IEmbeddingProvider>&& EmbeddingProvider) override;
	virtual void SetVectorIndex(TSharedPtr<IVectorIndex> InIndex) override;

private:
	TSharedPtr<IEmbeddingProvider> RegisteredEmbeddingProvider;
};
}