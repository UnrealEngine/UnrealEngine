// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "DataStorage/QueryHandle.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "UObject/Object.h"
#include "TedsFeatureOrchestratorFactory.generated.h"

namespace UE::Editor::DataStorage::FeatureOrchestrator
{
	/** Add the factories that were registered before the factory table existed. */
	void RegisterPendingFeatureFactories(ICoreProvider& DataStorage);
}

UCLASS()
class UTedsFeatureOrchestratorFactory final : public UEditorDataStorageFactory
{
	GENERATED_BODY()
	
public:
	virtual void RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	virtual void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	
	virtual void RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
	virtual void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
	
	/** Selects every registered feature factory. */
	UE::Editor::DataStorage::QueryHandle GetAllFeaturesQuery() const;
	
private:
	UE::Editor::DataStorage::QueryHandle AllFeaturesQuery = UE::Editor::DataStorage::InvalidQueryHandle;
};
