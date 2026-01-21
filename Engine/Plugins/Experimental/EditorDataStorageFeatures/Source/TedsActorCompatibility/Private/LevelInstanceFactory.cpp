// Copyright Epic Games, Inc. All Rights Reserved.


#include "LevelInstanceFactory.h"

#include "Columns/TedsLevelInstanceColumns.h"
#include "DataStorage/Features.h"
#include "DataStorage/Handles.h"
#include "GameFramework/Actor.h"
#include "Modules/ModuleManager.h"
#include "LevelInstance/LevelInstanceInterface.h"

void UTedsLevelInstanceFactory::PreRegister(UE::Editor::DataStorage::ICoreProvider& InDataStorage)
{
	if (ILevelInstanceEditorModule* EditorModule = FModuleManager::GetModulePtr<ILevelInstanceEditorModule>("LevelInstanceEditor"))
	{
		EditorModule->OnLevelInstanceEditModeChanged().AddUObject(this, &UTedsLevelInstanceFactory::LevelInstanceEditModeChanged);
	}
	DataStorage = &InDataStorage;

	using namespace UE::Editor::DataStorage;
	CompatibilityProvider = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
}

void UTedsLevelInstanceFactory::PreShutdown(UE::Editor::DataStorage::ICoreProvider& InDataStorage)
{
	if (ILevelInstanceEditorModule* EditorModule = FModuleManager::GetModulePtr<ILevelInstanceEditorModule>("LevelInstanceEditor"))
	{
		EditorModule->OnLevelInstanceEditModeChanged().RemoveAll(this);
	}
}

void UTedsLevelInstanceFactory::LevelInstanceEditModeChanged(ILevelInstanceInterface* LevelInstanceInterface,
	ILevelInstanceEditorModule::ELevelInstanceEditMode LevelInstanceEditMode) const
{
	if (AActor* LevelInstanceActor = Cast<AActor>(LevelInstanceInterface))
	{
		using namespace UE::Editor::DataStorage;

		if (CompatibilityProvider)
		{
			if (const RowHandle Row = CompatibilityProvider->FindRowWithCompatibleObject(LevelInstanceActor); Row != InvalidRowHandle)
			{
				if (LevelInstanceEditMode == ILevelInstanceEditorModule::ELevelInstanceEditMode::None)
				{
					DataStorage->RemoveColumn<FLevelInstanceEditingColumn>(Row);
				}
				else
				{
					DataStorage->AddColumn<FLevelInstanceEditingColumn>(Row, { .EditMode = LevelInstanceEditMode });
				}
			}
		}
	}
}
