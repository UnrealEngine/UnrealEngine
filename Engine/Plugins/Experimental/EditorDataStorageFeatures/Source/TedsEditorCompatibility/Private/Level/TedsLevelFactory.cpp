// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsLevelFactory.h"

#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementIconOverrideColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Misc/PackageName.h"
#include "Styling/SlateIconFinder.h"
#include "UObject/Package.h"

namespace UE::Editor::DataStorage::Levels
{
	static const FName LevelTableName("Editor_Level");
}

void UTedsLevelFactory::PostRegister(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;

	// When loading the editor, the start-up level might be created before TEDS is initialized, so we register it manually here.
	if (UWorld* World = GWorld.GetReference())
	{
		if (ULevel* Level = World->PersistentLevel.Get())
		{
			ICompatibilityProvider* Compatibility = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
			checkf(Compatibility, TEXT("TEDS Factory cannot be init before the data storage compatibility feature is available"));
			
			Compatibility->AddCompatibleObjectExplicit(Level);
		}
	}
}

void UTedsLevelFactory::RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	
	TableHandle LevelTable = DataStorage.RegisterTable<FLevelTag, FTypedElementLabelColumn, FTypedElementIconOverrideColumn>(Levels::LevelTableName);

	ICompatibilityProvider* Compatibility = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	checkf(Compatibility, TEXT("TEDS Factory cannot be init before the data storage compatibility feature is available"));
	
	Compatibility->RegisterTypeTableAssociation(ULevel::StaticClass(), LevelTable);
}

void UTedsLevelFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	
	DataStorage.RegisterQuery(
		Select(
			TEXT("Sync level label to column"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.SetExecutionMode(EExecutionMode::GameThread),
			[](const FTypedElementUObjectColumn& LevelColumn, FTypedElementLabelColumn& Label)
			{
				if (const ULevel* Level = Cast<ULevel>(LevelColumn.Object); Level != nullptr)
				{
					Label.Label = FPackageName::GetShortName(Level->GetOutermost()->GetName());
				}
			}
		)
		.Where()
			.All<FLevelTag, FTypedElementSyncFromWorldTag>()
		.Compile());

	DataStorage.RegisterQuery(
		Select(TEXT("Add Icon override to level"),
			FObserver::OnAdd<FTypedElementUObjectColumn>(),
			[](IQueryContext& Context, RowHandle Row, FTypedElementIconOverrideColumn& IconOverrideColumn)
			{
				// ULevels show up with the icon for UWorld in the editor (e.g Outliner)
				FSlateIcon WorldIcon = FSlateIconFinder::FindIconForClass(UWorld::StaticClass());
				IconOverrideColumn.IconName = WorldIcon.GetStyleName();
			})
		.Where()
			.All<FLevelTag>()
		.Compile());
}
