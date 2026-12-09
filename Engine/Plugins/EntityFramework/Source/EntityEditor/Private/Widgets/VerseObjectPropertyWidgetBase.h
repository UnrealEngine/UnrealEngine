// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Context/TedsPickerContextUtil.h"
#include "DataStorage/CommonTypes.h"
#include "Elements/Framework/TypedElementRowHandleArray.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Templates/Function.h"
#include "Types/SlateEnums.h"
#include "Widgets/SCompoundWidget.h"

class FDragDropEvent;
class IPropertyHandle;
class SComboButton;
class UVerseClass;
struct FAssetData;

namespace UE::Editor::DataStorage::QueryStack
{
	class IRowNode;
}

// Shared building blocks for the verse object property widgets. Each kind of verse object property (e.g. entity, generic verse class) has its
// own cell and value picker built on these, see VerseEntityPropertyWidget and VerseClassPropertyWidget:
// - The cell is the property editor widget: a combo button showing the current value. Its menu holds whichever widget best matches the
//   property row for the "PropertyEditor.ValuePicker" purpose, which is the value picker of the same kind.
// - The value picker is an everything picker with a "Reference" context over existing objects and an "Instance" context over constructible
//   types. The optional property widget shows the same picker to set an optional of a verse object.

// Base class for all verse object property widgets, it holds the data for the object property row in TEDS alongside some accessors and checks.
class SVerseObjectPropertyWidgetBase : public SCompoundWidget
{
public:
	// Additional filter for the objects that can be picked for the property, on top of their type. An unset filter allows every object.
	using FReferenceFilter = TFunction<bool(const UObject* Object)>;

	// Writes a picked object to the property.
	using FObjectWriter = TFunction<void(UObject* Object)>;

	// True if an object of class Type can be assigned to a property of type Base: Type derives from Base, or implements it if Base is an interface.
	static bool IsVerseTypeCompatible(const UClass* Type, const UClass* Base);

	// True if Object is non-null, of a type that can be assigned to a property of type PickableClass and allowed by ReferenceFilter.
	static bool IsObjectCompatible(const UObject* Object, const UClass* PickableClass, const FReferenceFilter& ReferenceFilter);

	// Write Object / one object per object being edited through PropertyHandle. Works for optionals of verse objects too, which it sets.
	static void SetPropertyObjectValue(IPropertyHandle& PropertyHandle, const UObject* Object);
	static void SetPropertyObjectValues(IPropertyHandle& PropertyHandle, TConstArrayView<const UObject*> Objects);

	// Create an object of class Type outered to Outer, with the flags of an object instanced into one of Outer's properties.
	static UObject* NewSubobject(UObject* Outer, const UClass* Type);

	// Relates WidgetRow to the current scope through the WidgetScopeRelation, so the widget can resolve the scope it was constructed in later
	// If bKeepExisting is true, a scope the hosting widget already handed over is kept instead.
	static void CaptureConstructionScope(UE::Editor::DataStorage::ICoreProvider& InDataStorage, UE::Editor::DataStorage::RowHandle InWidgetRow,
		bool bKeepExisting);

	// The row of the entity owning Object through a component or its outer chain, or Object's own row when it has neither.
	// Invalid when Object belongs to a component that has no entity.
	static UE::Editor::DataStorage::RowHandle FindOwningObjectRow(const UObject* Object);

protected:
	void CommonConstruct(UE::Editor::DataStorage::ICoreProvider* InDataStorage, UE::Editor::DataStorage::RowHandle InTargetRow,
		UE::Editor::DataStorage::RowHandle InWidgetRow);

	// Read the property handle / verse class from their columns on demand (never cached).
	TSharedPtr<IPropertyHandle> GetPropertyHandle() const;
	UVerseClass* GetVerseClass() const;

	// The class of the objects that can be picked for the property. This is the property's verse class, unless the picked object is
	// written into the property in some other form (see MakeObjectWriter).
	virtual UClass* GetPickableClass() const;

	// Resolve the scope row captured at construction time (via the WidgetScopeRelation on the widget row).
	UE::Editor::DataStorage::RowHandle GetConstructionScope() const;

	// The reference filter and object writer are built from the widget's state but must not reference the widget itself: they run from query
	// stack nodes and viewport picks that outlive it once the menu hosting a picker is dismissed.

	// Additional filter for the objects that can be picked for the property, on top of their type (see IsObjectCompatible).
	virtual FReferenceFilter MakeReferenceFilter() const;

	// True if Object is non-null, of a type that can be picked for the property (see IsVerseTypeCompatible) and allowed by the reference filter.
	// Every way of assigning an object (picking, dropping) goes through this check.
	bool IsObjectCompatible(const UObject* Object) const;

	// Writes the picked object back through the property handle, see SetPropertyObjectValue.
	virtual FObjectWriter MakeObjectWriter() const;

	// Write the picked object through the object writer.
	void WriteObjectValue(UObject* Object) const;

	// Write one picked object per object being edited, in the order of the property handle's outer objects.
	virtual void WriteObjectValuePerObject(TConstArrayView<const UObject*> Objects) const;

	UE::Editor::DataStorage::ICoreProvider* DataStorage = nullptr;
	UE::Editor::DataStorage::RowHandle TargetRow = UE::Editor::DataStorage::InvalidRowHandle;
	UE::Editor::DataStorage::RowHandle WidgetRow = UE::Editor::DataStorage::InvalidRowHandle;
};

// Base class for the property editor cells: a combo button showing the current value, whose menu contains the matching value picker.
class SVerseObjectCellBase : public SVerseObjectPropertyWidgetBase
{
protected:
	TSharedRef<SWidget> MakeComboButton();

	// Wraps Content so compatible assets can be dropped onto it to assign them.
	TSharedRef<SWidget> MakeAssetDropTarget(const TSharedRef<SWidget>& Content);

	// The object the cell names for the property's current value.
	virtual const UObject* GetDisplayedObject(const UObject* Value) const;

private:
	// Builds the value picker for the combo button's menu through the "PropertyEditor.ValuePicker" purpose.
	TSharedRef<SWidget> OnGetMenuContent();
	void OnMenuOpenChanged(bool bOpen);

	FText GetPropertyValueName() const;
	FText GetPropertyValueName_Tooltip() const;

	bool OnAssetDraggedOver(TArrayView<FAssetData> InAssets, FText& OutReason) const;
	void OnAssetDropped(const FDragDropEvent& DragDropEvent, TArrayView<FAssetData> InAssets);

	TSharedPtr<SComboButton> ComboButton;
};

// Base class for the value pickers. They surface a "Reference" view over existing objects and, unless HasInstanceContext() says otherwise,
// an "Instance" view over constructible types. They source the Reference view differently, so MakeReferenceContextView() is left pure
// virtual.
class SVerseObjectPickerBase : public SVerseObjectPropertyWidgetBase
{
protected:
	// Builds the everything picker with the Reference context, and the Instance context if HasInstanceContext() returns true.
	TSharedRef<SWidget> BuildPicker();

	// Wraps Content in the background menus draw, for picker content that isn't hosted in a menu of its own. 
	static TSharedRef<SWidget> MakeMenuBackground(const TSharedRef<SWidget>& Content);

	virtual TSharedRef<SWidget> MakeReferenceContextView() = 0;

	// Whether the picker offers to create a new instance of a constructible type alongside referencing existing objects.
	virtual bool HasInstanceContext() const;

	// Builds the instance (type list) picker context, shown by all variants.
	TSharedRef<SWidget> MakeInstanceContextView();

	// Object rows under the current scope's root entity that can be assigned to the property, excluding the objects that own the
	// property to prevent self-referencing.
	TSharedRef<UE::Editor::DataStorage::QueryStack::IRowNode> MakeSceneObjectRowsNode();

	// Module-level verse constants that can be assigned to the property.
	TSharedRef<UE::Editor::DataStorage::QueryStack::IRowNode> MakeModuleInstanceRowsNode();

	// The row the Verse picker contexts resolve the editing scope against, so that editing an entity in place lands
	// on the scope the entity actually belongs to rather than on the last pushed scope.
	// In the case of multi select we simply use the first owning entity, since you aren't allowed to select entities across different scopes in
	// the same context. This may need adjustment in the future.
	UE::Editor::DataStorage::RowHandle GetScopeQueryRow() const;

	// The root entity of the editing scope the property is edited in: the level's root entity, or a prefab's root entity when editing in place.
	// Invalid when there's no editing scope.
	UE::Editor::DataStorage::RowHandle GetScopeRootRow() const;

	// The rows of the entities that (transitively) owns the property being edited.
	// Needed to resolve the editing scope while editing an entity in place and to prevent self-referencing.
	UE::Editor::DataStorage::FRowHandleArray GetOwningObjectRows() const;

	// Instance picker selection handler.
	void OnInstanceSelected(UE::Editor::DataStorage::RowHandle Row, ESelectInfo::Type SelectInfo);

	// Reference picker selection handler. It doesn't bind to this widget, since the viewport picker reports its pick after the menu hosting
	// this picker has been dismissed, and with it this widget destroyed.
	UE::Editor::DataStorage::Picker::FOnSelectionChanged MakeReferenceSelectionHandler();

	// Create a new instance of the picked type for each object being edited, in the order of the property handle's outer objects,
	// since each instance has to be outered to the object that owns it. Returns an empty array on failure.
	TArray<const UObject*> InstantiateObjectsFromTypeRow(UE::Editor::DataStorage::RowHandle TypeRow) const;

	// Write the picked objects back through the property handle and close the menu hosting this picker.
	void SetObjectValuePerObject(TConstArrayView<const UObject*> Objects);
};
