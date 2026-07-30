// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicGeneratorSourceParameterStoreCustomization.h"

#include "AudioParameter.h"
#include "DetailWidgetRow.h"
#include "EdGraphSchema_K2.h"
#include "Framework/Application/SlateApplication.h"
#include "IDetailChildrenBuilder.h"
#include "IPropertyUtilities.h"
#include "MetasoundDataTypeGetTraits.h"
#include "MetasoundPrimitives.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "SGeneratorSourceParameterMenu.h"
#include "StructUtils/PropertyBag.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicSourceParameterRows.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSearchableComboBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SubsonicEditor"


namespace UE::Subsonic::Editor
{
	namespace StoreCustomizationPrivate
	{
		static const EPropertyBagPropertyType CustomScalarTypes[] =
		{
			EPropertyBagPropertyType::Float,
			EPropertyBagPropertyType::Int32,
			EPropertyBagPropertyType::Bool,
			EPropertyBagPropertyType::String
		};

		static FText CustomTypeLabel(EPropertyBagPropertyType Type)
		{
			using namespace Metasound;

			switch (Type)
			{
				case EPropertyBagPropertyType::Float: return GetMetasoundDataTypeDisplayText<float>();
				case EPropertyBagPropertyType::Int32: return GetMetasoundDataTypeDisplayText<int32>();
				case EPropertyBagPropertyType::Bool: return GetMetasoundDataTypeDisplayText<bool>();
				case EPropertyBagPropertyType::String: return GetMetasoundDataTypeDisplayText<FString>();
				default: return LOCTEXT("TypeUnknown", "Unknown");
			}
		}

		// Builds the FEdGraphPinType a bag type maps to, for pin-color lookup. Object types carry the
		// referenced class so the object pin color resolves; ObjectClass is null for the generic case.
		static FEdGraphPinType MakePinType(EPropertyBagPropertyType Type, const UClass* ObjectClass)
		{
			FEdGraphPinType PinType;
			switch (Type)
			{
				case EPropertyBagPropertyType::Float:
					PinType.PinCategory = UEdGraphSchema_K2::PC_Real;
					PinType.PinSubCategory = UEdGraphSchema_K2::PC_Float;
					break;
				case EPropertyBagPropertyType::Int32:
					PinType.PinCategory = UEdGraphSchema_K2::PC_Int;
					break;
				case EPropertyBagPropertyType::Bool:
					PinType.PinCategory = UEdGraphSchema_K2::PC_Boolean;
					break;
				case EPropertyBagPropertyType::String:
					PinType.PinCategory = UEdGraphSchema_K2::PC_String;
					break;
				case EPropertyBagPropertyType::Object:
					PinType.PinCategory = UEdGraphSchema_K2::PC_Object;
					PinType.PinSubCategoryObject = const_cast<UClass*>(ObjectClass ? ObjectClass : UObject::StaticClass());
					break;
				default:
					break;
			}
			return PinType;
		}

		// Pin-type color for a bag type, matching the color scheme the parameter binding menu uses so the
		// custom-parameter type pickers read consistently.
		static FSlateColor TypePinColor(EPropertyBagPropertyType Type, const UClass* ObjectClass)
		{
			if (const UEdGraphSchema_K2* Schema = GetDefault<UEdGraphSchema_K2>())
			{
				return FSlateColor(Schema->GetPinTypeColor(MakePinType(Type, ObjectClass)));
			}
			return FSlateColor::UseForeground();
		}

		// The Blueprint variable-list pin dot, tinted by the supplied color attribute.
		static TSharedRef<SWidget> MakeTypePinIcon(TAttribute<FSlateColor> Color)
		{
			return SNew(SImage)
				.Image(FAppStyle::Get().GetBrush("Kismet.VariableList.TypeIcon"))
				.ColorAndOpacity(MoveTemp(Color));
		}

		// The pending name with surrounding whitespace trimmed. Kept as a string rather than an FName so a
		// blank box stays distinguishable from a name FName folds to None (ex. "None" itself).
		static FString TrimmedParameterString(const FText& PendingName)
		{
			return PendingName.ToString().TrimStartAndEnd();
		}

		// A picker row: a colored type pin icon followed by the type label.
		static TSharedRef<SWidget> MakeTypeEntry(const FText& Label, EPropertyBagPropertyType Type, const UClass* ObjectClass)
		{
			return SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0.0f, 0.0f, 6.0f, 0.0f)
					[
						MakeTypePinIcon(TypePinColor(Type, ObjectClass))
					]
				+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock).Text(Label)
					];
		}
	} // namespace StoreCustomizationPrivate

	TSharedRef<IPropertyTypeCustomization> FSubsonicGeneratorSourceParameterStoreCustomization::MakeInstance()
	{
		return MakeShareable(new FSubsonicGeneratorSourceParameterStoreCustomization());
	}

	void FSubsonicGeneratorSourceParameterStoreCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& Utils)
	{
		using namespace StoreCustomizationPrivate;

		StructPropertyHandle = PropertyHandle;
		ParametersHandle = PropertyHandle->GetChildHandle(FGeneratorSourceParameterStore::GetParametersPropertyName());
		PropertyUtilitiesWeak = Utils.GetPropertyUtilities();

		CustomState = MakeShared<FCustomParameterState>();
		CustomState->HiddenNames = SourceParameterRows::GetHiddenParameterNames(StructPropertyHandle);

		// One flat, searchable type list: scalar value types first, then each MetaSound-registry
		// object/asset type as its own entry. The option string drives the substring filter.
		auto AddChoice = [State = CustomState](const FCustomTypeChoice& Choice)
		{
			TSharedPtr<FString> Option = MakeShared<FString>(Choice.DisplayName.ToString());
			State->ChoiceByOption.Add(Option, Choice);
			State->TypeOptions.Add(MoveTemp(Option));
		};

		for (const EPropertyBagPropertyType ScalarType : CustomScalarTypes)
		{
			FCustomTypeChoice Choice;
			Choice.DisplayName = CustomTypeLabel(ScalarType);
			Choice.Type = ScalarType;
			AddChoice(Choice);
		}

		for (const FSubsonicObjectParameterType& ObjectType : FGeneratorSourceParameterStore::GetObjectParameterTypes())
		{
			FCustomTypeChoice Choice;
			Choice.DisplayName = ObjectType.DisplayName;
			Choice.ObjectDataType = ObjectType.DataType;
			Choice.Type = EPropertyBagPropertyType::Object;
			Choice.ValueClass = ObjectType.ValueClass;
			AddChoice(Choice);
		}

		CustomState->SelectedOption = CustomState->TypeOptions.IsEmpty() ? nullptr : CustomState->TypeOptions[0];
		if (const FCustomTypeChoice* InitialChoice = CustomState->ChoiceByOption.Find(CustomState->SelectedOption))
		{
			CustomState->SelectedChoice = *InitialChoice;
		}

		HeaderRow.NameContent()
		[
			PropertyHandle->CreatePropertyNameWidget()
		];
	}

	void FSubsonicGeneratorSourceParameterStoreCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& Utils)
	{
		using namespace SourceParameterRows;

		if (!ParametersHandle.IsValid() || !ParametersHandle->IsValidHandle())
		{
			return;
		}

		FRowCallbacks Callbacks;
		Callbacks.OnRemove = FOnRemoveSourceParameter::CreateSP(this, &FSubsonicGeneratorSourceParameterStoreCustomization::OnRemoveParameter);
		Callbacks.IsResetVisible = FIsSourceParameterResetVisible::CreateSP(this, &FSubsonicGeneratorSourceParameterStoreCustomization::IsResetToDefaultVisible);
		Callbacks.OnReset = FOnResetSourceParameter::CreateSP(this, &FSubsonicGeneratorSourceParameterStoreCustomization::OnResetToDefault);

		FSourceParameterBagDetails::FConstructParams Params
		{
			.BagStructProperty = ParametersHandle,
			.SourceParametersHandle = StructPropertyHandle,
			.PropUtils = PropertyUtilitiesWeak.Pin(),
			.Callbacks = MoveTemp(Callbacks),
			.OnGetMenuContent = FOnGetContent::CreateSP(this, &FSubsonicGeneratorSourceParameterStoreCustomization::BuildSetParameterMenu),
			.IsMenuEnabled = TAttribute<bool>::Create(TAttribute<bool>::FGetter::CreateSP(this, &FSubsonicGeneratorSourceParameterStoreCustomization::CanSetParameter)),
			.OnGetCustomMenuContent = FOnGetContent::CreateSP(this, &FSubsonicGeneratorSourceParameterStoreCustomization::BuildAddCustomParameterMenu),
			.HeaderFont = Utils.GetRegularFont(),
		};
		ChildBuilder.AddCustomBuilder(MakeShared<FSourceParameterBagDetails>(MoveTemp(Params)));
	}

	TSharedRef<SWidget> FSubsonicGeneratorSourceParameterStoreCustomization::BuildSetParameterMenu()
	{
		if (!HasValidStoreHandle())
		{
			return SNullWidget::NullWidget;
		}

		void* RawPtr = nullptr;
		if (StructPropertyHandle->GetValueData(RawPtr) != FPropertyAccess::Success || !RawPtr)
		{
			return SNullWidget::NullWidget;
		}

		const FGeneratorSourceParameterStore* Store = static_cast<FGeneratorSourceParameterStore*>(RawPtr);
		return SNew(SGeneratorSourceParameterMenu)
			.GroupedCandidates(SourceParameterRows::FilterHiddenParameters(StructPropertyHandle, Store->GetBuiltInAvailableParameters()))
			.OnParameterSelected(SGeneratorSourceParameterMenu::FOnParameterSelected::CreateSP(
				this, &FSubsonicGeneratorSourceParameterStoreCustomization::OnSetParameter));
	}

	bool FSubsonicGeneratorSourceParameterStoreCustomization::CanAddCustomParameter() const
	{
		using namespace StoreCustomizationPrivate;

		// Fails closed on a stale handle: the name checks cannot run without the store, so the add must not
		// be offered rather than appearing legal and then no-opping.
		if (!CustomState.IsValid() || !HasValidStoreHandle())
		{
			return false;
		}

		if (TrimmedParameterString(CustomState->PendingName).IsEmpty())
		{
			return false;
		}

		// An object entry needs a value class from the MetaSound registry; without one there is no asset
		// type to author against.
		if (CustomState->SelectedChoice.Type == EPropertyBagPropertyType::Object
			&& CustomState->SelectedChoice.ValueClass == nullptr)
		{
			return false;
		}

		return GetCustomParameterNameError().IsEmpty();
	}

	bool FSubsonicGeneratorSourceParameterStoreCustomization::CanSetParameter() const
	{
		if (!HasValidStoreHandle())
		{
			return false;
		}

		void* RawPtr = nullptr;
		if (StructPropertyHandle->GetValueData(RawPtr) != FPropertyAccess::Success || !RawPtr)
		{
			return false;
		}

		const FGeneratorSourceParameterStore* Store = static_cast<FGeneratorSourceParameterStore*>(RawPtr);
		return !SourceParameterRows::FilterHiddenParameters(StructPropertyHandle, Store->GetBuiltInAvailableParameters()).IsEmpty();
	}

	TSharedRef<SWidget> FSubsonicGeneratorSourceParameterStoreCustomization::BuildAddCustomParameterMenu()
	{
		using namespace StoreCustomizationPrivate;

		if (!CustomState.IsValid())
		{
			return SNullWidget::NullWidget;
		}

		// This popup can outlive the customization: it sits on the Slate menu stack in its own window, and
		// a force-refresh (undo, reselection, an edit elsewhere in the tree) destroys and rebuilds the
		// customization underneath it. So every delegate holds the shared state strongly and reaches back
		// to the customization weakly. Do not "simplify" these to raw `this` captures.
		const TSharedRef<FCustomParameterState> State = CustomState.ToSharedRef();
		const TWeakPtr<FSubsonicGeneratorSourceParameterStoreCustomization> WeakSelf =
			StaticCastSharedRef<FSubsonicGeneratorSourceParameterStoreCustomization>(AsShared());

		auto AddPendingParameter = [WeakSelf]()
		{
			if (const TSharedPtr<FSubsonicGeneratorSourceParameterStoreCustomization> Self = WeakSelf.Pin())
			{
				Self->OnAddCustomParameterClicked();
			}
		};

		auto GetNameError = [WeakSelf]() -> FText
		{
			const TSharedPtr<FSubsonicGeneratorSourceParameterStoreCustomization> Self = WeakSelf.Pin();
			return Self.IsValid() ? Self->GetCustomParameterNameError() : FText::GetEmpty();
		};

		auto CanAdd = [WeakSelf]()
		{
			const TSharedPtr<FSubsonicGeneratorSourceParameterStoreCustomization> Self = WeakSelf.Pin();
			return Self.IsValid() && Self->CanAddCustomParameter();
		};

		return SNew(SBox)
			.Padding(8.0f)
			.MinDesiredWidth(260.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 0.0f, 0.0f, 4.0f)
					[
						SNew(SEditableTextBox)
						.HintText(LOCTEXT("CustomNameHint", "Parameter name"))
						.Text_Lambda([State]() { return State->PendingName; })
						.OnTextChanged_Lambda([State](const FText& NewText) { State->PendingName = NewText; })
						.OnTextCommitted_Lambda([State, AddPendingParameter](const FText& NewText, ETextCommit::Type CommitType)
						{
							State->PendingName = NewText;
							// Enter commits the name: add the parameter and dismiss the menu, matching the
							// Add button. This bypasses the button's enabled state, so the add re-validates.
							if (CommitType == ETextCommit::OnEnter)
							{
								AddPendingParameter();
							}
						})
					]
				+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 0.0f, 0.0f, 4.0f)
					[
						// OptionsSource takes a raw pointer into State, which is safe only because this
						// combo box's own delegates below capture State and so keep it alive.
						SNew(SSearchableComboBox)
						.OptionsSource(&State->TypeOptions)
						.InitiallySelectedItem(State->SelectedOption)
						.SearchVisibility(EVisibility::Visible)
						.OnGenerateWidget_Lambda([State](TSharedPtr<FString> Item) -> TSharedRef<SWidget>
						{
							if (const FCustomTypeChoice* Choice = State->ChoiceByOption.Find(Item))
							{
								return MakeTypeEntry(Choice->DisplayName, Choice->Type, Choice->ValueClass);
							}
							return SNullWidget::NullWidget;
						})
						.OnSelectionChanged_Lambda([State](TSharedPtr<FString> Item, ESelectInfo::Type)
						{
							if (const FCustomTypeChoice* Choice = State->ChoiceByOption.Find(Item))
							{
								State->SelectedOption = Item;
								State->SelectedChoice = *Choice;
							}
						})
						.Content()
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot()
								.AutoWidth()
								.VAlign(VAlign_Center)
								.Padding(0.0f, 0.0f, 6.0f, 0.0f)
								[
									MakeTypePinIcon(TAttribute<FSlateColor>::CreateLambda([State]() { return TypePinColor(State->SelectedChoice.Type, State->SelectedChoice.ValueClass); }))
								]
							+ SHorizontalBox::Slot()
								.FillWidth(1.0f)
								.VAlign(VAlign_Center)
								[
									SNew(STextBlock)
									.Text_Lambda([State]() { return State->SelectedChoice.DisplayName; })
								]
						]
					]
				+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 0.0f, 0.0f, 4.0f)
					[
						SNew(SCheckBox)
						.IsChecked_Lambda([State]() { return State->bIsArray ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
						.OnCheckStateChanged_Lambda([State](ECheckBoxState NewState) { State->bIsArray = (NewState == ECheckBoxState::Checked); })
						[
							SNew(STextBlock).Text(LOCTEXT("CustomArrayLabel", "Array"))
						]
					]
				+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 0.0f, 0.0f, 4.0f)
					[
						SNew(STextBlock)
						.AutoWrapText(true)
						.ColorAndOpacity(FStyleColors::Error)
						.Text_Lambda(GetNameError)
						.Visibility_Lambda([GetNameError]()
						{
							return GetNameError().IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
						})
					]
				+ SVerticalBox::Slot()
					.AutoHeight()
					.HAlign(HAlign_Right)
					[
						SNew(SButton)
						.IsEnabled_Lambda(CanAdd)
						.Text(LOCTEXT("AddCustomConfirm", "Add"))
						.OnClicked(this, &FSubsonicGeneratorSourceParameterStoreCustomization::OnAddCustomParameterClicked)
					]
			];
	}

	FText FSubsonicGeneratorSourceParameterStoreCustomization::GetCustomParameterNameError() const
	{
		using namespace StoreCustomizationPrivate;

		if (!CustomState.IsValid() || !HasValidStoreHandle())
		{
			return FText::GetEmpty();
		}

		const FString Trimmed = TrimmedParameterString(CustomState->PendingName);
		if (Trimmed.IsEmpty())
		{
			return FText::GetEmpty();
		}

		// FName folds "None" to NAME_None, which every downstream guard reads as "no name supplied", so the
		// add would refuse it with no visible reason.
		const FName ParamName(*Trimmed);
		if (ParamName.IsNone())
		{
			return FText::Format(
				LOCTEXT("CustomNameReserved", "'{0}' is a reserved name and cannot be used for a parameter."),
				FText::FromString(Trimmed));
		}

		// A name the owning property withholds is off-limits to the free-form flow as well. Filtering only
		// the candidate menu would leave "HiddenSourceParameters" advisory: the same parameter could be
		// authored by hand and would reach the sound identically at runtime.
		if (CustomState->HiddenNames.Contains(ParamName))
		{
			return FText::Format(
				LOCTEXT("CustomNameHidden", "'{0}' is not available on this action."),
				FText::FromName(ParamName));
		}

		// Built-ins carry group, sort-order, and description metadata the free-form flow cannot supply, so
		// authoring one by hand would produce a mis-grouped duplicate of a parameter the list already offers.
		if (FGeneratorSourceParameterStore::IsBuiltInParameterName(ParamName))
		{
			return FText::Format(
				LOCTEXT("CustomNameBuiltIn", "'{0}' is a built-in parameter. Add it from the parameter list instead."),
				FText::FromName(ParamName));
		}

		const FName SanitizedName = FInstancedPropertyBag::SanitizePropertyName(ParamName);

		TArray<const void*> RawData;
		StructPropertyHandle->AccessRawData(RawData);
		for (const void* RawPtr : RawData)
		{
			const FGeneratorSourceParameterStore* Store = static_cast<const FGeneratorSourceParameterStore*>(RawPtr);
			if (Store && Store->FindParameterInfo(SanitizedName) != nullptr)
			{
				return FText::Format(
					LOCTEXT("CustomNameInUse", "'{0}' is already set. Remove it first to change its type."),
					FText::FromName(ParamName));
			}
		}

		return FText::GetEmpty();
	}

	bool FSubsonicGeneratorSourceParameterStoreCustomization::HasValidStoreHandle() const
	{
		return StructPropertyHandle.IsValid() && StructPropertyHandle->IsValidHandle();
	}

	FReply FSubsonicGeneratorSourceParameterStoreCustomization::OnAddCustomParameterClicked()
	{
		using namespace StoreCustomizationPrivate;

		// Re-validated here rather than relying on the Add button's enabled state: Enter in the name box
		// reaches this directly.
		if (!CanAddCustomParameter() || !HasValidStoreHandle())
		{
			return FReply::Handled();
		}

		const FName ParamName(*TrimmedParameterString(CustomState->PendingName));
		const EPropertyBagContainerType Container = CustomState->bIsArray
			? EPropertyBagContainerType::Array
			: EPropertyBagContainerType::None;

		const UObject* ValueTypeObject = nullptr;
		FName ObjectDataType;
		if (CustomState->SelectedChoice.Type == EPropertyBagPropertyType::Object)
		{
			ValueTypeObject = CustomState->SelectedChoice.ValueClass;
			ObjectDataType = CustomState->SelectedChoice.ObjectDataType;
		}

		FScopedTransaction Transaction(LOCTEXT("AddCustomParameterTransaction", "Add Custom Parameter"));
		StructPropertyHandle->NotifyPreChange();

		TArray<void*> RawData;
		StructPropertyHandle->AccessRawData(RawData);
		bool bAdded = false;
		for (void* RawPtr : RawData)
		{
			if (FGeneratorSourceParameterStore* Store = static_cast<FGeneratorSourceParameterStore*>(RawPtr))
			{
				bAdded |= Store->AddCustomParameter(ParamName, CustomState->SelectedChoice.Type, Container, ValueTypeObject, ObjectDataType);
			}
		}

		StructPropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);

		CustomState->PendingName = FText::GetEmpty();
		FSlateApplication::Get().DismissAllMenus();
		if (bAdded)
		{
			RequestRefresh();
		}
		return FReply::Handled();
	}

	void FSubsonicGeneratorSourceParameterStoreCustomization::OnSetParameter(FName ParamName)
	{
		if (!HasValidStoreHandle() || ParamName.IsNone())
		{
			return;
		}

		FScopedTransaction Transaction(LOCTEXT("SetParameterTransaction", "Set Parameter"));
		StructPropertyHandle->NotifyPreChange();

		TArray<void*> RawData;
		StructPropertyHandle->AccessRawData(RawData);
		bool bAdded = false;
		for (void* RawPtr : RawData)
		{
			FGeneratorSourceParameterStore* Store = static_cast<FGeneratorSourceParameterStore*>(RawPtr);
			if (!Store)
			{
				continue;
			}

			const TMap<FName, TArray<FAvailableSourceParameter>> Available = Store->GetBuiltInAvailableParameters();
			auto FindParam = [&Available](FName ParamName) -> const FAvailableSourceParameter*
			{
				for (const TPair<FName, TArray<FAvailableSourceParameter>>& Pair : Available)
				{
					auto MatchesName = [&ParamName](const FAvailableSourceParameter& Entry)
					{
						return Entry.Info.ParameterName == ParamName;
					};
					if (const FAvailableSourceParameter* Found = Pair.Value.FindByPredicate(MatchesName))
					{
						return Found;
					}
				}

				return nullptr;
			};

			if (const FAvailableSourceParameter* Found = FindParam(ParamName))
			{
				bAdded |= Store->AddParameter(ParamName, Found->Info, Found->BagDesc, Found->InitValue);
			}
		}

		StructPropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
		if (bAdded)
		{
			RequestRefresh();
		}
	}

	void FSubsonicGeneratorSourceParameterStoreCustomization::OnRemoveParameter(FName SanitizedBagName)
	{
		if (!HasValidStoreHandle() || SanitizedBagName.IsNone())
		{
			return;
		}

		FScopedTransaction Transaction(LOCTEXT("RemoveParameterTransaction", "Remove Parameter"));
		StructPropertyHandle->NotifyPreChange();

		TArray<void*> RawData;
		StructPropertyHandle->AccessRawData(RawData);
		bool bRemoved = false;
		for (void* RawPtr : RawData)
		{
			if (FGeneratorSourceParameterStore* Store = static_cast<FGeneratorSourceParameterStore*>(RawPtr))
			{
				bRemoved |= Store->RemoveParameter(SanitizedBagName);
			}
		}

		StructPropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
		if (bRemoved)
		{
			RequestRefresh();
		}
	}

	bool FSubsonicGeneratorSourceParameterStoreCustomization::IsResetToDefaultVisible(FName SanitizedBagName)
	{
		using namespace SourceParameterRows;

		if (!HasValidStoreHandle() || SanitizedBagName.IsNone())
		{
			return false;
		}

		TArray<void*> RawData;
		StructPropertyHandle->AccessRawData(RawData);
		for (void* RawPtr : RawData)
		{
			const FGeneratorSourceParameterStore* Store = static_cast<FGeneratorSourceParameterStore*>(RawPtr);
			if (!Store)
			{
				continue;
			}

			// With no Sound, the default is the entry's type zero (neutral for the built-in controls).
			if (IsBagValueDifferentFromDefault(Store->GetConstParameters(), SanitizedBagName, FAudioParameter()))
			{
				return true;
			}
		}
		return false;
	}

	void FSubsonicGeneratorSourceParameterStoreCustomization::OnResetToDefault(FName SanitizedBagName)
	{
		using namespace SourceParameterRows;

		if (!HasValidStoreHandle() || SanitizedBagName.IsNone())
		{
			return;
		}

		FScopedTransaction Transaction(LOCTEXT("ResetParameterTransaction", "Reset Parameter to Default"));
		StructPropertyHandle->NotifyPreChange();

		TArray<void*> RawData;
		StructPropertyHandle->AccessRawData(RawData);
		for (void* RawPtr : RawData)
		{
			if (FGeneratorSourceParameterStore* Store = static_cast<FGeneratorSourceParameterStore*>(RawPtr))
			{
				ApplyDefaultToBag(Store->GetParameters(), SanitizedBagName, FAudioParameter());
			}
		}

		StructPropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
	}

	void FSubsonicGeneratorSourceParameterStoreCustomization::RequestRefresh()
	{
		if (PropertyUtilitiesWeak.IsValid())
		{
			PropertyUtilitiesWeak.Pin()->RequestForceRefresh();
		}
	}
} // namespace UE::Subsonic::Editor
#undef LOCTEXT_NAMESPACE
