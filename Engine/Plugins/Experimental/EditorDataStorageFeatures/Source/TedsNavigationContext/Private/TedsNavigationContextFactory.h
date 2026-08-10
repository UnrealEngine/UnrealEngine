// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/CommonTypes.h"

#include "DataStorage/Handles.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "UObject/ObjectMacros.h"

#include "TedsNavigationContextFactory.generated.h"


UCLASS()
class UTedsNavigationContextFactory final : public UEditorDataStorageFactory
{
	GENERATED_BODY()
	
public:
	virtual void RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	virtual void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;

	virtual void RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
	virtual void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;

private:
	UE::Editor::DataStorage::TableHandle NavigationLocationTable = UE::Editor::DataStorage::InvalidTableHandle;
	UE::Editor::DataStorage::TableHandle NavigationViewTable = UE::Editor::DataStorage::InvalidTableHandle;
	UE::Editor::DataStorage::TableHandle ViewScopeTable = UE::Editor::DataStorage::InvalidTableHandle;
	UE::Editor::DataStorage::TableHandle NavigationContextTable = UE::Editor::DataStorage::InvalidTableHandle;

	UE::Editor::DataStorage::RelationTypeHandle ViewedByRelation = UE::Editor::DataStorage::InvalidRelationTypeHandle;
};
