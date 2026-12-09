// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseAssetPropertyWidget.h"

#include "AccessSpecifier/VerseAccessUtil.h"
#include "AssetRegistry/AssetData.h"
#include "Assets/AssetTypes.h"
#include "AssetThumbnail.h"
#include "ClassAccess/ClassAccessValidator.h"
#include "Columns/TedsPropertyNodeColumns.h"
#include "Component.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "Delegates/Delegate.h"
#include "Delegates/IDelegateInstance.h"
#include "Editor.h"
#include "Elements/Columns/TedsTypeInfoColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementDataStorageWidget.h"
#include "Elements/Framework/TypedElementMetaData.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Entity.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IAssetTools.h"
#include "IContentBrowserSingleton.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Internationalization/Text.h"
#include "IVerseAccessSpecifierProvider.h"
#include "Layout/Margin.h"
#include "Layout/Visibility.h"
#include "Misc/Attribute.h"
#include "Misc/PackageName.h"
#include "PropertyCustomizationHelpers.h"
#include "PropertyEditorClipboard.h"
#include "PropertyEditorUtils.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "PropertyHandle.h"
#include "SAssetDropTarget.h"
#include "SceneGraphEditorUtil.h"
#include "ScopedTransaction.h"
#include "SolarisLoadCompilerModule.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateColor.h"
#include "Styling/StyleDefaults.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "TedsAssetDataColumns.h"
#include "TedsAssetDataHelper.h"
#include "TedsAssetDataWidgetColumns.h"
#include "TedsTableViewerUtils.h"
#include "TedsTableViewerWidgetColumns.h"
#include "ThumbnailRendering/ThumbnailManager.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"
#include "Textures/SlateIcon.h"
#include "UObject/Class.h"
#include "UObject/GarbageCollection.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectKey.h"
#include "UObject/PropertyBagRepository.h"
#include "UObject/PropertyOptional.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "VerseAssetEditorUtils.h"
#include "VerseObjectPropertyWidgetBase.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Pickers/AssetPicker/STedsAssetPickerContext.h"
#include "Widgets/Pickers/TedsPickerDelegates.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SEverythingPicker.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "VerseAssetPropertyWidget"

namespace UE::EntityEditor::VerseAssetPick
{
	using namespace UE::Editor::DataStorage;

	EVerseAssetMatch ResolvePick(const ICoreProvider& Storage, const UStruct* BaseType, RowHandle AssetRow, const TFunction<bool(RowHandle)>& AccessFilter, const TFunction<EVerseAssetMatch(const FAssetData&)>& UnreflectedRule)
	{
		// Without the relation every asset would read as unreflected, so none is taken.
		const RelationTypeHandle Relation = Storage.FindRelationType(UE::Editor::AssetData::VerseTypeAssetRelationName);
		const RowHandle BaseRow = BaseType ? Storage.LookupMappedRow(TypeInfo::TypeMappingDomain, FMapKey(BaseType)) : InvalidRowHandle;
		if (!Storage.IsValidRelationType(Relation) || !Storage.IsRowAvailable(BaseRow) || !Storage.IsRowAvailable(AssetRow))
		{
			return EVerseAssetMatch::NotAccepted;
		}

		const RelationTypeHandle InheritsFrom = Storage.FindRelationType(TypeInfo::TypeInheritsFromRelationName);
		bool bIsReflected = false;
		bool bIsInHierarchy = false;
		bool bIsAccepted = false;
		Storage.ForEachRelationSubject(Relation, AssetRow, [&Storage, InheritsFrom, BaseRow, &AccessFilter, &bIsReflected, &bIsInHierarchy, &bIsAccepted](RowHandle Subject)
			{
				if (bIsAccepted || !Storage.HasColumns<FVerseAssetTag>(Subject))
				{
					return;
				}
				bIsReflected = true;
				if (Storage.IsDescendantOf(InheritsFrom, Subject, BaseRow, /*bIncludeSelf=*/true))
				{
					bIsInHierarchy = true;
					bIsAccepted = !AccessFilter || AccessFilter(Subject);
				}
			});

		if (bIsAccepted)
		{
			return EVerseAssetMatch::Accepted;
		}
		if (bIsReflected)
		{
			return bIsInHierarchy ? EVerseAssetMatch::NotAccessible : EVerseAssetMatch::NotAccepted;
		}

		if (!UnreflectedRule || !Storage.HasColumns<FAssetTag>(AssetRow))
		{
			return EVerseAssetMatch::NotAccepted;
		}
		const FAssetDataColumn_Experimental* AssetDataColumn = Storage.GetColumn<FAssetDataColumn_Experimental>(AssetRow);
		if (AssetDataColumn == nullptr)
		{
			return EVerseAssetMatch::NotAccepted;
		}
		// A copy, since the rule may change storage and move the column.
		const FAssetData AssetData = AssetDataColumn->AssetData;
		return UnreflectedRule(AssetData);
	}
} // namespace UE::EntityEditor::VerseAssetPick

namespace UE::Editor::DataStorage::Private
{
	// The value picker also writes through the handle of an optional of a Verse asset, so optionals resolve to the object property they hold.
	static const FObjectProperty* GetObjectProperty(const IPropertyHandle& PropertyHandle)
	{
		const FProperty* Property = PropertyHandle.IsValidHandle() ? PropertyHandle.GetProperty() : nullptr;
		if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Property))
		{
			Property = OptionalProperty->GetValueProperty();
		}
		return CastField<FObjectProperty>(Property);
	}

	// Whether the property row still has the base class the Verse asset widgets pick from.
	static bool HasBaseClass(const ICoreProvider& DataStorage, RowHandle TargetRow)
	{
		const FPropertyVerseAssetColumn* Column = DataStorage.GetColumn<FPropertyVerseAssetColumn>(TargetRow);
		return Column && Column->BaseClass.IsValid();
	}

	// The Verse access rule for picking a Verse asset row from the editing scope ScopeRow, resolved against ScopeQueryRow.
	static TFunction<bool(RowHandle)> MakeVerseAssetAccessFilter(ICoreProvider& DataStorage, RowHandle ScopeRow, RowHandle ScopeQueryRow)
	{
		using namespace UE::EntityEditor;

		const FClassAccessValidator ClassValidator = FClassAccessValidator::ForEditingScope(ScopeRow, ScopeQueryRow);
		const RowHandle ScopeVerseRow = UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(DataStorage, ScopeRow, ScopeQueryRow);

		return [Storage = &DataStorage, ScopeVerseRow, ClassValidator](FTedsRowHandle VerseAssetRow) -> bool
			{
				// A module-level instance is named rather than constructed, so the access specifier of its definition decides.
				if (Storage->HasColumns<FTypeInstanceTag>(VerseAssetRow))
				{
					return UE::EntityEditor::AccessSpecifier::CanReadValueFieldFromScope(
						*Storage, ScopeVerseRow, VerseAssetRow, UE::EntityEditor::AccessSpecifier::EVisibleAs::OwnClass).bAllowed;
				}

				const FTypedElementClassTypeInfoColumn* ClassColumn = Storage->GetColumn<FTypedElementClassTypeInfoColumn>(VerseAssetRow);
				const UClass* Class = ClassColumn ? ClassColumn->TypeInfo.Get() : nullptr;
				return Class == nullptr || CanPickClass(ClassValidator, Class, EClassAccessVerb::Construct);
			};
	}

	// The entity that would hold a reference on the edited object.
	static const verse::entity* FindOwningEntity(const UObject* EditedObject)
	{
		if (EditedObject == nullptr)
		{
			return nullptr;
		}
		if (const verse::entity* Entity = Cast<verse::entity>(EditedObject))
		{
			return Entity;
		}
		const verse::component* Component = Cast<verse::component>(EditedObject);
		if (Component == nullptr)
		{
			Component = EditedObject->GetTypedOuter<verse::component>();
		}
		return Component ? Component->GetEntity() : EditedObject->GetTypedOuter<verse::entity>();
	}

	static RowHandle LookupAssetRow(ICoreProvider& DataStorage, const FSoftObjectPath& AssetPath)
	{
		if (AssetPath.IsNull())
		{
			return InvalidRowHandle;
		}
		const RowHandle AssetRow = DataStorage.LookupMappedRow(UE::Editor::AssetData::MappingDomain, FMapKeyView(AssetPath));
		const FString AssetName = AssetPath.GetAssetName();
		if (DataStorage.IsRowAvailable(AssetRow) || AssetPath.IsSubobject() || !AssetName.EndsWith(TEXT("_C"), ESearchCase::CaseSensitive))
		{
			return AssetRow;
		}
		const FSoftObjectPath BlueprintPath(FTopLevelAssetPath(AssetPath.GetLongPackageFName(), FName(AssetName.LeftChop(2))));
		return DataStorage.LookupMappedRow(UE::Editor::AssetData::MappingDomain, FMapKeyView(BlueprintPath));
	}

	// Asset row backing a Verse asset (type or type-instance) row.
	static RowHandle GetAssetRow(const ICoreProvider& DataStorage, RelationTypeHandle VerseTypeAssetRelation, RowHandle VerseAssetRow)
	{
		if (!UE::IsSavingPackage() && !IsGarbageCollecting())
		{
			if (DataStorage.IsValidRelationType(VerseTypeAssetRelation) && DataStorage.IsRowAvailable(VerseAssetRow))
			{
				const RowHandle AssetRow = DataStorage.GetRelationObject(VerseTypeAssetRelation, VerseAssetRow);
				if (DataStorage.IsRowAvailable(AssetRow))
				{
					return AssetRow;
				}
			}
		}
		return InvalidRowHandle;
	}

	static FAssetData GetAssetData(const ICoreProvider& DataStorage, RowHandle AssetRow)
	{
		if (const FAssetDataColumn_Experimental* Column = DataStorage.GetColumn<FAssetDataColumn_Experimental>(AssetRow))
		{
			return Column->AssetData;
		}

		return FAssetData();
	}

	static void OpenAssetEditor(const FAssetData& AssetData)
	{
		UAssetEditorSubsystem* AssetEditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
		if (AssetData.IsValid() && AssetEditorSubsystem)
		{
			AssetEditorSubsystem->OpenEditorForAsset(AssetData.GetAsset());
		}
	}

	// SVerseAssetPropertyWidgetBase is the base class for all Verse asset property widgets, it holds the data for the property row in TEDS
	// alongside the value accessors and checks. The value is tracked by its asset row; Verse type rows only check a pick's access and resolve a value without an asset path.
	class SVerseAssetPropertyWidgetBase : public SCompoundWidget
	{
	protected:
		enum class EValueState : uint8
		{
			Unavailable,
			SingleValue,
			MultipleValues
		};

		using EVerseAssetMatch = UE::EntityEditor::VerseAssetPick::EVerseAssetMatch;

		void CommonConstruct(ICoreProvider* InDataStorage, RowHandle InTargetRow, RowHandle InWidgetRow);

		// Reads the property handle from its widget row.
		TSharedPtr<IPropertyHandle> GetPropertyHandle() const;
		UClass* GetBaseClass() const;
		RelationTypeHandle GetVerseTypeAssetRelation() const;
		// The editing scope this widget was constructed in, which picks are checked against.
		RowHandle GetScopeRow() const;
		// The row the editing scope is resolved against, so that editing an entity in place lands on the scope the entity belongs to.
		// Edited objects can't span editing scopes, so the entity owning the first one stands for all of them.
		RowHandle GetScopeQueryRow() const;

		// Reports the current value as its asset row; OutAssetRow is only meaningful for a single value.
		EValueState GetValueState(RowHandle& OutAssetRow) const;
		// The value held for each edited object; an unset optional or empty property reads as null.
		void GetValues(TArray<UObject*>& OutValues) const;
		// The class every edited object's value shares, or null when a value is missing or the classes differ.
		const UClass* GetUniformValueClass() const;
		RowHandle FindValueAssetRow(const UObject* Value) const;
		RowHandle GetCurrentAssetRow() const;
		FAssetData GetCurrentAssetData() const;
		// Opens the current asset in its editor.
		void OpenCurrentAssetEditor() const;
		// Whether this property takes the asset row under the picker's access rules.
		EVerseAssetMatch ResolvePick(RowHandle AssetRow) const;
		// The asset row of the asset at AssetPath when this property takes it; OutMatch tells why it doesn't.
		RowHandle FindPickableAssetRow(const FSoftObjectPath& AssetPath, EVerseAssetMatch* OutMatch = nullptr) const;

		// The Verse asset classes the property accepts.
		TArray<TObjectKey<UClass>> GetVerseAssetBaseClasses() const;
		// Wether the asset is visible and referenceable.
		const TFunction<EVerseAssetMatch(const FAssetData&)>& GetUnreflectedAssetRule() const;
		// Rebuilds the unreflected asset rule on next use.
		void ResetUnreflectedAssetRule();

		bool CanEdit() const;
		// Whether the property accepts no value at all.
		bool IsClearable() const;

		// Instantiates a wrapper for the asset row inside each edited object when this property takes it; a refused asset changes nothing.
		// Works for optionals of Verse assets too, which it sets.
		bool WriteAsset(RowHandle AssetRow);
		bool ClearValue();

		bool CanCopy() const;
		void OnCopy();
		bool CanPaste() const;
		void OnPaste();

		ICoreProvider* DataStorage = nullptr;
		RowHandle TargetRow = InvalidRowHandle;
		RowHandle WidgetRow = InvalidRowHandle;

	private:
		// Resolves the clipboard to the asset row it names when this property takes it; None resolves to an invalid row.
		bool GetClipboardAssetRow(RowHandle& OutAssetRow) const;
		// Sets each edited object's value to a new ClassToInstantiate wrapping AssetData, or to none without a class.
		bool SetValues(UClass* ClassToInstantiate, const FAssetData& AssetData, bool bCopyMatchingParams);
		void BuildUnreflectedAssetRule() const;
		// One validator per edited entity, plus a referencer-less one when an edited object has no entity.
		TArray<UE::EntityEditor::FAssetReferenceValidator> MakeAssetReferenceValidators() const;

		mutable RelationTypeHandle VerseTypeAssetRelation = InvalidRelationTypeHandle;
		mutable TFunction<EVerseAssetMatch(const FAssetData&)> UnreflectedAssetRule;
		mutable bool bUnreflectedAssetRuleBuilt = false;
	};

	class SVerseAssetPicker : public SVerseAssetPropertyWidgetBase
	{
	public:
		SLATE_BEGIN_ARGS(SVerseAssetPicker) {}
			SLATE_ARGUMENT(ICoreProvider*, DataStorage)
			SLATE_ARGUMENT(RowHandle, TargetRow)
			SLATE_ARGUMENT(RowHandle, WidgetRow)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

		virtual FReply OnPreviewKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

	private:
		FName GetSaveSettingsName() const;

		void OnSelectionChanged(RowHandle AssetRow, ESelectInfo::Type SelectInfo);

		// Write the picked asset back through the property handle and close the menu hosting this picker.
		bool CommitAssetRow(RowHandle AssetRow);

		// Actions on the current value.
		bool HasCurrentAsset() const;
		void OnOpenAssetEditor();
		void OnMenuCopy();
		void OnMenuPaste();
		bool CanClear() const;
		void OnClear();

		TSharedPtr<SWidget> PickerContext;
		RowHandle PendingAssetRow = InvalidRowHandle;
	};

	class SVerseAssetPropertyWidget : public SVerseAssetPropertyWidgetBase
	{
	public:
		SLATE_BEGIN_ARGS(SVerseAssetPropertyWidget) {}
			SLATE_ARGUMENT(ICoreProvider*, DataStorage)
			SLATE_ARGUMENT(RowHandle, TargetRow)
			SLATE_ARGUMENT(RowHandle, WidgetRow)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);
		virtual ~SVerseAssetPropertyWidget() override;

	private:
		using EParamsState = UE::VerseAssetsEditor::EVerseAssetParamsState;

		virtual void Tick(const FGeometry& AllottedGeometry, double InCurrentTime, float InDeltaTime) override;

		void RefreshAssetWidgets(RowHandle AssetRow);
		TSharedRef<SWidget> ConstructThumbnailWidget(RowHandle AssetRow);
		TSharedRef<SWidget> MakeEmptyThumbnail() const;
		TSharedRef<SWidget> MakeNoneThumbnail();
		const FSlateBrush* GetThumbnailBorderBrush() const;
		void ReleaseThumbnailRow();
		FReply OnThumbnailDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent);

		TSharedRef<SWidget> ConstructButtonStrip();
		bool CanBrowse() const;
		FText GetBrowseToolTip() const;
		const FSlateBrush* GetBrowseIcon() const;
		void OnBrowse();
		// The asset row of the first Content Browser selection if this property accepts it.
		RowHandle FindSelectedAssetRow(EVerseAssetMatch* OutMatch = nullptr) const;
		bool CanUseSelected() const;
		FText GetUseSelectedToolTip() const;
		void OnUseSelected();
		bool OnAssetDraggedOver(TArrayView<FAssetData> InAssets, FText& OutReason) const;
		void OnAssetDropped(const FDragDropEvent& DragDropEvent, TArrayView<FAssetData> InAssets);

		// Recomputes the parameters button from the edited objects' wrappers.
		void RefreshParamsState();
		EParamsState ComputeParamsState(FText& OutAssetName) const;
		EVisibility GetParamsButtonVisibility() const;
		bool IsParamsButtonEnabled() const;
		const FSlateBrush* GetParamsButtonImage() const;
		FText GetParamsButtonToolTip() const;
		FReply OnParamsButtonClicked();
		EVisibility GetMixedParamsResetButtonVisibility() const;
		FReply OnMixedParamsResetButtonClicked();
		// Enables or resets the parameters of every edited slot.
		FReply ApplyParams(bool bEnable);
		void OnVerseBuildComplete(const TSharedRef<FSolBuildResults>& BuildResults);

		FText GetValueText() const;
		// Builds the combo button menu.
		TSharedRef<SWidget> OnGetMenuContent();
		void OnMenuOpenChanged(bool bOpen);

		static constexpr int32 ThumbnailSize = 48;

		IUiProvider* DataStorageUi = nullptr;

		TSharedPtr<SComboButton> AssetComboButton;
		TSharedPtr<SBorder> ThumbnailBorder;
		TSharedPtr<SBox> ThumbnailBox;
		TSharedPtr<FAssetThumbnail> NoneThumbnail;
		// Owns the row the nested Content Browser widgets read their display settings from.
		TSharedPtr<ITedsWidget> HostWidget;
		RowHandle ThumbnailWidgetRow = InvalidRowHandle;
		RowHandle DisplayedAssetRow = InvalidRowHandle;
		TWeakObjectPtr<const UClass> DisplayedValueClass;
		EParamsState ParamsState = EParamsState::Unavailable;
		FText ParamsAssetName;
		FDelegateHandle VerseBuildCompleteHandle;
	};

	//
	// SVerseAssetPropertyWidgetBase
	//

	void SVerseAssetPropertyWidgetBase::CommonConstruct(ICoreProvider* InDataStorage, RowHandle InTargetRow, RowHandle InWidgetRow)
	{
		DataStorage = InDataStorage;
		TargetRow = InTargetRow;
		WidgetRow = InWidgetRow;
	}

	TSharedPtr<IPropertyHandle> SVerseAssetPropertyWidgetBase::GetPropertyHandle() const
	{
		if (const FPropertyHandleWidgetColumn* Column = DataStorage->GetColumn<FPropertyHandleWidgetColumn>(WidgetRow))
		{
			return Column->PropertyHandle.Pin();
		}
		return nullptr;
	}

	UClass* SVerseAssetPropertyWidgetBase::GetBaseClass() const
	{
		if (const FPropertyVerseAssetColumn* Column = DataStorage->GetColumn<FPropertyVerseAssetColumn>(TargetRow))
		{
			return const_cast<UClass*>(Column->BaseClass.Get());
		}
		return nullptr;
	}

	RelationTypeHandle SVerseAssetPropertyWidgetBase::GetVerseTypeAssetRelation() const
	{
		if (!DataStorage->IsValidRelationType(VerseTypeAssetRelation))
		{
			VerseTypeAssetRelation = DataStorage->FindRelationType(UE::Editor::AssetData::VerseTypeAssetRelationName);
		}
		return VerseTypeAssetRelation;
	}

	RowHandle SVerseAssetPropertyWidgetBase::GetScopeRow() const
	{
		return DataStorage->GetRelationObject(DataStorage->FindRelationType(IUiProvider::WidgetScopeRelationName), WidgetRow);
	}

	RowHandle SVerseAssetPropertyWidgetBase::GetScopeQueryRow() const
	{
		const TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
		if (!PropertyHandle)
		{
			return InvalidRowHandle;
		}
		TArray<UObject*> OuterObjects;
		PropertyHandle->GetOuterObjects(OuterObjects);
		const UObject* EditedObject = OuterObjects.IsEmpty() ? nullptr : OuterObjects[0];
		if (const UObject* Instance = EditedObject ? UE::FPropertyBagRepository::Get().FindInstanceForDataObject(EditedObject) : nullptr)
		{
			EditedObject = Instance;
		}
		return SVerseObjectPropertyWidgetBase::FindOwningObjectRow(EditedObject);
	}

	SVerseAssetPropertyWidgetBase::EValueState SVerseAssetPropertyWidgetBase::GetValueState(RowHandle& OutAssetRow) const
	{
		OutAssetRow = InvalidRowHandle;
		if (UE::IsSavingPackage() || IsGarbageCollecting())
		{
			return EValueState::Unavailable;
		}
		const TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
		const FObjectProperty* Property = PropertyHandle ? GetObjectProperty(*PropertyHandle) : nullptr;
		if (!Property)
		{
			return EValueState::Unavailable;
		}
		const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(PropertyHandle->GetProperty());

		EValueState State = EValueState::Unavailable;
		PropertyHandle->EnumerateConstRawData([this, Property, OptionalProperty, &OutAssetRow, &State](const void* RawData, int32 DataIndex, int32)
			{
				if (!RawData)
				{
					OutAssetRow = InvalidRowHandle;
					State = EValueState::Unavailable;
					return false;
				}
				// An unset optional holds no value.
				const void* ValueData = OptionalProperty ? OptionalProperty->GetValuePointerForReadIfSet(RawData) : RawData;
				const UObject* Object = ValueData ? Property->GetObjectPropertyValue(ValueData) : nullptr;
				const RowHandle ValueAssetRow = Object ? FindValueAssetRow(Object) : InvalidRowHandle;
				// A set value without a row cannot be compared, so it is neither a single value nor a mix.
				if (Object && ValueAssetRow == InvalidRowHandle)
				{
					OutAssetRow = InvalidRowHandle;
					State = EValueState::Unavailable;
					return false;
				}
				if (DataIndex == 0)
				{
					OutAssetRow = ValueAssetRow;
					State = EValueState::SingleValue;
				}
				else if (ValueAssetRow != OutAssetRow)
				{
					OutAssetRow = InvalidRowHandle;
					State = EValueState::MultipleValues;
					return false;
				}
				return true;
			});

		// A value whose asset row has gone cannot be shown or compared.
		if (State == EValueState::SingleValue && OutAssetRow != InvalidRowHandle && !DataStorage->IsRowAvailable(OutAssetRow))
		{
			OutAssetRow = InvalidRowHandle;
			return EValueState::Unavailable;
		}
		return State;
	}

	void SVerseAssetPropertyWidgetBase::GetValues(TArray<UObject*>& OutValues) const
	{
		OutValues.Reset();
		const TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
		const FObjectProperty* Property = PropertyHandle ? GetObjectProperty(*PropertyHandle) : nullptr;
		if (!Property)
		{
			return;
		}
		const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(PropertyHandle->GetProperty());
		OutValues.SetNumZeroed(PropertyHandle->GetNumPerObjectValues());
		PropertyHandle->EnumerateConstRawData([Property, OptionalProperty, &OutValues](const void* RawData, int32 DataIndex, int32)
			{
				const void* ValueData = RawData && OptionalProperty ? OptionalProperty->GetValuePointerForReadIfSet(RawData) : RawData;
				if (ValueData && OutValues.IsValidIndex(DataIndex))
				{
					OutValues[DataIndex] = Property->GetObjectPropertyValue(ValueData);
				}
				return true;
			});
	}

	const UClass* SVerseAssetPropertyWidgetBase::GetUniformValueClass() const
	{
		TArray<UObject*> Values;
		GetValues(Values);
		const UClass* CommonClass = nullptr;
		for (const UObject* Value : Values)
		{
			if (!Value || (CommonClass && Value->GetClass() != CommonClass))
			{
				return nullptr;
			}
			CommonClass = Value->GetClass();
		}
		return CommonClass;
	}

	RowHandle SVerseAssetPropertyWidgetBase::FindValueAssetRow(const UObject* Value) const
	{
		static const FName AssetForEditorName = "AssetForEditor";
		if (const FSoftObjectProperty* AssetProperty = FindFProperty<FSoftObjectProperty>(Value->GetClass(), AssetForEditorName))
		{
			const FSoftObjectPath AssetPath = AssetProperty->GetPropertyValue_InContainer(Value).ToSoftObjectPath();
			// A path without a row (moved asset, rows not populated yet) falls back to the class lookup.
			const RowHandle AssetRow = LookupAssetRow(*DataStorage, AssetPath);
			if (DataStorage->IsRowAvailable(AssetRow))
			{
				return AssetRow;
			}
		}
		return GetAssetRow(*DataStorage, GetVerseTypeAssetRelation(), DataStorage->LookupMappedRow(TypeInfo::TypeMappingDomain, FMapKey(Value->GetClass())));
	}

	RowHandle SVerseAssetPropertyWidgetBase::GetCurrentAssetRow() const
	{
		RowHandle AssetRow = InvalidRowHandle;
		return GetValueState(AssetRow) == EValueState::SingleValue ? AssetRow : InvalidRowHandle;
	}

	FAssetData SVerseAssetPropertyWidgetBase::GetCurrentAssetData() const
	{
		return GetAssetData(*DataStorage, GetCurrentAssetRow());
	}

	void SVerseAssetPropertyWidgetBase::OpenCurrentAssetEditor() const
	{
		OpenAssetEditor(GetCurrentAssetData());
	}

	SVerseAssetPropertyWidgetBase::EVerseAssetMatch SVerseAssetPropertyWidgetBase::ResolvePick(RowHandle AssetRow) const
	{
		return UE::EntityEditor::VerseAssetPick::ResolvePick(*DataStorage, GetBaseClass(), AssetRow,
			MakeVerseAssetAccessFilter(*DataStorage, GetScopeRow(), GetScopeQueryRow()), GetUnreflectedAssetRule());
	}

	RowHandle SVerseAssetPropertyWidgetBase::FindPickableAssetRow(const FSoftObjectPath& AssetPath, EVerseAssetMatch* OutMatch) const
	{
		const RowHandle AssetRow = LookupAssetRow(*DataStorage, AssetPath);
		const EVerseAssetMatch Match = ResolvePick(AssetRow);
		if (OutMatch)
		{
			*OutMatch = Match;
		}
		return Match == EVerseAssetMatch::Accepted ? AssetRow : InvalidRowHandle;
	}

	TArray<TObjectKey<UClass>> SVerseAssetPropertyWidgetBase::GetVerseAssetBaseClasses() const
	{
		TArray<TObjectKey<UClass>> BaseClasses;
		if (UClass* BaseClass = GetBaseClass())
		{
			// The property row's base class is either a Verse asset class or an interface that Verse asset classes implement.
			if (BaseClass->HasAnyClassFlags(CLASS_Interface))
			{
				TArray<UClass*> ImplementingClasses;
				UE::VerseAssetsEditor::GetVerseAssetClassesImplementing(BaseClass, BaseClasses, ImplementingClasses);
			}
			else
			{
				BaseClasses.Add(BaseClass);
			}
		}
		return BaseClasses;
	}

	const TFunction<SVerseAssetPropertyWidgetBase::EVerseAssetMatch(const FAssetData&)>& SVerseAssetPropertyWidgetBase::GetUnreflectedAssetRule() const
	{
		BuildUnreflectedAssetRule();
		return UnreflectedAssetRule;
	}

	void SVerseAssetPropertyWidgetBase::ResetUnreflectedAssetRule()
	{
		UnreflectedAssetRule.Reset();
		bUnreflectedAssetRuleBuilt = false;
	}

	void SVerseAssetPropertyWidgetBase::BuildUnreflectedAssetRule() const
	{
		if (bUnreflectedAssetRuleBuilt)
		{
			return;
		}
		bUnreflectedAssetRuleBuilt = true;

		TArray<TObjectKey<UClass>> BaseClasses = GetVerseAssetBaseClasses();
		if (BaseClasses.IsEmpty())
		{
			return;
		}

		UnreflectedAssetRule = [BaseClasses = MoveTemp(BaseClasses), AssetTools = &IAssetTools::Get(), ContentBrowser = &IContentBrowserSingleton::Get(),
			ReferenceValidators = MakeShared<TArray<UE::EntityEditor::FAssetReferenceValidator>>(MakeAssetReferenceValidators())](const FAssetData& AssetData)
			{
				if (UE::VerseAssetsEditor::FindUnreflectedVerseAssetBaseClass(AssetData, BaseClasses) == nullptr)
				{
					return EVerseAssetMatch::NotAccepted;
				}
				if (!AssetTools->IsAssetVisible(AssetData) || !ContentBrowser->IsAssetAccessible(FIsAssetAccessibleParams(AssetData)))
				{
					return EVerseAssetMatch::NotAccessible;
				}
				for (const UE::EntityEditor::FAssetReferenceValidator& ReferenceValidator : *ReferenceValidators)
				{
					const TValueOrError<UE::EntityEditor::FClassAccessDecision, UE::UnifiedError::FError> Access = ReferenceValidator.GetAssetAccess(AssetData);
					if (!Access.HasValue() || !Access.GetValue().IsAllowed())
					{
						return EVerseAssetMatch::NotAccessible;
					}
				}
				return EVerseAssetMatch::Accepted;
			};
	}

	TArray<UE::EntityEditor::FAssetReferenceValidator> SVerseAssetPropertyWidgetBase::MakeAssetReferenceValidators() const
	{
		using namespace UE::EntityEditor;

		TArray<UObject*> OuterObjects;
		if (const TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle())
		{
			PropertyHandle->GetOuterObjects(OuterObjects);
		}

		TArray<FAssetReferenceValidator> ReferenceValidators;
		TArray<const verse::entity*> Entities;
		bool bHasObjectWithoutEntity = OuterObjects.IsEmpty();
		for (const UObject* EditedObject : OuterObjects)
		{
			if (const UObject* Instance = EditedObject ? UE::FPropertyBagRepository::Get().FindInstanceForDataObject(EditedObject) : nullptr)
			{
				EditedObject = Instance;
			}
			const verse::entity* Entity = FindOwningEntity(EditedObject);
			if (Entity == nullptr)
			{
				bHasObjectWithoutEntity = true;
			}
			else if (!Entities.Contains(Entity))
			{
				Entities.Add(Entity);
				ReferenceValidators.Add(FAssetReferenceValidator::ForEntity(Entity));
			}
		}
		// A referencer-less context still runs the asset reference filter, unlike ForEntity without an entity.
		if (bHasObjectWithoutEntity)
		{
			ReferenceValidators.Add(FAssetReferenceValidator::ForAsset(FAssetData()));
		}
		return ReferenceValidators;
	}

	bool SVerseAssetPropertyWidgetBase::CanEdit() const
	{
		const TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
		return PropertyHandle
			&& !PropertyHandle->IsEditConst()
			&& GetBaseClass()
			&& IsEnabled()
			&& !UE::IsSavingPackage()
			&& !IsGarbageCollecting();
	}

	bool SVerseAssetPropertyWidgetBase::IsClearable() const
	{
		const TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
		const FObjectProperty* Property = PropertyHandle ? GetObjectProperty(*PropertyHandle) : nullptr;
		return Property && !Property->HasAnyPropertyFlags(CPF_NoClear | CPF_NonNullable);
	}

	bool SVerseAssetPropertyWidgetBase::WriteAsset(RowHandle AssetRow)
	{
		if (!CanEdit() || ResolvePick(AssetRow) != EVerseAssetMatch::Accepted)
		{
			return false;
		}

		// Picking the asset already held changes nothing.
		RowHandle CurrentAssetRow = InvalidRowHandle;
		if (GetValueState(CurrentAssetRow) == EValueState::SingleValue && CurrentAssetRow == AssetRow)
		{
			return true;
		}

		const FAssetData AssetData = GetAssetData(*DataStorage, AssetRow);
		bool bCopyMatchingParams = false;
		UClass* ClassToInstantiate = AssetData.IsValid() ? UE::VerseAssetsEditor::ChooseWrapperClassForAssignment(GetUniformValueClass(), GetVerseAssetBaseClasses(), AssetData, bCopyMatchingParams) : nullptr;
		return ClassToInstantiate && SetValues(ClassToInstantiate, AssetData, bCopyMatchingParams);
	}

	bool SVerseAssetPropertyWidgetBase::ClearValue()
	{
		if (!CanEdit() || !IsClearable())
		{
			return false;
		}

		RowHandle CurrentAssetRow = InvalidRowHandle;
		if (GetValueState(CurrentAssetRow) == EValueState::SingleValue && CurrentAssetRow == InvalidRowHandle)
		{
			return true;
		}
		return SetValues(nullptr, FAssetData(), /*bCopyMatchingParams*/ false);
	}

	bool SVerseAssetPropertyWidgetBase::SetValues(UClass* ClassToInstantiate, const FAssetData& AssetData, bool bCopyMatchingParams)
	{
		const TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
		if (!PropertyHandle)
		{
			return false;
		}

		// Applying the value may rebuild the owning panel and release this widget before the call returns.
		const TSharedRef<SWidget> KeepAlive = AsShared();

		// Check for Class Within.
		TArray<UObject*> OuterObjects;
		PropertyHandle->GetOuterObjects(OuterObjects);
		if (OuterObjects.IsEmpty() || OuterObjects.Num() != PropertyHandle->GetNumPerObjectValues())
		{
			return false;
		}
		for (UObject*& Outer : OuterObjects)
		{
			if (!Outer)
			{
				return false;
			}
			if (const UObject* Instance = UE::FPropertyBagRepository::Get().FindInstanceForDataObject(Outer))
			{
				Outer = const_cast<UObject*>(Instance);
			}
			// Re-check after the swap: static analysis can't see that Outer stays non-null through the reference.
			if (!Outer || (ClassToInstantiate && !Outer->IsA(ClassToInstantiate->ClassWithin)))
			{
				return false;
			}
		}

		// The wrappers being replaced, index-aligned with the outers.
		TArray<UObject*> PreviousValues;
		if (bCopyMatchingParams)
		{
			GetValues(PreviousValues);
		}

		FScopedTransaction Transaction(LOCTEXT("SetVerseAsset", "Set Verse Asset"));
		TArray<FString> PerObjectValues;
		PerObjectValues.Reserve(OuterObjects.Num());
		// Keep newly created values alive while property notifications can re-enter editor code.
		TArray<TStrongObjectPtr<UObject>> NewInstances;
		NewInstances.Reserve(OuterObjects.Num());
		for (int32 OuterIndex = 0; OuterIndex < OuterObjects.Num(); ++OuterIndex)
		{
			UObject* Outer = OuterObjects[OuterIndex];
			if (!ClassToInstantiate)
			{
				PerObjectValues.Add(PropertyEditorUtils::FormatObjectValue(*PropertyHandle, nullptr));
				continue;
			}

			UObject* Instance = UE::VerseAssetsEditor::NewVerseAsset(Outer, ClassToInstantiate, AssetData);
			if (PreviousValues.IsValidIndex(OuterIndex) && PreviousValues[OuterIndex])
			{
				UE::VerseAssetsEditor::CopyMatchingParams(PreviousValues[OuterIndex], Instance);
			}
			NewInstances.Emplace(Instance);
			PerObjectValues.Add(PropertyEditorUtils::FormatObjectValue(*PropertyHandle, Instance));
		}

		// The handle owns owner transactions, notifications, and prefab propagation.
		if (PropertyHandle->SetPerObjectValues(PerObjectValues) != FPropertyAccess::Success)
		{
			Transaction.Cancel();
			return false;
		}
		return true;
	}

	bool SVerseAssetPropertyWidgetBase::CanCopy() const
	{
		RowHandle AssetRow = InvalidRowHandle;
		return GetValueState(AssetRow) == EValueState::SingleValue && AssetRow != InvalidRowHandle;
	}

	void SVerseAssetPropertyWidgetBase::OnCopy()
	{
		RowHandle AssetRow = InvalidRowHandle;
		if (GetValueState(AssetRow) == EValueState::SingleValue && AssetRow != InvalidRowHandle)
		{
			const FAssetData AssetData = GetAssetData(*DataStorage, AssetRow);
			if (AssetData.IsValid())
			{
				FPropertyEditorClipboard::ClipboardCopy(*AssetData.GetExportTextName());
			}
		}
	}

	bool SVerseAssetPropertyWidgetBase::CanPaste() const
	{
		RowHandle AssetRow = InvalidRowHandle;
		return CanEdit() && GetClipboardAssetRow(AssetRow) && (AssetRow != InvalidRowHandle || IsClearable());
	}

	void SVerseAssetPropertyWidgetBase::OnPaste()
	{
		RowHandle AssetRow = InvalidRowHandle;
		if (CanEdit() && GetClipboardAssetRow(AssetRow))
		{
			if (AssetRow == InvalidRowHandle)
			{
				ClearValue();
			}
			else
			{
				WriteAsset(AssetRow);
			}
		}
	}

	bool SVerseAssetPropertyWidgetBase::GetClipboardAssetRow(RowHandle& OutAssetRow) const
	{
		OutAssetRow = InvalidRowHandle;

		FString ClipboardText;
		FPropertyEditorClipboard::ClipboardPaste(ClipboardText);
		FString ObjectPath = FPackageName::ExportTextPathToObjectPath(ClipboardText.TrimStartAndEnd());
		if (ObjectPath == TEXT("None"))
		{
			return true;
		}
		if (!ObjectPath.StartsWith(TEXT("/")))
		{
			return false;
		}
		// A package path names the package's main asset.
		if (!ObjectPath.Contains(TEXT(".")))
		{
			ObjectPath += TEXT(".") + FPackageName::GetShortName(ObjectPath);
		}
		// Longer text cannot name an object.
		if (ObjectPath.Len() >= NAME_SIZE)
		{
			return false;
		}

		OutAssetRow = FindPickableAssetRow(FSoftObjectPath(ObjectPath));
		return OutAssetRow != InvalidRowHandle;
	}

	//
	// SVerseAssetPicker
	//

	void SVerseAssetPicker::Construct(const FArguments& InArgs)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SVerseAssetPicker::Construct);

		CommonConstruct(InArgs._DataStorage, InArgs._TargetRow, InArgs._WidgetRow);

		TArray<FTopLevelAssetPath> RootClasses;
		UE::VerseAssetsEditor::GetVerseAssetRootClasses(GetVerseAssetBaseClasses(), RootClasses);

		// Asked for every listed asset, so the access rules are built once here.
		auto ShouldFilterAsset = [Storage = DataStorage, BaseType = GetBaseClass(),
			AccessFilter = MakeVerseAssetAccessFilter(*DataStorage, GetScopeRow(), GetScopeQueryRow()), UnreflectedRule = GetUnreflectedAssetRule()](RowHandle AssetRow)
			{
				return UE::EntityEditor::VerseAssetPick::ResolvePick(*Storage, BaseType, AssetRow, AccessFilter, UnreflectedRule) != EVerseAssetMatch::Accepted;
			};

		PickerContext = SNew(UE::Editor::AssetData::STedsAssetPickerContext)
			.RootClasses(MoveTemp(RootClasses))
			.OnShouldFilterAsset(UE::Editor::AssetData::FOnShouldFilterRow::CreateLambda(MoveTemp(ShouldFilterAsset)))
			.SaveSettingsName(GetSaveSettingsName())
			.OnSelectionChanged(UE::Editor::AssetData::FOnSelectionChanged::CreateSP(this, &SVerseAssetPicker::OnSelectionChanged));

		// The value actions live here rather than on the property cell so that every host of the picker, like unset optionals, offers them.
		FMenuBuilder MenuBuilder(false, nullptr);
		MenuBuilder.BeginSection(NAME_None, LOCTEXT("CurrentAsset", "Current Asset"));
		MenuBuilder.AddMenuEntry(LOCTEXT("Edit", "Edit"), LOCTEXT("EditToolTip", "Edit the referenced asset."),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Edit"),
			FUIAction(FExecuteAction::CreateSP(this, &SVerseAssetPicker::OnOpenAssetEditor),
				FCanExecuteAction::CreateSP(this, &SVerseAssetPicker::HasCurrentAsset)));
		MenuBuilder.AddMenuEntry(LOCTEXT("Copy", "Copy"), LOCTEXT("CopyToolTip", "Copy the referenced asset to the clipboard."),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Copy"),
			FUIAction(FExecuteAction::CreateSP(this, &SVerseAssetPicker::OnMenuCopy),
				FCanExecuteAction::CreateSP(this, &SVerseAssetPicker::CanCopy)));
		MenuBuilder.AddMenuEntry(LOCTEXT("Paste", "Paste"), LOCTEXT("PasteToolTip", "Paste an asset from the clipboard."),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Paste"),
			FUIAction(FExecuteAction::CreateSP(this, &SVerseAssetPicker::OnMenuPaste),
				FCanExecuteAction::CreateSP(this, &SVerseAssetPicker::CanPaste)));
		if (IsClearable())
		{
			MenuBuilder.AddMenuEntry(LOCTEXT("Clear", "Clear"), LOCTEXT("ClearToolTip", "Clear the asset reference."),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Delete"),
				FUIAction(FExecuteAction::CreateSP(this, &SVerseAssetPicker::OnClear),
					FCanExecuteAction::CreateSP(this, &SVerseAssetPicker::CanClear)));
		}
		MenuBuilder.EndSection();

		MenuBuilder.BeginSection(NAME_None, LOCTEXT("Browse", "Browse"));
		MenuBuilder.AddWidget(
			SNew(Picker::SEverythingPicker)
			.WidthOverride(400.0f)
			.HeightOverride(400.0f)
			.ShowTabLabelWhenSingle(false)
			+ Picker::SEverythingPicker::Context()
			.Label(LOCTEXT("VerseAssets", "Verse Assets"))
			[
				PickerContext.ToSharedRef()
			],
			FText::GetEmpty(), true);
		MenuBuilder.EndSection();

		ChildSlot
		[
			MenuBuilder.MakeWidget()
		];
	}

	FReply SVerseAssetPicker::OnPreviewKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
	{
		if (InKeyEvent.GetKey() == EKeys::Enter && PickerContext && (PickerContext->HasKeyboardFocus() || PickerContext->HasFocusedDescendants()))
		{
			if (CommitAssetRow(PendingAssetRow))
			{
				return FReply::Handled();
			}
		}
		return SVerseAssetPropertyWidgetBase::OnPreviewKeyDown(MyGeometry, InKeyEvent);
	}

	// Picker options persist per property through the same metadata asset pickers use.
	FName SVerseAssetPicker::GetSaveSettingsName() const
	{
		static const FName SettingsMetadata = "AssetViewSettingsName";
		const TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
		if (PropertyHandle && PropertyHandle->HasMetaData(SettingsMetadata))
		{
			return FName(*PropertyHandle->GetMetaData(SettingsMetadata));
		}
		return "VerseAssetPropertyPicker";
	}

	void SVerseAssetPicker::OnSelectionChanged(RowHandle AssetRow, ESelectInfo::Type SelectInfo)
	{
		PendingAssetRow = SelectInfo == ESelectInfo::Direct ? InvalidRowHandle : AssetRow;
		if (SelectInfo == ESelectInfo::OnMouseClick || SelectInfo == ESelectInfo::OnKeyPress)
		{
			CommitAssetRow(AssetRow);
		}
	}

	bool SVerseAssetPicker::CommitAssetRow(RowHandle AssetRow)
	{
		// A refused asset leaves the menu open.
		if (!CanEdit() || ResolvePick(AssetRow) != EVerseAssetMatch::Accepted)
		{
			return false;
		}

		// Write before dismissing: closing the menu releases the widget row that holds the property handle.
		const TSharedRef<SWidget> KeepAlive = AsShared();
		const bool bWritten = WriteAsset(AssetRow);

		// Dismiss whichever menu contains this picker.
		FSlateApplication::Get().DismissMenuByWidget(KeepAlive);
		return bWritten;
	}

	bool SVerseAssetPicker::HasCurrentAsset() const
	{
		return GetCurrentAssetData().IsValid();
	}

	void SVerseAssetPicker::OnOpenAssetEditor()
	{
		const FAssetData AssetData = GetCurrentAssetData();
		const TSharedRef<SWidget> KeepAlive = AsShared();
		FSlateApplication::Get().DismissMenuByWidget(KeepAlive);
		OpenAssetEditor(AssetData);
	}

	void SVerseAssetPicker::OnMenuCopy()
	{
		OnCopy();
		FSlateApplication::Get().DismissMenuByWidget(AsShared());
	}

	void SVerseAssetPicker::OnMenuPaste()
	{
		// Write before dismissing: closing the menu releases the widget row that holds the property handle.
		const TSharedRef<SWidget> KeepAlive = AsShared();
		OnPaste();
		FSlateApplication::Get().DismissMenuByWidget(KeepAlive);
	}

	bool SVerseAssetPicker::CanClear() const
	{
		if (!CanEdit() || !IsClearable())
		{
			return false;
		}
		RowHandle AssetRow = InvalidRowHandle;
		const EValueState State = GetValueState(AssetRow);
		return State == EValueState::MultipleValues || (State == EValueState::SingleValue && AssetRow != InvalidRowHandle);
	}

	void SVerseAssetPicker::OnClear()
	{
		if (CanClear())
		{
			const TSharedRef<SWidget> KeepAlive = AsShared();
			ClearValue();
			FSlateApplication::Get().DismissMenuByWidget(KeepAlive);
		}
	}

	//
	// SVerseAssetPropertyWidget
	//

	void SVerseAssetPropertyWidget::Construct(const FArguments& InArgs)
	{
		CommonConstruct(InArgs._DataStorage, InArgs._TargetRow, InArgs._WidgetRow);
		DataStorageUi = GetMutableDataStorageFeature<IUiProvider>(UiFeatureName);

		SAssignNew(AssetComboButton, SComboButton)
			.IsEnabled(TAttribute<bool>::CreateSP(this, &SVerseAssetPropertyWidget::CanEdit))
			.OnGetMenuContent(this, &SVerseAssetPropertyWidget::OnGetMenuContent)
			.OnMenuOpenChanged(this, &SVerseAssetPropertyWidget::OnMenuOpenChanged)
			.ButtonContent()
			[
				SNew(STextBlock)
				.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
				.Text(this, &SVerseAssetPropertyWidget::GetValueText)
			];

		const TSharedRef<SWidget> ValueContent = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 3.0f, 5.0f, 0.0f)
			[
				SAssignNew(ThumbnailBorder, SBorder)
				.Padding(0.0f)
				.BorderImage(FStyleDefaults::GetNoBrush())
				.OnMouseDoubleClick(this, &SVerseAssetPropertyWidget::OnThumbnailDoubleClick)
				[
					SAssignNew(ThumbnailBox, SBox)
				]
			]
			+ SHorizontalBox::Slot()
			.VAlign(VAlign_Center)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					AssetComboButton.ToSharedRef()
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Left)
				.Padding(0.0f, 2.0f, 0.0f, 0.0f)
				[
					ConstructButtonStrip()
				]
			];

		TSharedRef<SWidget> Content = ValueContent;
		if (DataStorageUi)
		{
			// The Content Browser thumbnail sizes itself from the nearest viewer-tagged ancestor in the widget hierarchy.
			HostWidget = DataStorageUi->CreateContainerTedsWidget(InvalidRowHandle);
			const RowHandle HostRow = HostWidget->GetRowHandle();
			if (DataStorage->IsRowAvailable(HostRow))
			{
				DataStorage->AddColumn<FTedsTableViewerTag>(HostRow);
				DataStorage->AddColumn(HostRow, FThumbnailSizeColumn_Experimental{ .ThumbnailSize = EThumbnailSize::Small });
				DataStorage->AddColumn(HostRow, FSizeValueColumn_Experimental{ .SizeValue = static_cast<float>(ThumbnailSize) });
				DataStorage->AddColumn(HostRow, FWidgetPaddingColumn_Experimental{ .Padding = FMargin(0.0f) });
				DataStorage->AddColumn(HostRow, FThumbnailEditModeColumn_Experimental{ .IsEditModeToggled = false });
			}
			HostWidget->SetContent(ValueContent);
			Content = HostWidget->AsWidget();
		}

		ChildSlot
		[
			SNew(SBox)
			.MinDesiredWidth(300.0f)
			[
				SNew(SAssetDropTarget)
				.OnAreAssetsAcceptableForDropWithReason(this, &SVerseAssetPropertyWidget::OnAssetDraggedOver)
				.OnAssetsDropped(this, &SVerseAssetPropertyWidget::OnAssetDropped)
				[
					Content
				]
			]
		];

		// The property editor's instance-path tooltip would otherwise mask the asset tooltips.
		SetToolTipText(TAttribute<FText>::CreateLambda([]()
			{
				return FText::GetEmpty();
			}));

		DataStorage->AddColumn(WidgetRow, FPropertyCopyPasteWidgetColumn{
			.CopyAction = MakeShared<FUIAction>(FExecuteAction::CreateSP(this, &SVerseAssetPropertyWidget::OnCopy), FCanExecuteAction::CreateSP(this, &SVerseAssetPropertyWidget::CanCopy)),
			.PasteAction = MakeShared<FUIAction>(FExecuteAction::CreateSP(this, &SVerseAssetPropertyWidget::OnPaste), FCanExecuteAction::CreateSP(this, &SVerseAssetPropertyWidget::CanPaste)) });

		if (ISolarisLoadCompilerModule::IsLoaded())
		{
			VerseBuildCompleteHandle = ISolarisLoadCompilerModule::Get().OnBuildComplete().AddSP(this, &SVerseAssetPropertyWidget::OnVerseBuildComplete);
		}

		RefreshAssetWidgets(GetCurrentAssetRow());
	}

	SVerseAssetPropertyWidget::~SVerseAssetPropertyWidget()
	{
		if (VerseBuildCompleteHandle.IsValid() && ISolarisLoadCompilerModule::IsLoaded())
		{
			ISolarisLoadCompilerModule::Get().OnBuildComplete().Remove(VerseBuildCompleteHandle);
		}
		ReleaseThumbnailRow();
	}

	void SVerseAssetPropertyWidget::Tick(const FGeometry& AllottedGeometry, double InCurrentTime, float InDeltaTime)
	{
		SVerseAssetPropertyWidgetBase::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
		if (!UE::IsSavingPackage() && !IsGarbageCollecting())
		{
			// Enabling or resetting parameters elsewhere swaps the wrapper class while the asset stays the same.
			const RowHandle AssetRow = GetCurrentAssetRow();
			if (AssetRow != DisplayedAssetRow || GetUniformValueClass() != DisplayedValueClass.Get())
			{
				RefreshAssetWidgets(AssetRow);
			}
		}
	}

	void SVerseAssetPropertyWidget::RefreshAssetWidgets(RowHandle AssetRow)
	{
		DisplayedAssetRow = AssetRow;
		DisplayedValueClass = GetUniformValueClass();
		RefreshParamsState();
		ReleaseThumbnailRow();

		const bool bHasAssetRow = DataStorage->IsRowAvailable(AssetRow);
		ThumbnailBox->SetContent(bHasAssetRow ? ConstructThumbnailWidget(AssetRow) : MakeNoneThumbnail());

		// Without an asset row the value text doubles as the tooltip.
		const RowHandle HostRow = HostWidget ? HostWidget->GetRowHandle() : InvalidRowHandle;
		const TSharedRef<SWidget> ToolTipOwners[] = { AssetComboButton.ToSharedRef(), ThumbnailBox.ToSharedRef() };
		for (const TSharedRef<SWidget>& ToolTipOwner : ToolTipOwners)
		{
			if (bHasAssetRow)
			{
				TableViewerUtils::AssignRowToolTip(ToolTipOwner, AssetRow, HostRow);
			}
			else
			{
				ToolTipOwner->SetToolTipText(TAttribute<FText>::CreateSP(this, &SVerseAssetPropertyWidget::GetValueText));
			}
		}
	}

	TSharedRef<SWidget> SVerseAssetPropertyWidget::ConstructThumbnailWidget(RowHandle AssetRow)
	{
		const RowHandle HostRow = HostWidget ? HostWidget->GetRowHandle() : InvalidRowHandle;
		if (!DataStorageUi || !DataStorage->IsRowAvailable(HostRow))
		{
			return MakeEmptyThumbnail();
		}

		// Configured like the Content Browser list rows so the value matches the browse list.
		FMetaData ThumbnailMeta;
		ThumbnailMeta.AddOrSetMutableData(TedsAssetDataHelper::MetaDataNames::GetThumbnailStatusMetaDataName(), true);
		ThumbnailMeta.AddOrSetMutableData(TedsAssetDataHelper::MetaDataNames::GetThumbnailFadeInMetaDataName(), true);
		ThumbnailMeta.AddOrSetMutableData(TedsAssetDataHelper::MetaDataNames::GetThumbnailHintTextMetaDataName(), false);
		ThumbnailMeta.AddOrSetMutableData(TedsAssetDataHelper::MetaDataNames::GetThumbnailRealTimeOnHoveredMetaDataName(), false);
		const FGenericMetaDataView ThumbnailMetaView(ThumbnailMeta);

		IUiProvider::FWidgetConstructorPtr ThumbnailConstructor;
		const RowHandle ThumbnailPurpose = DataStorageUi->FindPurpose(IUiProvider::FPurposeInfo("ContentBrowser", "Thumbnail", NAME_None).GeneratePurposeID());
		DataStorageUi->CreateWidgetConstructors(ThumbnailPurpose, IUiProvider::EMatchApproach::LongestMatch, AssetRow, ThumbnailMetaView,
			[&ThumbnailConstructor](IUiProvider::FWidgetConstructorPtr Constructor, TConstArrayView<TWeakObjectPtr<const UScriptStruct>>)
			{
				ThumbnailConstructor = MoveTemp(Constructor);
				return false;
			});
		if (!ThumbnailConstructor)
		{
			return MakeEmptyThumbnail();
		}

		ThumbnailWidgetRow = DataStorage->AddRow(DataStorageUi->GetWidgetTable());
		if (!DataStorage->IsRowAvailable(ThumbnailWidgetRow))
		{
			ThumbnailWidgetRow = InvalidRowHandle;
			return MakeEmptyThumbnail();
		}
		DataStorage->AddColumn(ThumbnailWidgetRow, FTypedElementRowReferenceColumn{ .Row = AssetRow });
		// TODO: Replace this by scopes
		DataStorage->SetParentRow(DataStorage->FindHierarchyByName(TableViewerUtils::GetWidgetHierarchyName()), ThumbnailWidgetRow, HostRow);
		// The row tooltip on the surrounding box replaces the thumbnail's own.
		TableViewerUtils::MarkAsHasRowTooltip(*DataStorage, ThumbnailWidgetRow);

		const TSharedPtr<SWidget> ThumbnailWidget = DataStorageUi->ConstructWidget(ThumbnailWidgetRow, *ThumbnailConstructor, ThumbnailMetaView);
		return ThumbnailWidget ? ThumbnailWidget.ToSharedRef() : MakeEmptyThumbnail();
	}

	TSharedRef<SWidget> SVerseAssetPropertyWidget::MakeEmptyThumbnail() const
	{
		return SNew(SBorder)
			.Padding(0.0f)
			.BorderImage(FAppStyle::GetBrush("PropertyEditor.AssetThumbnailBorder"))
			[
				SNew(SBox)
				.WidthOverride(static_cast<float>(ThumbnailSize))
				.HeightOverride(static_cast<float>(ThumbnailSize))
			];
	}

	TSharedRef<SWidget> SVerseAssetPropertyWidget::MakeNoneThumbnail()
	{
		if (!NoneThumbnail)
		{
			NoneThumbnail = MakeShared<FAssetThumbnail>(FAssetData(), ThumbnailSize, ThumbnailSize, UThumbnailManager::Get().GetSharedThumbnailPool());
		}

		FAssetThumbnailConfig ThumbnailConfig;
		ThumbnailConfig.BorderPadding = FMargin(1.0f);
		ThumbnailConfig.AssetBorderImageOverride = TAttribute<const FSlateBrush*>::CreateSP(this, &SVerseAssetPropertyWidget::GetThumbnailBorderBrush);
		const TSharedRef<SWidget> ThumbnailWidget = NoneThumbnail->MakeThumbnailWidget(ThumbnailConfig);

		ThumbnailWidget->SetToolTip(TSharedPtr<IToolTip>());

		return SNew(SBox)
			.WidthOverride(static_cast<float>(ThumbnailSize))
			.HeightOverride(static_cast<float>(ThumbnailSize))
			[
				ThumbnailWidget
			];
	}

	const FSlateBrush* SVerseAssetPropertyWidget::GetThumbnailBorderBrush() const
	{
		static const FName HoveredBorderName("PropertyEditor.AssetThumbnailBorderHovered");
		static const FName RegularBorderName("PropertyEditor.AssetThumbnailBorder");
		return ThumbnailBorder && ThumbnailBorder->IsHovered() ? FAppStyle::Get().GetBrush(HoveredBorderName) : FAppStyle::Get().GetBrush(RegularBorderName);
	}

	void SVerseAssetPropertyWidget::ReleaseThumbnailRow()
	{
		if (AreEditorDataStorageFeaturesEnabled() && DataStorage->IsRowAvailable(ThumbnailWidgetRow))
		{
			DataStorage->RemoveRow(ThumbnailWidgetRow);
		}
		ThumbnailWidgetRow = InvalidRowHandle;
	}

	FReply SVerseAssetPropertyWidget::OnThumbnailDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
	{
		OpenCurrentAssetEditor();
		return FReply::Handled();
	}

	TSharedRef<SWidget> SVerseAssetPropertyWidget::ConstructButtonStrip()
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				PropertyCustomizationHelpers::MakeUseSelectedButton(FSimpleDelegate::CreateSP(this, &SVerseAssetPropertyWidget::OnUseSelected),
					TAttribute<FText>::CreateSP(this, &SVerseAssetPropertyWidget::GetUseSelectedToolTip),
					TAttribute<bool>::CreateSP(this, &SVerseAssetPropertyWidget::CanUseSelected))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				PropertyCustomizationHelpers::MakeBrowseButton(FSimpleDelegate::CreateSP(this, &SVerseAssetPropertyWidget::OnBrowse),
					TAttribute<FText>::CreateSP(this, &SVerseAssetPropertyWidget::GetBrowseToolTip),
					TAttribute<bool>::CreateSP(this, &SVerseAssetPropertyWidget::CanBrowse),
					/*IsActor*/ false,
					TAttribute<const FSlateBrush*>::CreateSP(this, &SVerseAssetPropertyWidget::GetBrowseIcon))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ContentPadding(0.0f)
				.IsFocusable(false)
				.Visibility(this, &SVerseAssetPropertyWidget::GetParamsButtonVisibility)
				.IsEnabled(this, &SVerseAssetPropertyWidget::IsParamsButtonEnabled)
				.ToolTipText(this, &SVerseAssetPropertyWidget::GetParamsButtonToolTip)
				.OnClicked(this, &SVerseAssetPropertyWidget::OnParamsButtonClicked)
				[
					SNew(SImage)
					.Image(this, &SVerseAssetPropertyWidget::GetParamsButtonImage)
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ContentPadding(0.0f)
				.IsFocusable(false)
				.Visibility(this, &SVerseAssetPropertyWidget::GetMixedParamsResetButtonVisibility)
				.ToolTipText(LOCTEXT("ResetMixedParamsToolTip", "Mixed selection: some slots have parameters enabled. Reset parameters on every slot, returning them to a plain reference."))
				.OnClicked(this, &SVerseAssetPropertyWidget::OnMixedParamsResetButtonClicked)
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("PropertyWindow.DiffersFromDefault"))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			];
	}

	bool SVerseAssetPropertyWidget::CanBrowse() const
	{
		return GetCurrentAssetData().IsValid();
	}

	FText SVerseAssetPropertyWidget::GetBrowseToolTip() const
	{
		const FAssetData AssetData = GetCurrentAssetData();
		if (AssetData.IsValid())
		{
			return FText::Format(LOCTEXT("BrowseToolTip", "Browse to '{0}' in Content Browser (hold Alt to Open instead)"), FText::FromName(AssetData.AssetName));
		}
		return LOCTEXT("BrowseNoAssetToolTip", "No asset to browse to.");
	}

	const FSlateBrush* SVerseAssetPropertyWidget::GetBrowseIcon() const
	{
		if (IsHovered() && FSlateApplication::Get().GetModifierKeys().IsAltDown())
		{
			return FAppStyle::Get().GetBrush("Icons.Edit");
		}
		return FAppStyle::Get().GetBrush("Icons.BrowseContent");
	}

	void SVerseAssetPropertyWidget::OnBrowse()
	{
		const FAssetData AssetData = GetCurrentAssetData();
		if (!AssetData.IsValid() || !GEditor)
		{
			return;
		}
		if (FSlateApplication::Get().GetModifierKeys().IsAltDown())
		{
			OpenCurrentAssetEditor();
		}
		else
		{
			GEditor->SyncBrowserToObjects({ AssetData });
		}
	}

	RowHandle SVerseAssetPropertyWidget::FindSelectedAssetRow(EVerseAssetMatch* OutMatch) const
	{
		if (OutMatch)
		{
			*OutMatch = EVerseAssetMatch::NotAccepted;
		}
		if (!GEditor || !GetBaseClass())
		{
			return InvalidRowHandle;
		}
		TArray<FAssetData> SelectedAssets;
		GEditor->GetContentBrowserSelections(SelectedAssets);
		if (SelectedAssets.IsEmpty())
		{
			return InvalidRowHandle;
		}

		// Only the first selection is considered.
		return FindPickableAssetRow(SelectedAssets[0].GetSoftObjectPath(), OutMatch);
	}

	bool SVerseAssetPropertyWidget::CanUseSelected() const
	{
		return CanEdit() && FindSelectedAssetRow() != InvalidRowHandle;
	}

	FText SVerseAssetPropertyWidget::GetUseSelectedToolTip() const
	{
		EVerseAssetMatch Match = EVerseAssetMatch::NotAccepted;
		FindSelectedAssetRow(&Match);
		switch (Match)
		{
		case EVerseAssetMatch::Accepted:
			return LOCTEXT("UseSelectedToolTip", "Use the asset selected in the Content Browser.");
		case EVerseAssetMatch::NotAccessible:
			return LOCTEXT("UseSelectedNoAccessToolTip", "The asset selected in the Content Browser is not accessible.");
		default:
			return LOCTEXT("UseSelectedNoMatchToolTip", "Select an asset in the Content Browser that this property accepts.");
		}
	}

	void SVerseAssetPropertyWidget::OnUseSelected()
	{
		const RowHandle AssetRow = FindSelectedAssetRow();
		if (AssetRow != InvalidRowHandle)
		{
			WriteAsset(AssetRow);
		}
	}

	bool SVerseAssetPropertyWidget::OnAssetDraggedOver(TArrayView<FAssetData> InAssets, FText& OutReason) const
	{
		if (!CanEdit() || InAssets.Num() != 1)
		{
			return false;
		}
		EVerseAssetMatch Match = EVerseAssetMatch::NotAccepted;
		if (FindPickableAssetRow(InAssets[0].GetSoftObjectPath(), &Match) != InvalidRowHandle)
		{
			return true;
		}
		OutReason = Match == EVerseAssetMatch::NotAccessible
			? LOCTEXT("DropNoAccess", "This asset is not accessible.")
			: LOCTEXT("DropNoMatch", "This property does not accept this asset.");
		return false;
	}

	void SVerseAssetPropertyWidget::OnAssetDropped(const FDragDropEvent& /*DragDropEvent*/, TArrayView<FAssetData> InAssets)
	{
		const RowHandle AssetRow = CanEdit() && InAssets.Num() == 1 ? FindPickableAssetRow(InAssets[0].GetSoftObjectPath()) : InvalidRowHandle;
		if (AssetRow != InvalidRowHandle)
		{
			WriteAsset(AssetRow);
		}
	}

	void SVerseAssetPropertyWidget::RefreshParamsState()
	{
		ParamsState = ComputeParamsState(ParamsAssetName);
	}

	SVerseAssetPropertyWidget::EParamsState SVerseAssetPropertyWidget::ComputeParamsState(FText& OutAssetName) const
	{
		using namespace UE::EntityEditor;

		OutAssetName = FText::GetEmpty();
		const TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
		if (!PropertyHandle || !CanEdit() || !UE::VerseAssetsEditor::ShouldShowVerseAssetParamsInline(PropertyHandle->GetProperty()))
		{
			return EParamsState::Unavailable;
		}

		// The buttons can only describe an asset every edited object shares.
		const FAssetData AssetData = GetCurrentAssetData();
		if (!AssetData.IsValid())
		{
			return EParamsState::Unavailable;
		}
		OutAssetName = FText::FromName(AssetData.AssetName);

		TArray<UObject*> OuterObjects;
		PropertyHandle->GetOuterObjects(OuterObjects);
		const FName PropertyName = PropertyHandle->GetProperty()->GetFName();
		TArray<UE::VerseAssetsEditor::FVerseAssetSlot> Slots;
		Slots.Reserve(OuterObjects.Num());
		for (UObject* Outer : OuterObjects)
		{
			if (!Outer || !UE::VerseAssetsEditor::FindVerseAssetSlot(Outer, PropertyName, Slots.AddDefaulted_GetRef()))
			{
				return EParamsState::Unavailable;
			}
		}

		UClass* EnablingClass = nullptr;
		const EParamsState State = UE::VerseAssetsEditor::GetSlotsParamsState(Slots, EnablingClass);
		if (State != EParamsState::CanEnable && State != EParamsState::Mixed)
		{
			return State;
		}

		const FClassAccessValidator ClassValidator = FClassAccessValidator::ForEditingScope(GetScopeRow(), GetScopeQueryRow());
		if (CanPickClass(ClassValidator, EnablingClass, EClassAccessVerb::Construct))
		{
			return State;
		}
		// Without construct access a mixed selection can still be reset, which is all Enabled offers.
		return State == EParamsState::Mixed ? EParamsState::Enabled : EParamsState::Unavailable;
	}

	EVisibility SVerseAssetPropertyWidget::GetParamsButtonVisibility() const
	{
		return ParamsState == EParamsState::Unavailable ? EVisibility::Collapsed : EVisibility::Visible;
	}

	bool SVerseAssetPropertyWidget::IsParamsButtonEnabled() const
	{
		return ParamsState == EParamsState::CanEnable || ParamsState == EParamsState::Enabled || ParamsState == EParamsState::Mixed;
	}

	const FSlateBrush* SVerseAssetPropertyWidget::GetParamsButtonImage() const
	{
		switch (ParamsState)
		{
		case EParamsState::NeedsCompile:
			return FAppStyle::Get().GetBrush("Icons.Warning");
		case EParamsState::Enabled:
			return FAppStyle::Get().GetBrush("PropertyWindow.DiffersFromDefault");
		default:
			return FAppStyle::Get().GetBrush("Icons.Adjust");
		}
	}

	FText SVerseAssetPropertyWidget::GetParamsButtonToolTip() const
	{
		switch (ParamsState)
		{
		case EParamsState::NeedsCompile:
			return LOCTEXT("ParamsNeedCompileToolTip", "Verse needs to be compiled before the parameters of this asset can be enabled.");
		case EParamsState::Enabled:
			return FText::Format(LOCTEXT("ResetParamsToolTip", "Reset parameters. Removes the parameter overrides and returns the slot to a plain reference to {0}."), ParamsAssetName);
		case EParamsState::Mixed:
			return LOCTEXT("EnableMixedParamsToolTip", "Mixed selection: some slots have parameters enabled. Enable parameters on the remainder; slots that already have them keep their values.");
		default:
			return FText::Format(LOCTEXT("EnableParamsToolTip", "Enable parameters. Makes this slot a per-placement instance of {0} so its parameters can be edited below."), ParamsAssetName);
		}
	}

	FReply SVerseAssetPropertyWidget::OnParamsButtonClicked()
	{
		if (!IsParamsButtonEnabled())
		{
			return FReply::Handled();
		}
		return ApplyParams(/*bEnable*/ ParamsState != EParamsState::Enabled);
	}

	EVisibility SVerseAssetPropertyWidget::GetMixedParamsResetButtonVisibility() const
	{
		return ParamsState == EParamsState::Mixed ? EVisibility::Visible : EVisibility::Collapsed;
	}

	FReply SVerseAssetPropertyWidget::OnMixedParamsResetButtonClicked()
	{
		if (ParamsState != EParamsState::Mixed)
		{
			return FReply::Handled();
		}
		return ApplyParams(/*bEnable*/ false);
	}

	FReply SVerseAssetPropertyWidget::ApplyParams(bool bEnable)
	{
		const TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
		if (!PropertyHandle)
		{
			return FReply::Handled();
		}

		// The slot edits notify their owners one by one, so one transaction wraps them for a single undo.
		const TSharedRef<SWidget> KeepAlive = AsShared();
		TArray<UObject*> OuterObjects;
		PropertyHandle->GetOuterObjects(OuterObjects);
		const FName PropertyName = PropertyHandle->GetProperty()->GetFName();
		{
			FScopedTransaction Transaction(bEnable ? LOCTEXT("EnableParams", "Enable parameters") : LOCTEXT("ResetParams", "Reset parameters"));
			for (UObject* Outer : OuterObjects)
			{
				UE::VerseAssetsEditor::FVerseAssetSlot Slot;
				if (Outer && UE::VerseAssetsEditor::FindVerseAssetSlot(Outer, PropertyName, Slot))
				{
					if (bEnable)
					{
						UE::VerseAssetsEditor::EnableSlotParams(Slot);
					}
					else
					{
						UE::VerseAssetsEditor::ResetSlotParams(Slot);
					}
				}
			}
		}

		// The parameter rows come from the wrapper's class, so they only exist after the children are rebuilt.
		PropertyHandle->RequestRebuildChildren();
		RefreshParamsState();
		return FReply::Handled();
	}

	void SVerseAssetPropertyWidget::OnVerseBuildComplete(const TSharedRef<FSolBuildResults>& BuildResults)
	{
		ResetUnreflectedAssetRule();
		RefreshParamsState();
	}

	FText SVerseAssetPropertyWidget::GetValueText() const
	{
		RowHandle AssetRow = InvalidRowHandle;
		switch (GetValueState(AssetRow))
		{
		case EValueState::SingleValue:
			{
				const FAssetData AssetData = GetAssetData(*DataStorage, AssetRow);
				return AssetData.IsValid() ? FText::FromName(AssetData.AssetName) : LOCTEXT("None", "None");
			}
		case EValueState::MultipleValues:
			return LOCTEXT("MultipleValues", "Multiple Values");
		default:
			// Like the stock asset picker, a value that cannot be resolved reads as None.
			return LOCTEXT("None", "None");
		}
	}

	TSharedRef<SWidget> SVerseAssetPropertyWidget::OnGetMenuContent()
	{
		// Picker widget for the property row through the "PropertyEditor.ValuePicker" purpose, which also holds the value actions.
		const TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
		if (DataStorageUi && PropertyHandle)
		{
			const RowHandle PurposeRow = DataStorageUi->FindPurpose(IUiProvider::FPurposeInfo("PropertyEditor", "ValuePicker", NAME_None).GeneratePurposeID());
			const RelationTypeHandle ScopeRelation = DataStorage->FindRelationType(IUiProvider::WidgetScopeRelationName);
			const RowHandle ScopeRow = GetScopeRow();

			auto WidgetRowConfigureCallback = [this, PropertyHandle, ScopeRelation, ScopeRow](const FTypedElementWidgetConstructor&, RowHandle PickerWidgetRow,
				TConstArrayView<TWeakObjectPtr<const UScriptStruct>>)
				{
					DataStorage->AddColumn(PickerWidgetRow, FPropertyHandleWidgetColumn{ .PropertyHandle = PropertyHandle });

					// The menu is built outside of the details view's scope, so the picker gets the scope this cell was constructed in.
					if (DataStorage->IsRowAvailable(ScopeRow))
					{
						DataStorage->CreateRelation(ScopeRelation, PickerWidgetRow, ScopeRow);
					}
				};

			if (const TSharedPtr<SWidget> ValuePicker = DataStorageUi->ConstructWidget(PurposeRow, IUiProvider::EMatchApproach::LongestMatch, TargetRow,
				FMetaDataView(), WidgetRowConfigureCallback))
			{
				return ValuePicker.ToSharedRef();
			}
		}

		return SNew(SBox)
			.Padding(8.0f)
			[
				SNew(STextBlock)
				.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
				.Text(LOCTEXT("NoValuePicker", "No picker is available for this type."))
			];
	}

	void SVerseAssetPropertyWidget::OnMenuOpenChanged(bool bOpen)
	{
		if (!bOpen)
		{
			AssetComboButton->SetMenuContent(SNullWidget::NullWidget);
		}
	}
}

void UVerseAssetPropertyWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	// Both widgets match on FPropertyVerseAssetColumn next to FPropertyNameColumn so the longest match picks them over widgets that match on the Verse class alone.

	DataStorageUi.RegisterWidgetFactory<FVerseAssetPropertyWidgetConstructor>(
		DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("PropertyEditor", "Cell", NAME_None).GeneratePurposeID()),
		TColumn<FPropertyNameColumn>() && TColumn<FPropertyVerseAssetColumn>());

	// The "ValuePicker" widget.
	DataStorageUi.RegisterWidgetFactory<FVerseAssetValuePickerConstructor>(
		DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("PropertyEditor", "ValuePicker", NAME_None).GeneratePurposeID()),
		TColumn<FPropertyNameColumn>() && TColumn<FPropertyVerseAssetColumn>());
}

FVerseAssetPropertyWidgetConstructor::FVerseAssetPropertyWidgetConstructor()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FVerseAssetPropertyWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	// Without a widget the property editor falls back to its regular value widget.
	if (!DataStorage || !DataStorage->IsRowAvailable(WidgetRow) || !Private::HasBaseClass(*DataStorage, TargetRow))
	{
		return nullptr;
	}

	// The scope is only current while the details view builds its rows, so the widget keeps it for the picks it checks later.
	const RowHandle ScopeRow = Scope::GetCurrentScope();
	if (DataStorage->IsRowAvailable(ScopeRow))
	{
		DataStorage->CreateRelation(DataStorage->FindRelationType(IUiProvider::WidgetScopeRelationName), WidgetRow, ScopeRow);
	}

	return SNew(Private::SVerseAssetPropertyWidget)
		.DataStorage(DataStorage)
		.TargetRow(TargetRow)
		.WidgetRow(WidgetRow);
}

FVerseAssetValuePickerConstructor::FVerseAssetValuePickerConstructor()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FVerseAssetValuePickerConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	// Without a widget the property cell's menu shows no picker, and the optional property widget reports that none is available.
	if (!DataStorage || !DataStorage->IsRowAvailable(WidgetRow) || !Private::HasBaseClass(*DataStorage, TargetRow))
	{
		return nullptr;
	}

	// Hosts hand over the scope they were constructed in, since pickers are built after it has been popped; fall back to the current one.
	const RelationTypeHandle ScopeRelation = DataStorage->FindRelationType(IUiProvider::WidgetScopeRelationName);
	const RowHandle ScopeRow = Scope::GetCurrentScope();
	if (!DataStorage->IsRowAvailable(DataStorage->GetRelationObject(ScopeRelation, WidgetRow)) && DataStorage->IsRowAvailable(ScopeRow))
	{
		DataStorage->CreateRelation(ScopeRelation, WidgetRow, ScopeRow);
	}

	return SNew(Private::SVerseAssetPicker)
		.DataStorage(DataStorage)
		.TargetRow(TargetRow)
		.WidgetRow(WidgetRow);
}

#undef LOCTEXT_NAMESPACE
