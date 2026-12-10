// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Columns/TedsPropertyNodeColumns.h"
#include "DataStorage/Handles.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"

#include "TedsPropertyNodeFactory.generated.h"

// Factory that manages registeration of property nodes in TEDS
UCLASS()
class UTedsPropertyEditorFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	virtual ~UTedsPropertyEditorFactory() override = default;

	virtual void RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	virtual void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	virtual void RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
	virtual void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;

	// Adds a row describing Property to the property table matching its type, with the same columns a property node for it would get.
	// Used for property nodes and to describe properties that don't have a node, such as the value of an unset optional.
	// Returns InvalidRowHandle if the property type has no table.
	UE::Editor::DataStorage::RowHandle AddRowForProperty(UE::Editor::DataStorage::ICoreProvider& DataStorage, const FProperty& Property) const;

private:
	static FName GetPropertyTableName(const FProperty& Property);
	static UVerseClass* GetPropertyVerseClass(const FProperty& Property);
	static const UClass* GetPropertyDeclaredClass(const FProperty& Property);
	// True when the class is a Verse asset class with an asset class, or an interface that such a class implements.
	static bool HasVerseAssetType(const UE::Editor::DataStorage::ICoreProvider& Storage, const UClass& TypeClass);
};
