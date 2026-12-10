// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Customizations/FieldNotifyDataAssetDetails.h"

#include "Blueprint/FieldNotifyDataAsset.h"
#include "CoreGlobals.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailPropertyRow.h"
#include "Misc/TransactionObjectEvent.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "FieldNotifyDataAssetDetails"

namespace UE::FieldNotifyDataAssetDetails::Private
{
	// True when the asset has a parent that declares the properties owned by OwnerClass.
	bool InheritsFromParent(const UFieldNotifyDataAsset& Asset, const UClass* OwnerClass)
	{
		const UFieldNotifyDataAsset* ParentAsset = Asset.HasValidParent() ? Asset.GetParentAsset() : nullptr;
		return ParentAsset != nullptr && OwnerClass != nullptr && ParentAsset->GetClass()->IsChildOf(OwnerClass);
	}

	bool DiffersFromClassDefault(const UFieldNotifyDataAsset& Asset, const FProperty* Property)
	{
		const UObject* Archetype = Asset.GetArchetype();
		return Property != nullptr && Archetype != nullptr && !UFieldNotifyDataAsset::IsPropertyValueIdentical(*Property, &Asset, Archetype);
	}

	void ResetToClassDefault(UFieldNotifyDataAsset& Asset, FName PropertyName)
	{
		FProperty* Property = Asset.GetClass()->FindPropertyByName(PropertyName);
		const UObject* Archetype = Asset.GetArchetype();
		if (Property == nullptr || Archetype == nullptr || UFieldNotifyDataAsset::IsPropertyValueIdentical(*Property, &Asset, Archetype))
		{
			return;
		}

		// Only inheritable properties reach here, and those exclude instanced references, so a plain copy is safe.
		Asset.PreEditChange(Property);
		Asset.Modify();
		Property->CopyCompleteValue_InContainer(&Asset, Archetype);
		FPropertyChangedEvent ChangedEvent(Property, EPropertyChangeType::ValueSet);
		Asset.PostEditChangeProperty(ChangedEvent);
	}

	// A top-level member row has no ancestor with a property. Rows inside an inline-expanded object do.
	bool IsMemberRow(const IPropertyHandle& PropertyHandle)
	{
		for (TSharedPtr<IPropertyHandle> Ancestor = PropertyHandle.GetParentHandle(); Ancestor.IsValid(); Ancestor = Ancestor->GetParentHandle())
		{
			if (Ancestor->GetProperty() != nullptr)
			{
				return false;
			}
		}
		return true;
	}

	// Set and map entries cannot be matched to the parent by position, and rows inside an inline-expanded
	// object live in another object, so both keep the stock reset to class default.
	bool KeepsStockReset(const IPropertyHandle& PropertyHandle)
	{
		for (TSharedPtr<const IPropertyHandle> Current = PropertyHandle.AsShared(); Current.IsValid() && Current->GetProperty() != nullptr; Current = Current->GetParentHandle())
		{
			const TSharedPtr<IPropertyHandle> ParentHandle = Current->GetParentHandle();
			const FProperty* ParentProperty = ParentHandle.IsValid() ? ParentHandle->GetProperty() : nullptr;
			if (ParentProperty != nullptr && (ParentProperty->IsA<FSetProperty>() || ParentProperty->IsA<FMapProperty>()))
			{
				return true;
			}

			if (ParentProperty == nullptr && ParentHandle.IsValid() && !IsMemberRow(*ParentHandle))
			{
				return true;
			}
		}
		return false;
	}

	// Finds the value a nested row shows, inside another object of the same layout. Null when an array index is out of range.
	const void* ResolveNestedValue(const IPropertyHandle& PropertyHandle, const UObject& Container)
	{
		TArray<TSharedPtr<const IPropertyHandle>> HandleChain;
		for (TSharedPtr<const IPropertyHandle> Current = PropertyHandle.AsShared(); Current.IsValid() && Current->GetProperty() != nullptr; Current = Current->GetParentHandle())
		{
			HandleChain.Add(Current);
		}

		const uint8* Address = reinterpret_cast<const uint8*>(&Container);
		for (int32 ChainIndex = HandleChain.Num() - 1; ChainIndex >= 0; --ChainIndex)
		{
			const IPropertyHandle& Node = *HandleChain[ChainIndex];
			const FProperty* Property = Node.GetProperty();
			if (Property == nullptr)
			{
				return nullptr;
			}
			const TSharedPtr<IPropertyHandle> ParentHandle = Node.GetParentHandle();
			const FProperty* ParentProperty = ParentHandle.IsValid() ? ParentHandle->GetProperty() : nullptr;
			const int32 IndexInArray = Node.GetIndexInArray();

			if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(ParentProperty); ArrayProperty && IndexInArray != INDEX_NONE)
			{
				FScriptArrayHelper ArrayHelper(ArrayProperty, Address);
				if (!ArrayHelper.IsValidIndex(IndexInArray))
				{
					return nullptr;
				}
				Address = ArrayHelper.GetRawPtr(IndexInArray);
			}
			else if (IndexInArray != INDEX_NONE && ParentProperty == Property)
			{
				// A static array element sits right after its siblings, starting from element zero.
				Address += static_cast<size_t>(Property->GetElementSize()) * IndexInArray;
			}
			else
			{
				Address = Property->ContainerPtrToValuePtr<uint8>(Address);
			}
		}
		return Address;
	}
}

TSharedRef<IDetailCustomization> FFieldNotifyDataAssetDetails::MakeInstance()
{
	return MakeShared<FFieldNotifyDataAssetDetails>();
}

FFieldNotifyDataAssetDetails::~FFieldNotifyDataAssetDetails()
{
	FCoreUObjectDelegates::OnObjectTransacted.Remove(ObjectTransactedHandle);
	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(ObjectPropertyChangedHandle);
}

void FFieldNotifyDataAssetDetails::CustomizeDetails(const TSharedPtr<IDetailLayoutBuilder>& DetailBuilder)
{
	WeakDetailBuilder = DetailBuilder;
	CustomizeDetails(*DetailBuilder);
}

void FFieldNotifyDataAssetDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	DetailBuilder.EditCategory(TEXT("Inheritance"), FText::GetEmpty(), ECategoryPriority::Important);

	// Override checkboxes only appear while a parent is set, so rebuild the layout when it changes.
	const TSharedRef<IPropertyHandle> ParentAssetHandle = DetailBuilder.GetProperty(UFieldNotifyDataAsset::GetParentAssetPropertyName(), UFieldNotifyDataAsset::StaticClass());
	ParentAssetHandle->SetOnPropertyValueChanged(FSimpleDelegate::CreateSPLambda(this, [this]()
	{
		if (const TSharedPtr<IDetailLayoutBuilder> DetailBuilderPinned = WeakDetailBuilder.Pin())
		{
			DetailBuilderPinned->ForceRefreshDetails();
		}
	}));

	if (!ObjectTransactedHandle.IsValid())
	{
		ObjectTransactedHandle = FCoreUObjectDelegates::OnObjectTransacted.AddSP(this, &FFieldNotifyDataAssetDetails::HandleObjectTransacted);
	}

	// A parent edit changes what a nested reset would restore, and it pushes into children without a transaction on them.
	if (!ObjectPropertyChangedHandle.IsValid())
	{
		ObjectPropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddSPLambda(this, [this](UObject* Object, FPropertyChangedEvent&)
		{
			if (Cast<UFieldNotifyDataAsset>(Object) != nullptr)
			{
				NestedResetVisibilityCache.Reset();
			}
		});
	}

	TArray<TWeakObjectPtr<UObject>> CustomizedObjects;
	DetailBuilder.GetObjectsBeingCustomized(CustomizedObjects);

	SelectedAssets.Reset();
	InlineToggleByProperty.Reset();
	PropertiesWithOwnEditCondition.Reset();
	bool bAnyAssetHasParent = false;
	for (const TWeakObjectPtr<UObject>& CustomizedObject : CustomizedObjects)
	{
		if (UFieldNotifyDataAsset* Asset = Cast<UFieldNotifyDataAsset>(CustomizedObject.Get()))
		{
			SelectedAssets.Add(Asset);
			bAnyAssetHasParent |= Asset->HasValidParent();
		}
	}

	if (!bAnyAssetHasParent)
	{
		return;
	}

	for (TFieldIterator<FProperty> PropertyIt(DetailBuilder.GetBaseClass()); PropertyIt; ++PropertyIt)
	{
		const FProperty* Property = *PropertyIt;
		if (!UFieldNotifyDataAsset::CanInheritProperty(*Property))
		{
			continue;
		}

		const TWeakObjectPtr<const UClass> OwnerClass = Property->GetOwnerClass();
		const auto Inherits = [&OwnerClass](const TWeakObjectPtr<UFieldNotifyDataAsset>& WeakAsset)
		{
			return WeakAsset.IsValid() && UE::FieldNotifyDataAssetDetails::Private::InheritsFromParent(*WeakAsset.Get(), OwnerClass.Get());
		};
		if (!SelectedAssets.ContainsByPredicate(Inherits))
		{
			continue;
		}

		const FName PropertyName = Property->GetFName();
		const TSharedRef<IPropertyHandle> PropertyHandle = DetailBuilder.GetProperty(PropertyName, Property->GetOwnerClass());
		if (!PropertyHandle->IsValidHandle())
		{
			continue;
		}

		IDetailPropertyRow* PropertyRow = DetailBuilder.EditDefaultProperty(PropertyHandle);
		if (PropertyRow == nullptr)
		{
			continue;
		}

		// Same checkbox as material instance parameters: unchecked rows are disabled and show the parent's value.
		static const FName EditConditionMetaName(TEXT("EditCondition"));
		static const FName InlineToggleMetaName(TEXT("InlineEditConditionToggle"));
		const FProperty* InlineToggleProperty = Property->HasMetaData(EditConditionMetaName) ? DetailBuilder.GetBaseClass()->FindPropertyByName(FName(*Property->GetMetaData(EditConditionMetaName))) : nullptr;
		if (InlineToggleProperty && (!InlineToggleProperty->HasMetaData(InlineToggleMetaName) || !UFieldNotifyDataAsset::CanInheritProperty(*InlineToggleProperty)))
		{
			InlineToggleProperty = nullptr;
		}
		const TSharedRef<IPropertyHandle> InlineToggleHandle = InlineToggleProperty ? DetailBuilder.GetProperty(InlineToggleProperty->GetFName(), InlineToggleProperty->GetOwnerClass()) : PropertyHandle;

		if (!Property->HasMetaData(EditConditionMetaName))
		{
			PropertyRow->EditCondition(
				TAttribute<bool>::CreateSP(this, &FFieldNotifyDataAssetDetails::IsPropertyEditable, PropertyName, OwnerClass),
				FOnBooleanValueChanged::CreateSP(this, &FFieldNotifyDataAssetDetails::SetPropertyOverridden, PropertyName, OwnerClass),
				ECustomEditConditionMode::Merge);
		}
		else if (InlineToggleProperty && InlineToggleHandle->IsValidHandle())
		{
			// Laid out like a material instance bool parameter: the override box owns the row and the inline toggle becomes part of the value,
			// so an override with the toggle off stays clearable. The value greys out while the toggle is off, as it did with the inline checkbox.
			InlineToggleByProperty.Add(PropertyName, InlineToggleProperty->GetFName());
			PropertyRow->EditCondition(
				TAttribute<bool>::CreateSP(this, &FFieldNotifyDataAssetDetails::IsPropertyEditable, PropertyName, OwnerClass),
				FOnBooleanValueChanged::CreateSP(this, &FFieldNotifyDataAssetDetails::SetPropertyOverridden, PropertyName, OwnerClass),
				ECustomEditConditionMode::Override);

			TSharedPtr<SWidget> NameWidget;
			TSharedPtr<SWidget> ValueWidget;
			PropertyRow->GetDefaultWidgets(NameWidget, ValueWidget);
			const TAttribute<bool> IsToggleOn = TAttribute<bool>::CreateLambda([WeakToggleHandle = TWeakPtr<IPropertyHandle>(InlineToggleHandle)]()
			{
				bool bToggleOn = true;
				const TSharedPtr<IPropertyHandle> ToggleHandle = WeakToggleHandle.Pin();
				return !ToggleHandle.IsValid() || ToggleHandle->GetValue(bToggleOn) != FPropertyAccess::Success || bToggleOn;
			});

			PropertyRow->CustomWidget(true)
				.NameContent()
				[
					NameWidget.ToSharedRef()
				]
				.ValueContent()
				.MinDesiredWidth(250.0f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0.0f, 0.0f, 4.0f, 0.0f)
					[
						InlineToggleHandle->CreatePropertyValueWidget(false)
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					[
						SNew(SBox)
						.IsEnabled(IsToggleOn)
						[
							ValueWidget.ToSharedRef()
						]
					]
				];
		}
		else
		{
			// Any other edit condition keeps its checkbox, and editing the property marks the override instead.
			PropertiesWithOwnEditCondition.Add(PropertyName);
		}

		// Inheriting assets reset to the parent and assets that own the value reset to the class default.
		// Propagates to nested struct and array rows so they reset the same way.
		PropertyRow->OverrideResetToDefault(FResetToDefaultOverride::Create(
			FIsResetToDefaultVisible::CreateSP(this, &FFieldNotifyDataAssetDetails::IsResetToParentVisible, PropertyName, OwnerClass),
			FResetToDefaultHandler::CreateSP(this, &FFieldNotifyDataAssetDetails::HandleResetToParent, PropertyName, OwnerClass),
			true));
	}
}

void FFieldNotifyDataAssetDetails::HandleObjectTransacted(UObject* Object, const FTransactionObjectEvent& TransactionEvent)
{
	// A null cast would match any selected asset that has since been destroyed.
	const UFieldNotifyDataAsset* TransactedAsset = Cast<UFieldNotifyDataAsset>(Object);
	if (TransactedAsset == nullptr || !SelectedAssets.Contains(TransactedAsset))
	{
		return;
	}

	NestedResetVisibilityCache.Reset();

	// Undo can add or remove the parent without going through the property handle.
	if (TransactionEvent.GetEventType() != ETransactionObjectEventType::UndoRedo)
	{
		return;
	}

	if (!TransactionEvent.HasPropertyChanges() || TransactionEvent.GetChangedProperties().Contains(UFieldNotifyDataAsset::GetParentAssetPropertyName()))
	{
		if (const TSharedPtr<IDetailLayoutBuilder> DetailBuilderPinned = WeakDetailBuilder.Pin())
		{
			DetailBuilderPinned->ForceRefreshDetails();
		}
	}
}

bool FFieldNotifyDataAssetDetails::IsPropertyEditable(FName PropertyName, TWeakObjectPtr<const UClass> OwnerClass) const
{
	// An edit writes to every selected asset, so one still-inheriting asset keeps the row locked.
	// A row with an inline toggle shares one override box between the value and the toggle.
	const FName* InlineToggleName = InlineToggleByProperty.Find(PropertyName);
	for (const TWeakObjectPtr<UFieldNotifyDataAsset>& WeakAsset : SelectedAssets)
	{
		const UFieldNotifyDataAsset* Asset = WeakAsset.Get();
		if (Asset && UE::FieldNotifyDataAssetDetails::Private::InheritsFromParent(*Asset, OwnerClass.Get())
			&& !Asset->IsPropertyOverridden(PropertyName) && !(InlineToggleName && Asset->IsPropertyOverridden(*InlineToggleName)))
		{
			return false;
		}
	}
	return true;
}

bool FFieldNotifyDataAssetDetails::IsPropertyOverridden(FName PropertyName, TWeakObjectPtr<const UClass> OwnerClass) const
{
	const FName* InlineToggleName = InlineToggleByProperty.Find(PropertyName);
	for (const TWeakObjectPtr<UFieldNotifyDataAsset>& WeakAsset : SelectedAssets)
	{
		const UFieldNotifyDataAsset* Asset = WeakAsset.Get();
		if (Asset && UE::FieldNotifyDataAssetDetails::Private::InheritsFromParent(*Asset, OwnerClass.Get()) && (Asset->IsPropertyOverridden(PropertyName) || (InlineToggleName && Asset->IsPropertyOverridden(*InlineToggleName))))
		{
			return true;
		}
	}
	return false;
}

void FFieldNotifyDataAssetDetails::SetPropertyOverridden(bool bOverridden, FName PropertyName, TWeakObjectPtr<const UClass> OwnerClass)
{
	const FScopedTransaction Transaction(bOverridden ? LOCTEXT("OverrideProperty", "Override Property") : LOCTEXT("ResetPropertyToParent", "Reset Property to Parent"));
	for (const TWeakObjectPtr<UFieldNotifyDataAsset>& WeakAsset : SelectedAssets)
	{
		UFieldNotifyDataAsset* Asset = WeakAsset.Get();
		if (Asset && UE::FieldNotifyDataAssetDetails::Private::InheritsFromParent(*Asset, OwnerClass.Get()))
		{
			Asset->SetPropertyOverridden(PropertyName, bOverridden);
			if (const FName* InlineToggleName = InlineToggleByProperty.Find(PropertyName))
			{
				Asset->SetPropertyOverridden(*InlineToggleName, bOverridden);
			}
		}
	}
}

bool FFieldNotifyDataAssetDetails::IsResetToParentVisible(TSharedPtr<IPropertyHandle> PropertyHandle, FName PropertyName, TWeakObjectPtr<const UClass> OwnerClass) const
{
	if (!PropertyHandle.IsValid() || UE::FieldNotifyDataAssetDetails::Private::IsMemberRow(*PropertyHandle))
	{
		// A row locked by the override checkbox disables its reset arrow, so drawing it would show a button that cannot be clicked.
		// Rows that keep a non-inline edit condition are never locked by the override checkbox.
		if (!PropertiesWithOwnEditCondition.Contains(PropertyName) && !IsPropertyEditable(PropertyName, OwnerClass))
		{
			return false;
		}

		if (IsPropertyOverridden(PropertyName, OwnerClass))
		{
			return true;
		}

		if (!OwnerClass.IsValid())
		{
			return false;
		}

		// Looked up once per poll rather than once per selected asset.
		const FName* InlineToggleName = InlineToggleByProperty.Find(PropertyName);
		const FProperty* Property = OwnerClass->FindPropertyByName(PropertyName);
		const FProperty* InlineToggleProperty = InlineToggleName ? OwnerClass->FindPropertyByName(*InlineToggleName) : nullptr;
		return SelectedAssets.ContainsByPredicate([Property, InlineToggleProperty, &OwnerClass](const TWeakObjectPtr<UFieldNotifyDataAsset>& WeakAsset)
		{
			const UFieldNotifyDataAsset* Asset = WeakAsset.Get();
			return Asset && !UE::FieldNotifyDataAssetDetails::Private::InheritsFromParent(*Asset, OwnerClass.Get()) && (UE::FieldNotifyDataAssetDetails::Private::DiffersFromClassDefault(*Asset, Property) || UE::FieldNotifyDataAssetDetails::Private::DiffersFromClassDefault(*Asset, InlineToggleProperty));
		});
	}

	// Slate polls this every frame for every nested row, so the text comparison result is reused for a few frames.
	// Edits clear the cache, and the weak handle check turns a reused handle address into a miss.
	constexpr uint64 NestedResetCacheFrames = 10;
	constexpr int32 NestedResetCacheMaxEntries = 512;
	if (NestedResetVisibilityCache.Num() > NestedResetCacheMaxEntries && LastNestedResetCachePruneFrame != GFrameCounter)
	{
		// Only dead or expired entries go, so a panel with many visible rows keeps its live ones.
		// At most one pass per frame, so a panel with more live rows than the limit does not rescan on every poll.
		LastNestedResetCachePruneFrame = GFrameCounter;
		for (auto EntryIt = NestedResetVisibilityCache.CreateIterator(); EntryIt; ++EntryIt)
		{
			if (!EntryIt.Value().Handle.IsValid() || GFrameCounter - EntryIt.Value().LastUpdateFrame >= NestedResetCacheFrames)
			{
				EntryIt.RemoveCurrent();
			}
		}
	}
	FNestedResetVisibility& CachedVisibility = NestedResetVisibilityCache.FindOrAdd(PropertyHandle.Get());
	if (CachedVisibility.Handle.Pin() == PropertyHandle && GFrameCounter - CachedVisibility.LastUpdateFrame < NestedResetCacheFrames)
	{
		return CachedVisibility.bVisible;
	}

	// A nested reset writes every selected asset, which would turn a still-inheriting one into an override.
	// Rows the parent lookup cannot reach keep the stock reset to class default.
	if (!IsPropertyEditable(PropertyName, OwnerClass))
	{
		CachedVisibility.bVisible = false;
	}
	else if (UE::FieldNotifyDataAssetDetails::Private::KeepsStockReset(*PropertyHandle))
	{
		CachedVisibility.bVisible = PropertyHandle->DiffersFromDefault();
	}
	else
	{
		CachedVisibility.bVisible = GetNestedResetValues(*PropertyHandle, OwnerClass, nullptr);
	}
	CachedVisibility.Handle = PropertyHandle;
	CachedVisibility.LastUpdateFrame = GFrameCounter;
	return CachedVisibility.bVisible;
}

void FFieldNotifyDataAssetDetails::HandleResetToParent(TSharedPtr<IPropertyHandle> PropertyHandle, FName PropertyName, TWeakObjectPtr<const UClass> OwnerClass)
{
	if (!PropertyHandle.IsValid() || UE::FieldNotifyDataAssetDetails::Private::IsMemberRow(*PropertyHandle))
	{
		const FScopedTransaction Transaction(LOCTEXT("ResetPropertyToParent", "Reset Property to Parent"));
		for (const TWeakObjectPtr<UFieldNotifyDataAsset>& WeakAsset : SelectedAssets)
		{
			UFieldNotifyDataAsset* Asset = WeakAsset.Get();
			if (Asset == nullptr)
			{
				continue;
			}

			const FName* InlineToggleName = InlineToggleByProperty.Find(PropertyName);
			if (UE::FieldNotifyDataAssetDetails::Private::InheritsFromParent(*Asset, OwnerClass.Get()))
			{
				Asset->ResetPropertyToParent(PropertyName);
				if (InlineToggleName)
				{
					Asset->ResetPropertyToParent(*InlineToggleName);
				}
			}
			else
			{
				UE::FieldNotifyDataAssetDetails::Private::ResetToClassDefault(*Asset, PropertyName);
				if (InlineToggleName)
				{
					UE::FieldNotifyDataAssetDetails::Private::ResetToClassDefault(*Asset, *InlineToggleName);
				}
			}
		}
		return;
	}

	NestedResetVisibilityCache.Reset();
	if (!IsPropertyEditable(PropertyName, OwnerClass))
	{
		return;
	}

	if (UE::FieldNotifyDataAssetDetails::Private::KeepsStockReset(*PropertyHandle))
	{
		PropertyHandle->ResetToDefault();
		return;
	}

	TArray<FString> ResetValues;
	if (GetNestedResetValues(*PropertyHandle, OwnerClass, &ResetValues))
	{
		const FScopedTransaction Transaction(LOCTEXT("ResetNestedPropertyToParent", "Reset to Parent Value"));
		PropertyHandle->SetPerObjectValues(ResetValues);
	}
}

bool FFieldNotifyDataAssetDetails::GetNestedResetValues(const IPropertyHandle& PropertyHandle, TWeakObjectPtr<const UClass> OwnerClass, TArray<FString>* OutPerObjectValues) const
{
	// A fixed-size array header row would compare and write only its first element, so its element rows handle the reset.
	const FProperty* Property = PropertyHandle.GetProperty();
	if (Property != nullptr && Property->ArrayDim > 1 && PropertyHandle.GetIndexInArray() == INDEX_NONE)
	{
		return false;
	}

	TArray<UObject*> OuterObjects;
	PropertyHandle.GetOuterObjects(OuterObjects);
	TArray<const void*> CurrentValues;
	PropertyHandle.AccessRawData(CurrentValues);
	if (Property == nullptr || UE::FieldNotifyDataAssetDetails::Private::KeepsStockReset(PropertyHandle) || CurrentValues.Num() != OuterObjects.Num())
	{
		return false;
	}

	// Inheriting assets take the parent's value and assets that own the value take the class default.
	// Values compare in memory and export in full, the same way the property handle exports, so a reset restores every field.
	bool bAnyValueDiffers = false;
	if (OutPerObjectValues)
	{
		OutPerObjectValues->SetNum(OuterObjects.Num());
	}
	for (int32 ObjectIndex = 0; ObjectIndex < OuterObjects.Num(); ++ObjectIndex)
	{
		const UFieldNotifyDataAsset* Asset = Cast<UFieldNotifyDataAsset>(OuterObjects[ObjectIndex]);
		const void* CurrentValue = CurrentValues[ObjectIndex];
		if (Asset == nullptr || CurrentValue == nullptr)
		{
			return false;
		}

		const UObject* ResetSource = UE::FieldNotifyDataAssetDetails::Private::InheritsFromParent(*Asset, OwnerClass.Get()) ? static_cast<const UObject*>(Asset->GetParentAsset()) : Asset->GetArchetype();
		const void* ResetValue = ResetSource ? UE::FieldNotifyDataAssetDetails::Private::ResolveNestedValue(PropertyHandle, *ResetSource) : nullptr;
		const void* ExportedValue = CurrentValue;
		if (ResetValue && !Property->Identical(CurrentValue, ResetValue))
		{
			ExportedValue = ResetValue;
			bAnyValueDiffers = true;
		}

		// The visibility poll only needs the answer, so the text export runs only when a reset is applied.
		if (OutPerObjectValues)
		{
			(*OutPerObjectValues)[ObjectIndex].Reset();
			Property->ExportText_Direct((*OutPerObjectValues)[ObjectIndex], ExportedValue, ExportedValue, nullptr, PPF_None);
		}
	}
	return bAnyValueDiffers;
}

#undef LOCTEXT_NAMESPACE
