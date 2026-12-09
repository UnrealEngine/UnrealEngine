// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Handles.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"

#include "VerseFieldsFactory.generated.h"

/**
 * Factory that registers the FieldTable and its per-role derivatives, dynamic-field column/tag types, and the
 * relations used by the VerseFields system.
 */
UCLASS()
class UVerseEntityFieldsFactory final : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	virtual ~UVerseEntityFieldsFactory() override = default;

	//~ Begin UEditorDataStorageFactory interface
	virtual void RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	virtual void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	//~ End UEditorDataStorageFactory interface

	// Public so VerseFieldsInternal accessor functions can read them via FindFactory<>.
	// This header is module-private so the exposure is bounded.
	UE::Editor::DataStorage::RelationTypeHandle VerseFieldOfRelationHandle      = UE::Editor::DataStorage::InvalidRelationTypeHandle;
	UE::Editor::DataStorage::RelationTypeHandle VerseFieldValueOfRelationHandle = UE::Editor::DataStorage::InvalidRelationTypeHandle;

	/** Field rows of verse entity sub-entities. Derived from FieldTable. */
	UE::Editor::DataStorage::TableHandle EntityFieldTable = UE::Editor::DataStorage::InvalidTableHandle;
	/** Field rows of verse components. Derived from FieldTable. */
	UE::Editor::DataStorage::TableHandle ComponentFieldTable = UE::Editor::DataStorage::InvalidTableHandle;

private:
	UE::Editor::DataStorage::TableHandle FieldTable = UE::Editor::DataStorage::InvalidTableHandle;
};
