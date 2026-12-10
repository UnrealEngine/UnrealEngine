// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsFeatureOrchestratorFactory.h"

#include "TedsFeatureOrchestratorColumns.h"
#include "TedsFeatureOrchestratorPurposes.h"
#include "Widgets/FeatureOrchestratorPane.h"
#include "Widgets/FeatureSpacePicker.h"
#include "Widgets/FeatureToolbar.h"

void UTedsFeatureOrchestratorFactory::RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage::FeatureOrchestrator;
	
	Super::RegisterTables(DataStorage);
	
	DataStorage.RegisterTable({
		FFeatureFactoryColumn::StaticStruct()
	}, FeatureFactoryTableName);
	
	DataStorage.RegisterRelationType({
		.Name = UsingFeatureRelationName
	});

	RegisterPendingFeatureFactories(DataStorage);
}

void UTedsFeatureOrchestratorFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::FeatureOrchestrator;
	
	Super::RegisterQueries(DataStorage);
	
	const FTableInfoView TableInfo = DataStorage.GetTableInfo(FeatureFactoryTableName);
	if (TableInfo.Type == ETableType::Invalid)
	{
		return;
	}
	
	AllFeaturesQuery = DataStorage.RegisterQuery(
		Queries::Select()
			.ReadOnly<FFeatureFactoryColumn>()
		.Where()
			.All(TableInfo.IdTag)
		.Compile()
	);
}

UE::Editor::DataStorage::QueryHandle UTedsFeatureOrchestratorFactory::GetAllFeaturesQuery() const
{
	return AllFeaturesQuery;
}

void UTedsFeatureOrchestratorFactory::RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::FeatureOrchestrator;
	
	DataStorageUi.RegisterWidgetPurpose(FPurposes::OrchestratorPanePurposeInfo());
	DataStorageUi.RegisterWidgetPurpose(FPurposes::SpacePickerPurposeInfo());
	DataStorageUi.RegisterWidgetPurpose(FPurposes::ToolbarPurposeInfo());
}

void UTedsFeatureOrchestratorFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::FeatureOrchestrator;
	
	DataStorageUi.RegisterWidgetFactory<FFeatureOrchestratorPanelConstructor>(
		DataStorageUi.FindPurpose(FPurposes::OrchestratorPaneID)
	);
	DataStorageUi.RegisterWidgetFactory<FFeatureSpacePickerConstructor>(
		DataStorageUi.FindPurpose(FPurposes::SpacePickerID)
	);
	DataStorageUi.RegisterWidgetFactory<FFeatureToolbarConstructor>(
		DataStorageUi.FindPurpose(FPurposes::ToolbarID)
	);
}
