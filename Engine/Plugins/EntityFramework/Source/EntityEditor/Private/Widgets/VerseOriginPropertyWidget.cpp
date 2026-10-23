// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseOriginPropertyWidget.h"

#include "Columns/TedsPropertyNodeColumns.h"
#include "DataStorage/Queries/Conditions.h"
#include "Entity.h"
#include "Origin.h"
#include "PropertyHandle.h"
#include "Queries/VersePropertyNodeQueries.h"
#include "TransformEntityComponent.h"
#include "VerseEntityPropertyWidgetPrivate.h"
#include "Widgets/SNullWidget.h"

namespace EntityOrigin
{
	// Wraps Entities[i] in an entity_origin outered to the property handle's i-th outer object and stores them in OutOrigins.
	// OutOrigins is left empty on failure.
	void WrapEntities(const TSharedPtr<IPropertyHandle>& PropertyHandle, TConstArrayView<const UObject*> Entities, TArray<const UObject*>& OutOrigins)
	{
		OutOrigins.Reset();

		TArray<UObject*> PropertyOuters;
		if (PropertyHandle.IsValid())
		{
			PropertyHandle->GetOuterObjects(PropertyOuters);
		}
		if (PropertyOuters.IsEmpty() || PropertyOuters.Num() != Entities.Num() || PropertyOuters.Contains(nullptr))
		{
			return;
		}

		OutOrigins.Reserve(Entities.Num());
		for (int32 Index = 0; Index < Entities.Num(); ++Index)
		{
			verse::entity* Entity = const_cast<verse::entity*>(Cast<verse::entity>(Entities[Index]));
			if (!Entity)
			{
				OutOrigins.Reset();
				return;
			}

			verse::entity_origin* Origin = CastChecked<verse::entity_origin>(
				SVerseObjectPropertyWidgetBase::NewSubobject(PropertyOuters[Index], verse::entity_origin::StaticClass()));
			Origin->SetEntityNative(TNonNullPtr<verse::entity>(Entity));
			OutOrigins.Add(Origin);
		}
	}

	// Wraps the same entity once per outer object of the property handle and stores them in OutOrigins.
	void WrapEntity(const TSharedPtr<IPropertyHandle>& PropertyHandle, const UObject* Entity, TArray<const UObject*>& OutOrigins)
	{
		TArray<UObject*> PropertyOuters;
		if (PropertyHandle.IsValid())
		{
			PropertyHandle->GetOuterObjects(PropertyOuters);
		}

		TArray<const UObject*> Entities;
		Entities.Init(Entity, PropertyOuters.Num());
		WrapEntities(PropertyHandle, Entities, OutOrigins);
	}

	// True if using Object as the origin would create a circular origin dependency for any of the transforms being edited.
	bool IsCircularOrigin(const TSharedPtr<IPropertyHandle>& PropertyHandle, const UObject* Object)
	{
		if (const verse::entity* Entity = Cast<verse::entity>(Object))
		{
			TArray<UObject*> PropertyOuters;
			if (PropertyHandle.IsValid())
			{
				PropertyHandle->GetOuterObjects(PropertyOuters);
			}
			for (const UObject* PropertyOuter : PropertyOuters)
			{
				const verse::transform_component* Transform = Cast<verse::transform_component>(PropertyOuter);
				if (!Transform && PropertyOuter)
				{
					Transform = PropertyOuter->GetTypedOuter<verse::transform_component>();
				}

				if (Transform && Transform->IsOriginForEntity(Entity, verse::transform_component::EIncludeParents::Yes))
				{
					return true;
				}
			}
		}
		return false;
	}

	// Filters out entities that would create a circular origin dependency (see IsCircularOrigin).
	SVerseObjectPropertyWidgetBase::FReferenceFilter MakeCircularOriginFilter(const TSharedPtr<IPropertyHandle>& PropertyHandle)
	{
		return [WeakPropertyHandle = TWeakPtr<IPropertyHandle>(PropertyHandle)](const UObject* Object)
			{
				return !IsCircularOrigin(WeakPropertyHandle.Pin(), Object);
			};
	}

	// Writes the picked entity wrapped in an entity_origin, one per object being edited (see WrapEntity).
	SVerseObjectPropertyWidgetBase::FObjectWriter MakeOriginWriter(const TSharedPtr<IPropertyHandle>& PropertyHandle)
	{
		return [WeakPropertyHandle = TWeakPtr<IPropertyHandle>(PropertyHandle)](UObject* Object)
			{
				// Like the base, nothing is written without an object. Clearing an optional origin goes through the optional property widget.
				TSharedPtr<IPropertyHandle> PinnedPropertyHandle = WeakPropertyHandle.Pin();
				if (Object && PinnedPropertyHandle.IsValid())
				{
					TArray<const UObject*> Origins;
					WrapEntity(PinnedPropertyHandle, Object, Origins);
					SVerseObjectPropertyWidgetBase::SetPropertyObjectValues(*PinnedPropertyHandle, Origins);
				}
			};
	}
}

class SVerseOriginPropertyWidget : public SVerseEntityPropertyWidget
{
public:
	SLATE_BEGIN_ARGS(SVerseOriginPropertyWidget) {}
		SLATE_ARGUMENT(UE::Editor::DataStorage::ICoreProvider*, DataStorage)
		SLATE_ARGUMENT(UE::Editor::DataStorage::RowHandle, TargetRow)
		SLATE_ARGUMENT(UE::Editor::DataStorage::RowHandle, WidgetRow)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		ConstructEntityCell(InArgs._DataStorage, InArgs._TargetRow, InArgs._WidgetRow);
	}

protected:
	virtual UClass* GetPickableClass() const override
	{
		return verse::entity::StaticClass();
	}

	virtual FObjectWriter MakeObjectWriter() const override
	{
		return EntityOrigin::MakeOriginWriter(GetPropertyHandle());
	}

	// Wraps here as well, so every write path stores entity_origins, like the value picker
	virtual void WriteObjectValuePerObject(TConstArrayView<const UObject*> Objects) const override
	{
		TArray<const UObject*> Origins;
		EntityOrigin::WrapEntities(GetPropertyHandle(), Objects, Origins);
		SVerseEntityPropertyWidget::WriteObjectValuePerObject(Origins);
	}

	// Applies to dropped entities, like the value picker's filter does for picked ones
	virtual FReferenceFilter MakeReferenceFilter() const override
	{
		return EntityOrigin::MakeCircularOriginFilter(GetPropertyHandle());
	}

	virtual const UObject* GetDisplayedObject(const UObject* Value) const override
	{
		// Name the entity the origin refers to rather than the entity_origin wrapping it
		if (const verse::entity_origin* Origin = Cast<verse::entity_origin>(Value))
		{
			return Origin->GetEntityNative();
		}
		return Value;
	}
};

class SVerseOriginValuePicker : public SVerseEntityValuePicker
{
public:
	SLATE_BEGIN_ARGS(SVerseOriginValuePicker) {}
		SLATE_ARGUMENT(UE::Editor::DataStorage::ICoreProvider*, DataStorage)
		SLATE_ARGUMENT(UE::Editor::DataStorage::RowHandle, TargetRow)
		SLATE_ARGUMENT(UE::Editor::DataStorage::RowHandle, WidgetRow)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		ConstructEntityPicker(InArgs._DataStorage, InArgs._TargetRow, InArgs._WidgetRow);
	}

protected:
	virtual UClass* GetPickableClass() const override
	{
		return verse::entity::StaticClass();
	}

	virtual FObjectWriter MakeObjectWriter() const override
	{
		return EntityOrigin::MakeOriginWriter(GetPropertyHandle());
	}

	// Used for the entities instantiated from the "Instance" context, one per object being edited
	virtual void WriteObjectValuePerObject(TConstArrayView<const UObject*> Objects) const override
	{
		TArray<const UObject*> Origins;
		EntityOrigin::WrapEntities(GetPropertyHandle(), Objects, Origins);
		SVerseEntityValuePicker::WriteObjectValuePerObject(Origins);
	}

	// Filter out entities that would create a circular origin dependency
	virtual FReferenceFilter MakeReferenceFilter() const override
	{
		return EntityOrigin::MakeCircularOriginFilter(GetPropertyHandle());
	}
};

void UVerseOriginPropertyWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	const RowHandle CellPurpose = DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("PropertyEditor", "Cell", NAME_None).GeneratePurposeID());
	const RowHandle ValuePickerPurpose = DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("PropertyEditor", "ValuePicker", NAME_None).GeneratePurposeID());

	// Origin rows are interface rows as well, so these match one more column than the tagged verse object registrations
	// (see VerseObjectPropertyWidgetBase.h) to win over the verse interface widgets.
	DataStorageUi.RegisterWidgetFactory<FVerseOriginPropertyWidgetConstructor>(CellPurpose,
		TColumn<FPropertyNameColumn>() && TColumn<FPropertyVerseClassColumn>() && TColumn<FVerseInterfacePropertyTag>() && TColumn<FVerseOriginPropertyTag>());
	DataStorageUi.RegisterWidgetFactory<FVerseOriginValuePickerConstructor>(ValuePickerPurpose,
		TColumn<FPropertyNameColumn>() && TColumn<FPropertyVerseClassColumn>() && TColumn<FVerseInterfacePropertyTag>() && TColumn<FVerseOriginPropertyTag>());
}

FVerseOriginPropertyWidgetConstructor::FVerseOriginPropertyWidgetConstructor()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FVerseOriginPropertyWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	if (DataStorage)
	{
		SVerseObjectPropertyWidgetBase::CaptureConstructionScope(*DataStorage, WidgetRow, /*bKeepExisting=*/false);

		return SNew(SVerseOriginPropertyWidget)
			.DataStorage(DataStorage)
			.TargetRow(TargetRow)
			.WidgetRow(WidgetRow);
	}

	return SNullWidget::NullWidget;
}

FVerseOriginValuePickerConstructor::FVerseOriginValuePickerConstructor()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FVerseOriginValuePickerConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	if (DataStorage)
	{
		// The widget hosting the picker hands over its construction scope, since pickers are usually built after the scope has been popped.
		SVerseObjectPropertyWidgetBase::CaptureConstructionScope(*DataStorage, WidgetRow, /*bKeepExisting=*/true);

		return SNew(SVerseOriginValuePicker)
			.DataStorage(DataStorage)
			.TargetRow(TargetRow)
			.WidgetRow(WidgetRow);
	}

	return SNullWidget::NullWidget;
}
