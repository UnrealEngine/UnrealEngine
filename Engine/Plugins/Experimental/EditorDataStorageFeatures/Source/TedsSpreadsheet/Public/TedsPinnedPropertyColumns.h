// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "DataStorage/Handles.h"
#include "Delegates/Delegate.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define UE_API TEDSSPREADSHEET_API

class FProperty;
class FPropertyPath;
class UObject;

namespace UE::Editor::DataStorage
{
	class FTedsTableViewerColumn;
	class ICoreProvider;
}

/**
 * An object contributing properties to a row, and the token to find it again by
 */
struct FTedsPropertySource
{
	/** Identifies this source under its row, recorded in each column and used later */
	FName Token;

	/** Names the source and prefixes column headers, so properties with the same name are distinguishable */
	FText Label;

	/** The object whose properties can become columns */
	TWeakObjectPtr<UObject> Object;
};

/** One token a group of rows offered, and the objects they offered it under */
struct FTedsPropertySourceGroup
{
	FName Token;
	FText Label;
	TArray<TWeakObjectPtr<UObject>> Objects;
};

/** Supplies the objects whose properties can become spreadsheet columns for a row */
DECLARE_DELEGATE_ThreeParams(FTedsGetPropertySources, const UE::Editor::DataStorage::ICoreProvider& /*DataStorage*/,
	UE::Editor::DataStorage::RowHandle /*Row*/, TArray<FTedsPropertySource>& /*OutSources*/);

/** Whether one property of a source may be shown */
DECLARE_DELEGATE_RetVal_ThreeParams(bool, FTedsIsPropertyVisible, const FTedsPropertySource& /*Source*/,
	const FProperty& /*Property*/, TConstArrayView<const FProperty*> /*ParentProperties*/);

/**
 * Property column information containing which source of a row it reads, and the path to the value within
 * that source. The path is a chain rather than a single name so nested struct members can be their own columns.
 * ex: Transform's Translation is a column, and so is its X, Y, and Z.
 */
struct FTedsPropertyColumnInfo
{
	// Which source of the row this property lives on, NAME_None is the row object itself
	FName SourceToken;
	// Property names from the source object down to the value
	TArray<FName> PropertyPath;
	// Header label using the leaf property's display name
	FText DisplayName;
	// Header tooltip using the source's label and the full path down to the property
	FText ToolTipText;
	
	UE_API FName GetColumnId() const;
	UE_API bool operator==(const FTedsPropertyColumnInfo& Other) const;
};

namespace UE::Editor::DataStorage
{
	/** The owning row, leaf property, and parent chain a pinned column's cell resolves to on a given row */
	struct FTedsCellOwnerAndProperty
	{
		RowHandle OwnerRow = InvalidRowHandle;
		const FProperty* Property = nullptr;
		TArray<const FProperty*> ParentProperties;
	};

	/**
	 * Resolves a pinned column's cell to its owning row and property on a given row, abstracting away how the
	 * column's source is represented. Returns false when the cell can't be resolved.
	 */
	DECLARE_DELEGATE_RetVal_FiveParams(bool, FTedsResolveCellOwnerAndProperty,
		const ICoreProvider& /*DataStorage*/, RowHandle /*Row*/,
		FName /*SourceToken*/, const TArray<FName>& /*PropertyPath*/, FTedsCellOwnerAndProperty& /*OutResult*/);

	// Per-struct-field write filter, unset means no filtering
	using FTedsIsStructFieldWritable = TFunction<bool(const UObject* Object, const FProperty& Field, TConstArrayView<const FProperty*> ParentChain)>;
}

/**
 * The property columns currently pinned into a spreadsheet and how to resolve the rows they read from
 */
class FTedsPinnedPropertyColumns : public TSharedFromThis<FTedsPinnedPropertyColumns>
{
public:
	DECLARE_MULTICAST_DELEGATE(FOnPinnedColumnsChanged);
	
	FTedsPinnedPropertyColumns() = default;
	~FTedsPinnedPropertyColumns() = default;
	
	/** How to get a row's properties */
	UE_API void SetPropertySourcesDelegate(FTedsGetPropertySources InDelegate);
	const FTedsGetPropertySources& GetPropertySourcesDelegate() const { return PropertySourcesDelegate; }
	
	UE_API void GetPropertySources(const UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::RowHandle Row, TArray<FTedsPropertySource>& OutSources) const;
	
	UE_API static void ResolvePropertySources(const FTedsGetPropertySources& Delegate, 
		const UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::RowHandle Row, 
		TArray<FTedsPropertySource>& OutSources);
	
	UE_API static void GetRowObjectPropertySources(const UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::RowHandle Row, TArray<FTedsPropertySource>& OutSources);
	
	const FTedsIsPropertyVisible& GetIsPropertyVisibleDelegate() const { return IsPropertyVisibleDelegate; }
	UE_API void SetIsPropertyVisibleDelegate(FTedsIsPropertyVisible InDelegate);
	
	/** Whether a property can be shown */
	UE_API bool IsPropertyVisible(const FTedsPropertySource& Source, const FProperty& Property,
		TConstArrayView<const FProperty*> ParentProperties) const;
	
	// Groups Rows' property sources by token. A token has to be offered by every row that offers anything at all
	UE_API TArray<FTedsPropertySourceGroup> GroupPropertySourcesByToken(const UE::Editor::DataStorage::ICoreProvider& Storage,
		TConstArrayView<UE::Editor::DataStorage::RowHandle> Rows, int32* OutContributingRowCount = nullptr) const;
	
	UE_API void Pin(FTedsPropertyColumnInfo Column);
	UE_API void Unpin(const FTedsPropertyColumnInfo& Column);
	UE_API void Toggle(FTedsPropertyColumnInfo Column);
	UE_API bool IsPinned(const FTedsPropertyColumnInfo& Column) const;
	
	// Remove all pinned columns
	UE_API void Reset();
	
	// Get all pinned columns in the order they were pinned
	const TArray<FTedsPropertyColumnInfo>& GetColumns() const { return Columns; }
	
	// Build table viewer columns per pinned column, each bound to its source and path
	UE_API TArray<TSharedRef<UE::Editor::DataStorage::FTedsTableViewerColumn>> CreateTableViewerColumns() const;
	
	FOnPinnedColumnsChanged& OnPinnedColumnsChanged() { return PinnedColumnsChangedEvent; }

	// Build a column for a path produced by the property column panel's tree
	UE_API static TOptional<FTedsPropertyColumnInfo> MakeColumnFromPropertyPath(FName SourceToken, const FText& SourceLabel,
		const FPropertyPath& Path);

	// How a pinned cell's own widget should ask the owning spreadsheet to rebuild it, e.g. after an Optional
	// property's Set-to-Value/Clear buttons change its structure out from under an already-built widget
	UE_API void SetRequestRefreshDelegate(FSimpleDelegate InDelegate);

	// The TEDS UI purpose pinned cells request a property widget from
	UE_API void SetPropertyCellPurpose(UE::Editor::DataStorage::IUiProvider::FPurposeInfo InPurpose);
	const UE::Editor::DataStorage::IUiProvider::FPurposeInfo& GetPropertyCellPurpose() const { return PropertyCellPurpose; }

	// Per-struct-field write filter a pinned cell's own widget consults when committing a struct edit
	const UE::Editor::DataStorage::FTedsIsStructFieldWritable& GetIsStructFieldWritableDelegate() const { return IsStructFieldWritableDelegate; }
	void SetIsStructFieldWritableDelegate(UE::Editor::DataStorage::FTedsIsStructFieldWritable InDelegate) { IsStructFieldWritableDelegate = MoveTemp(InDelegate); }

private:
	FTedsGetPropertySources PropertySourcesDelegate;
	FTedsIsPropertyVisible IsPropertyVisibleDelegate;
	UE::Editor::DataStorage::FTedsIsStructFieldWritable IsStructFieldWritableDelegate;
	FOnPinnedColumnsChanged PinnedColumnsChangedEvent;
	FSimpleDelegate RequestRefreshDelegate;
	UE::Editor::DataStorage::IUiProvider::FPurposeInfo PropertyCellPurpose = 
		UE::Editor::DataStorage::IUiProvider::FPurposeInfo("PropertyEditor", "Cell", "Inline");

	TArray<FTedsPropertyColumnInfo> Columns;
};

#undef UE_API
