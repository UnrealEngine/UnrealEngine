// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Interfaces/IEmbeddingProvider.h"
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
	};
}