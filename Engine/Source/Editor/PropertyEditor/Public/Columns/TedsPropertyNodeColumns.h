// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Framework/Commands/UIAction.h"
#include "PropertyHandle.h"
#include "Templates/SharedPointer.h"
#include "VerseVM/VVMVerseClass.h"

#include "TedsPropertyNodeColumns.generated.h"

// Column on property row that stores the name of the property it contains
UE_EXPERIMENTAL(5.8, "The TEDS Property Editor integration is experimental and the API is subject to change.")
USTRUCT()
struct FEditorDataStoragePropertyNameColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()
	
	UPROPERTY(meta = (Searchable, Sortable))
	FName PropertyName;
};

// Column on a property node that represents a verse class
UE_EXPERIMENTAL(5.8, "The TEDS Property Editor integration is experimental and the API is subject to change.")
USTRUCT()
struct FEditorDataStoragePropertyVerseClassColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()
	
	TWeakObjectPtr<UVerseClass> VerseClass;
};

// Column on a property node whose property holds a Verse class rather than an object, i.e. a Verse subtype such as subtype(t) or ?subtype(t)
UE_EXPERIMENTAL(5.8, "The TEDS Property Editor integration is experimental and the API is subject to change.")
USTRUCT()
struct FEditorDataStoragePropertyVerseClassValueColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	// The class a picked class must derive from or, for a subtype of an interface, implement
	TWeakObjectPtr<const UClass> BaseClass;
};

/** Opt-in column on property-node rows that use the Verse asset editor. */
UE_EXPERIMENTAL(5.8, "The TEDS Property Editor integration is experimental and the API is subject to change.")
USTRUCT(MinimalAPI)
struct FEditorDataStoragePropertyVerseAssetColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	/** Declared class of the property. */
	TWeakObjectPtr<const UClass> BaseClass;
};

// Column on the WIDGET row for property nodes that contains a reference to the property handle for the widget
// The same property node can be displayed in different widget contexts with different property editors, so this column is on the widget row
// and not the property node row.
UE_EXPERIMENTAL(5.8, "The TEDS Property Editor integration is experimental and the API is subject to change.")
USTRUCT()
struct FEditorDataStoragePropertyHandleWidgetColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()
	
	TWeakPtr<IPropertyHandle> PropertyHandle;
};

// Column on the WIDGET row for property nodes that holds the copy and paste actions a TEDS UI widget provides for its details row.
UE_EXPERIMENTAL(5.8, "The TEDS Property Editor integration is experimental and the API is subject to change.")
USTRUCT()
struct FEditorDataStoragePropertyCopyPasteWidgetColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TSharedPtr<FUIAction> CopyAction;
	TSharedPtr<FUIAction> PasteAction;
};

namespace UE::Editor::DataStorage
{
	using FPropertyNameColumn = FEditorDataStoragePropertyNameColumn;
	using FPropertyVerseClassColumn = FEditorDataStoragePropertyVerseClassColumn;
	using FPropertyVerseClassValueColumn = FEditorDataStoragePropertyVerseClassValueColumn;
	using FPropertyVerseAssetColumn = FEditorDataStoragePropertyVerseAssetColumn;
	using FPropertyHandleWidgetColumn = FEditorDataStoragePropertyHandleWidgetColumn;
	using FPropertyCopyPasteWidgetColumn = FEditorDataStoragePropertyCopyPasteWidgetColumn;
}