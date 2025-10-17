// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/Handles.h"
#include "Containers/ArrayView.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "UObject/Class.h"

#include "TedsTableViewerUtils.generated.h"

namespace UE::Editor::DataStorage
{
	class FMetaDataView;
	class ICoreProvider;
	class IUiProvider;
}

struct FTypedElementWidgetConstructor;
struct FSlateBrush;

// Util library for functions shared by the Teds Table Viewer and the Teds Outliner
namespace UE::Editor::DataStorage::TableViewerUtils
{
	TEDSTABLEVIEWER_API FName GetWidgetTableName();

	// Get the name of the widget hierarchy for table viewer widgets
	// This hierarchy currently contains the relationship between the row containing the table viewer itself and individual cell widgets in that table viewer
	TEDSTABLEVIEWER_API FName GetWidgetHierarchyName();
	
	// Find the longest matching common column name given a list of columns
	TEDSTABLEVIEWER_API FName FindLongestMatchingName(TConstArrayView<TWeakObjectPtr<const UScriptStruct>> ColumnTypes, int32 DefaultNameIndex);

	// Create a header widget constructor for the given columns
	TEDSTABLEVIEWER_API TSharedPtr<FTypedElementWidgetConstructor> CreateHeaderWidgetConstructor(IUiProvider& StorageUi, 
		const FMetaDataView& InMetaData, TConstArrayView<TWeakObjectPtr<const UScriptStruct>> ColumnTypes, RowHandle PurposeRow);

	// Create a copy of the provided column types array after discarding invalid entries
	TEDSTABLEVIEWER_API TArray<TWeakObjectPtr<const UScriptStruct>> CreateVerifiedColumnTypeArray(TConstArrayView<TWeakObjectPtr<const UScriptStruct>> ColumnTypes);
	
	// Scans the row for columns and tries to find the best matching icon.
	TEDSTABLEVIEWER_API const FSlateBrush* GetIconForRow(ICoreProvider* DataStorage, RowHandle Row);
} // namespace UE::Editor::DataStorage::TableViewerUtils

UCLASS()
class UTedsTableViewerFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UTedsTableViewerFactory() override = default;

	void RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	void RegisterHierarchies(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
};

