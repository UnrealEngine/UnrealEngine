// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Customizations/NiagaraParameterBindingInterfaceCustomization.h"

#include "AssetOperations/NiagaraParameterBindingAssetOperations.h"
#include "AssetThumbnail.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Framework/Application/SlateApplication.h"
#include "INiagaraEditorTypeUtilities.h"
#include "NiagaraEditorModule.h"
#include "NiagaraParameterBindingInterface.h"
#include "ParameterBindings/NiagaraParameterBindingResolver.h"
#include "PropertyCustomizationHelpers.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "SGraphActionMenu.h"
#include "SNiagaraParameterEditor.h"
#include "StructUtils/StructView.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNiagaraParameterName.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NiagaraParameterBindingInterfaceCustomization"

namespace NiagaraParameterBindingInterfaceCustomizationPrivate
{
	struct FBindingAction : public FEdGraphSchemaAction
	{
		FBindingAction() : FEdGraphSchemaAction(FText(), FText(), FText(), 0) {}
		FBindingAction(FText InName, FText InTooltip) : FEdGraphSchemaAction(FText(), InName, InTooltip, 0) {}

		FNiagaraVariableBase Candidate;
	};

	bool HasConstantObject(const FNiagaraParameterBindingInterface& Binding)
	{
		const FNiagaraTypeDefinition ConstantType = Binding.AllowConstantValue() ? Binding.GetConstantTypeDef() : FNiagaraTypeDefinition();
		return ConstantType.IsValid() && ConstantType.IsUObject() && !ConstantType.IsDataInterface();
	}

	FText GetConstantText(const FNiagaraParameterBindingInterface& Binding)
	{
		if (HasConstantObject(Binding))
		{
			const UObject* ConstantObject = Binding.GetConstantObject();
			return ConstantObject != nullptr ? FText::FromString(ConstantObject->GetName()) : LOCTEXT("NoConstantObject", "None");
		}
		const FConstStructView ConstantValue = Binding.AllowConstantValue() ? Binding.GetConstantValue() : FConstStructView();
		return ConstantValue.IsValid() ? FText::FromString(Binding.GetConstantTypeDef().ToString(ConstantValue.GetMemory())) : FText();
	}

	TSharedRef<FBindingAction> MakeClearAction(const FNiagaraParameterBindingInterface& Binding)
	{
		TSharedPtr<FBindingAction> Action;
		if (HasConstantObject(Binding) || (Binding.AllowConstantValue() && Binding.GetConstantValue().IsValid()))
		{
			Action = MakeShared<FBindingAction>(
				FText::Format(LOCTEXT("ConstantFormat", "Constant Value \"{0}\""), GetConstantText(Binding)),
				LOCTEXT("ConstantTooltip", "Use user defined constant value, not bound to any parameter.")
			);
		}
		else
		{
			Action = MakeShared<FBindingAction>(LOCTEXT("None", "None"), LOCTEXT("NoneTooltip", "Not bound to any parameter."));
		}
		Action->Grouping = 1;
		return Action.ToSharedRef();
	}

	TSharedRef<FBindingAction> MakeCandidateAction(const FNiagaraVariableBase& Candidate)
	{
		const FText DisplayName = FText::FromName(Candidate.GetName());
		TSharedRef<FBindingAction> Action = MakeShared<FBindingAction>(DisplayName, FText::Format(LOCTEXT("VariableBindActionTooltip", "Bind to variable \"{0}\""), DisplayName));
		Action->Candidate = Candidate;
		return Action;
	}

	template<typename TItem, typename TToText>
	void AppendTypes(TArray<FText>& InOutLines, FText Label, const TArray<TItem>& Items, TToText ToText)
	{
		if (Items.Num() == 0)
		{
			return;
		}
		TArray<FText> Names;
		for (const TItem& Item : Items)
		{
			Names.Add(ToText(Item));
		}
		InOutLines.Add(FText::Join(FText::GetEmpty(), TArray<FText>({ Label, FText::Join(LOCTEXT("CommaSpace", ", "), Names) })));
	}
}

TSharedRef<IPropertyTypeCustomization> FNiagaraParameterBindingInterfaceCustomization::MakeInstance()
{
	return MakeShared<FNiagaraParameterBindingInterfaceCustomization>();
}

void FNiagaraParameterBindingInterfaceCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	PropertyHandle = InPropertyHandle;
	WeakOwner.Reset();
	bHasConstantEditor = false;

	TArray<UObject*> OuterObjects;
	PropertyHandle->GetOuterObjects(OuterObjects);
	const FStructProperty* StructProperty = CastField<FStructProperty>(PropertyHandle->GetProperty());
	if (OuterObjects.Num() != 1 || OuterObjects[0] == nullptr || StructProperty == nullptr || !StructProperty->Struct->IsChildOf(FNiagaraParameterBindingInterface::StaticStruct()))
	{
		HeaderRow
		.NameContent()
		[
			PropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		.MaxDesiredWidth(200.f)
		[
			SNew(STextBlock)
			.Text(StructProperty != nullptr ? StructProperty->Struct->GetDisplayNameText() : FText())
			.Font(IDetailLayoutBuilder::GetDetailFont())
		];
		return;
	}

	WeakOwner = OuterObjects[0];
	PropertyHandle->SetOnPropertyResetToDefault(FSimpleDelegate::CreateLambda([]() {}));
	PropertyHandle->MarkResetToDefaultCustomized(true);
	PropertyHandle->SetOnPropertyValueChanged(FSimpleDelegate::CreateSP(this, &FNiagaraParameterBindingInterfaceCustomization::OnBindingValueChanged));

	const FNiagaraParameterBindingInterface* Binding = GetBinding();
	if (Binding != nullptr && Binding->UsesOwnerDefault())
	{
		UE::Niagara::ParameterBindings::FResolvedParameterBinding Resolved(*OuterObjects[0], *Binding);
		if (const FNiagaraParameterBindingInterface* Default = Resolved.IsValid() ? Resolved.FindDefault() : nullptr)
		{
			DefaultBinding.InitializeAs(StructProperty->Struct, reinterpret_cast<const uint8*>(Default));
		}
	}

	TSharedRef<SHorizontalBox> ParameterPanel = SNew(SHorizontalBox);

	const FConstStructView ConstantValue = Binding != nullptr && Binding->AllowConstantValue() ? Binding->GetConstantValue() : FConstStructView();
	if (ConstantValue.IsValid())
	{
		const FNiagaraTypeDefinition ConstantTypeDef = Binding->GetConstantTypeDef();
		FNiagaraEditorModule& NiagaraEditorModule = FModuleManager::GetModuleChecked<FNiagaraEditorModule>("NiagaraEditor");
		TSharedPtr<INiagaraEditorTypeUtilities, ESPMode::ThreadSafe> TypeEditorUtilities = NiagaraEditorModule.GetTypeUtilities(ConstantTypeDef);
		if (TypeEditorUtilities.IsValid())
		{
			ConstantValueData.InitializeAs(ConstantValue.GetScriptStruct(), ConstantValue.GetMemory());

			FNiagaraInputParameterCustomization CustomizationOptions;
			CustomizationOptions.bBroadcastValueChangesOnCommitOnly = true;
			ConstantValueParameterEditor = TypeEditorUtilities->CreateParameterEditor(ConstantTypeDef, EUnit::Unspecified, CustomizationOptions);
			ConstantValueParameterEditor->UpdateInternalValueFromStruct(FConstStructView(ConstantValueData));
			ConstantValueParameterEditor->SetOnValueChanged(SNiagaraParameterEditor::FOnValueChange::CreateSP(this, &FNiagaraParameterBindingInterfaceCustomization::OnConstantValueChanged));

			bHasConstantEditor = true;
			ParameterPanel->AddSlot()
			[
				SNew(SBox)
				.HAlign(ConstantValueParameterEditor->GetHorizontalAlignment())
				.VAlign(ConstantValueParameterEditor->GetVerticalAlignment())
				.IsEnabled(this, &FNiagaraParameterBindingInterfaceCustomization::IsConstantEnabled)
				.Visibility(this, &FNiagaraParameterBindingInterfaceCustomization::GetConstantVisibility)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					[
						ConstantValueParameterEditor.ToSharedRef()
					]
					+ SHorizontalBox::Slot()
					.HAlign(HAlign_Right)
					[
						SAssignNew(ConstantComboButton, SComboButton)
						.ButtonStyle(FAppStyle::Get(), "HoverHintOnly")
						.ForegroundColor(FSlateColor::UseForeground())
						.OnGetMenuContent(this, &FNiagaraParameterBindingInterfaceCustomization::OnGetMenuContent)
						.ContentPadding(2)
						.MenuPlacement(MenuPlacement_BelowRightAnchor)
						.ToolTipText(this, &FNiagaraParameterBindingInterfaceCustomization::GetTooltipText)
					]
				]
			];
		}
	}
	else if (Binding != nullptr && NiagaraParameterBindingInterfaceCustomizationPrivate::HasConstantObject(*Binding))
	{
		ThumbnailPool = CustomizationUtils.GetThumbnailPool();
		if (!ThumbnailPool.IsValid())
		{
			ThumbnailPool = MakeShared<FAssetThumbnailPool>(1);
		}

		bHasConstantEditor = true;
		ParameterPanel->AddSlot()
		[
			// Entry boxes collapse to just the combo arrow inside the auto sized value row without a minimum width
			SNew(SBox)
			.MinDesiredWidth(250.0f)
			.VAlign(VAlign_Center)
			.IsEnabled(this, &FNiagaraParameterBindingInterfaceCustomization::IsConstantEnabled)
			.Visibility(this, &FNiagaraParameterBindingInterfaceCustomization::GetConstantVisibility)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				[
					SNew(SObjectPropertyEntryBox)
					.AllowedClass(Binding->GetConstantTypeDef().GetClass())
					.ObjectPath(this, &FNiagaraParameterBindingInterfaceCustomization::GetConstantObjectPath)
					.OnObjectChanged(this, &FNiagaraParameterBindingInterfaceCustomization::OnConstantObjectChanged)
					.ThumbnailPool(ThumbnailPool)
					.DisplayThumbnail(true)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.HAlign(HAlign_Right)
				[
					SAssignNew(ConstantComboButton, SComboButton)
					.ButtonStyle(FAppStyle::Get(), "HoverHintOnly")
					.ForegroundColor(FSlateColor::UseForeground())
					.OnGetMenuContent(this, &FNiagaraParameterBindingInterfaceCustomization::OnGetMenuContent)
					.ContentPadding(2)
					.MenuPlacement(MenuPlacement_BelowRightAnchor)
					.ToolTipText(this, &FNiagaraParameterBindingInterfaceCustomization::GetTooltipText)
				]
			]
		];
	}

	ParameterPanel->AddSlot()
	.AutoWidth()
	[
		SAssignNew(BindingComboButton, SComboButton)
		.ContentPadding(2)
		.IsEnabled(this, &FNiagaraParameterBindingInterfaceCustomization::IsBindingEnabled)
		.Visibility(this, &FNiagaraParameterBindingInterfaceCustomization::GetBindingVisibility)
		.OnGetMenuContent(this, &FNiagaraParameterBindingInterfaceCustomization::OnGetMenuContent)
		.ButtonContent()
		[
			SNew(SNiagaraParameterName)
			.ParameterName(this, &FNiagaraParameterBindingInterfaceCustomization::GetBoundParameterName)
			.IsReadOnly(true)
			.ToolTipText(this, &FNiagaraParameterBindingInterfaceCustomization::GetTooltipText)
		]
	];

	TSharedRef<SWidget> ValueContent =
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			ParameterPanel
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(2, 1)
		[
			SNew(SButton)
			.IsFocusable(false)
			.ToolTipText(LOCTEXT("ResetToDefaultToolTip", "Reset to Default"))
			.ButtonStyle(FAppStyle::Get(), "NoBorder")
			.ContentPadding(0)
			.Visibility(this, &FNiagaraParameterBindingInterfaceCustomization::GetResetToDefaultVisibility)
			.OnClicked(this, &FNiagaraParameterBindingInterfaceCustomization::OnResetToDefaultClicked)
			.Content()
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("PropertyWindow.DiffersFromDefault"))
				.ColorAndOpacity(FSlateColor::UseForeground())
			]
		];

	BuildHeaderRow(HeaderRow, ValueContent);
}

void FNiagaraParameterBindingInterfaceCustomization::BuildHeaderRow(FDetailWidgetRow& HeaderRow, const TSharedRef<SWidget>& ValueContent)
{
	HeaderRow
	.NameContent()
	[
		PropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	[
		ValueContent
	];
}

FNiagaraParameterBindingInterface* FNiagaraParameterBindingInterfaceCustomization::GetBinding() const
{
	UObject* Owner = WeakOwner.Get();
	if (Owner == nullptr || !PropertyHandle.IsValid() || !PropertyHandle->IsValidHandle())
	{
		return nullptr;
	}
	return reinterpret_cast<FNiagaraParameterBindingInterface*>(PropertyHandle->GetValueBaseAddress(reinterpret_cast<uint8*>(Owner)));
}

bool FNiagaraParameterBindingInterfaceCustomization::IsSetToConstant() const
{
	const FNiagaraParameterBindingInterface* Binding = GetBinding();
	return Binding != nullptr && bHasConstantEditor && Binding->GetResolvedParameter().GetName().IsNone();
}

bool FNiagaraParameterBindingInterfaceCustomization::IsBindingEnabled() const
{
	return GetBinding() != nullptr && !IsSetToConstant();
}

bool FNiagaraParameterBindingInterfaceCustomization::IsConstantEnabled() const
{
	return IsSetToConstant();
}

EVisibility FNiagaraParameterBindingInterfaceCustomization::GetBindingVisibility() const
{
	return IsBindingEnabled() ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility FNiagaraParameterBindingInterfaceCustomization::GetConstantVisibility() const
{
	if (!IsConstantEnabled())
	{
		return EVisibility::Collapsed;
	}
	UpdateConstantEditor();
	return EVisibility::Visible;
}

FName FNiagaraParameterBindingInterfaceCustomization::GetBoundParameterName() const
{
	const FNiagaraParameterBindingInterface* Binding = GetBinding();
	return Binding != nullptr ? Binding->GetAliasedParameter().GetName() : FName();
}

FText FNiagaraParameterBindingInterfaceCustomization::GetTooltipText() const
{
	using namespace NiagaraParameterBindingInterfaceCustomizationPrivate;

	UObject* Owner = WeakOwner.Get();
	const FNiagaraParameterBindingInterface* Binding = GetBinding();
	if (Owner == nullptr || Binding == nullptr)
	{
		return LOCTEXT("BindingTooltip_Invalid", "Binding is invalid");
	}

	TArray<FText> Lines;
	const UE::Niagara::ParameterBindings::FResolvedParameterBinding Resolved(*Owner, *Binding);
	const FText Description = Resolved.IsValid() ? Binding->GetBindingDescription(Resolved.GetContext()) : FText();
	if (!Description.IsEmpty())
	{
		Lines.Add(Description);
	}
	else if (IsSetToConstant())
	{
		Lines.Add(FText::Format(LOCTEXT("BindingTooltip_BoundConstant", "Bound to constant value \"{0}\" type \"{1}\""), GetConstantValueText(), FText::FromString(Binding->GetConstantTypeDef().GetName())));
	}
	else
	{
		const FNiagaraVariableBase BoundParameter = Binding->GetAliasedParameter();
		if (BoundParameter.GetName().IsNone())
		{
			Lines.Add(LOCTEXT("BindingTooltip_UnboundParameter", "Not bound to any parameter."));
		}
		else
		{
			Lines.Add(FText::Format(LOCTEXT("BindingTooltip_BoundParameter", "Bound to parameter \"{0}\" type \"{1}\""), FText::FromName(BoundParameter.GetName()), FText::FromString(BoundParameter.GetType().GetName())));
		}
	}

	FNiagaraParameterBindingConstraints Constraints;
	if (Resolved.IsValid())
	{
		Binding->GatherConstraints(Resolved.GetContext(), Constraints);
		auto ClassText = [](UClass* Class) { return Class != nullptr ? Class->GetDisplayNameText() : FText(); };
		AppendTypes(Lines, LOCTEXT("BindingTooltip_DIFormat", "Data Interface Types: "), Constraints.AllowedDataInterfaces, ClassText);
		AppendTypes(Lines, LOCTEXT("BindingTooltip_ObjectFormat", "Object Types: "), Constraints.AllowedObjects, ClassText);
		AppendTypes(Lines, LOCTEXT("BindingTooltip_InterfacesFormat", "Interface Types: "), Constraints.AllowedInterfaces, ClassText);
		AppendTypes(Lines, LOCTEXT("BindingTooltip_AttributesFormat", "Attribute Types: "), Constraints.AllowedTypeDefinitions, [](const FNiagaraTypeDefinition& TypeDef) { return TypeDef.GetNameText(); });
	}
	return FText::Join(LOCTEXT("NewLine", "\n"), Lines);
}

void FNiagaraParameterBindingInterfaceCustomization::CommitEdit(const FText& TransactionText, bool bWillChange, TFunctionRef<bool(UObject& Owner, FNiagaraParameterBindingInterface& Binding)> Edit)
{
	if (!bWillChange || WeakOwner.Get() == nullptr || GetBinding() == nullptr)
	{
		UpdateConstantEditor();
		return;
	}

	FScopedTransaction Transaction(TransactionText);
	PropertyHandle->NotifyPreChange();
	UObject* Owner = WeakOwner.Get();
	FNiagaraParameterBindingInterface* Binding = GetBinding();
	const bool bChanged = Owner != nullptr && Binding != nullptr && Edit(*Owner, *Binding);
	PropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
	if (bChanged)
	{
		PropertyHandle->NotifyFinishedChangingProperties();
	}
	UpdateConstantEditor();
}

void FNiagaraParameterBindingInterfaceCustomization::OnConstantValueChanged()
{
	if (!ConstantValueParameterEditor.IsValid() || !ConstantValueData.IsValid())
	{
		return;
	}

	ConstantValueParameterEditor->UpdateStructFromInternalValue(FStructView(ConstantValueData));
	const FNiagaraParameterBindingInterface* CurrentBinding = GetBinding();
	const FConstStructView CurrentValue = CurrentBinding != nullptr ? CurrentBinding->GetConstantValue() : FConstStructView();
	const bool bWillChange = !CurrentValue.IsValid() || CurrentValue.GetScriptStruct() != ConstantValueData.GetScriptStruct() || !CurrentValue.GetScriptStruct()->CompareScriptStruct(CurrentValue.GetMemory(), ConstantValueData.GetMemory(), PPF_None);
	CommitEdit(LOCTEXT("SetConstant", "Change Parameter Value"), bWillChange, [this](UObject& Owner, FNiagaraParameterBindingInterface& Binding)
	{
		return UE::Niagara::AssetOperations::SetParameterBindingConstant(Owner, Binding, FConstStructView(ConstantValueData), false);
	});
}

FText FNiagaraParameterBindingInterfaceCustomization::GetConstantValueText() const
{
	const FNiagaraParameterBindingInterface* Binding = GetBinding();
	return Binding != nullptr ? NiagaraParameterBindingInterfaceCustomizationPrivate::GetConstantText(*Binding) : FText();
}

FString FNiagaraParameterBindingInterfaceCustomization::GetConstantObjectPath() const
{
	const FNiagaraParameterBindingInterface* Binding = GetBinding();
	const UObject* ConstantObject = Binding != nullptr ? Binding->GetConstantObject() : nullptr;
	return ConstantObject != nullptr ? ConstantObject->GetPathName() : FString();
}

void FNiagaraParameterBindingInterfaceCustomization::OnConstantObjectChanged(const FAssetData& AssetData)
{
	UObject* NewObject = AssetData.GetAsset();
	if (AssetData.IsValid() && NewObject == nullptr)
	{
		// The asset failed to load, keep the current object rather than clearing it
		return;
	}
	const FNiagaraParameterBindingInterface* CurrentBinding = GetBinding();
	const bool bWillChange = CurrentBinding != nullptr && CurrentBinding->GetConstantObject() != NewObject;
	CommitEdit(LOCTEXT("SetConstantObject", "Change Parameter Value"), bWillChange, [NewObject](UObject& Owner, FNiagaraParameterBindingInterface& Binding)
	{
		return UE::Niagara::AssetOperations::SetParameterBindingConstantObject(Owner, Binding, NewObject, false);
	});
}

void FNiagaraParameterBindingInterfaceCustomization::UpdateConstantEditor() const
{
	const FNiagaraParameterBindingInterface* Binding = GetBinding();
	const FConstStructView ConstantValue = Binding != nullptr ? Binding->GetConstantValue() : FConstStructView();
	const UScriptStruct* ScriptStruct = ConstantValueData.GetScriptStruct();
	if (!ConstantValueParameterEditor.IsValid() || !ConstantValue.IsValid() || ConstantValue.GetScriptStruct() != ScriptStruct || ScriptStruct->CompareScriptStruct(ConstantValueData.GetMemory(), ConstantValue.GetMemory(), PPF_None))
	{
		return;
	}
	ConstantValueData.InitializeAs(ScriptStruct, ConstantValue.GetMemory());
	ConstantValueParameterEditor->UpdateInternalValueFromStruct(FConstStructView(ConstantValueData));
}

void FNiagaraParameterBindingInterfaceCustomization::OnBindingValueChanged()
{
	UObject* Owner = WeakOwner.Get();
	FNiagaraParameterBindingInterface* Binding = GetBinding();
	const FNiagaraParameterBindingInterface* Default = DefaultBinding.IsValid() ? reinterpret_cast<const FNiagaraParameterBindingInterface*>(DefaultBinding.GetMemory()) : nullptr;
	if (bIsRevertingIncompatibleBinding || Owner == nullptr || Binding == nullptr || Default == nullptr)
	{
		return;
	}

	const FNiagaraTypeDefinition DefaultType = Default->GetAliasedParameter().GetType();
	if (!DefaultType.IsValid() || Binding->GetAliasedParameter().GetType().IsSameBaseDefinition(DefaultType))
	{
		return;
	}

	TGuardValue<bool> ReentrancyGuard(bIsRevertingIncompatibleBinding, true);
	UE::Niagara::AssetOperations::ResetParameterBinding(*Owner, *Binding);
}

TSharedRef<SWidget> FNiagaraParameterBindingInterfaceCustomization::OnGetMenuContent()
{
	TSharedRef<SWidget> MenuContent = SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("Menu.Background"))
		.Padding(5)
		[
			SNew(SBox)
			[
				SAssignNew(ActionMenu, SGraphActionMenu)
				.OnActionSelected(this, &FNiagaraParameterBindingInterfaceCustomization::OnActionSelected)
				.OnCreateWidgetForAction(this, &FNiagaraParameterBindingInterfaceCustomization::OnCreateWidgetForAction)
				.OnCollectAllActions(this, &FNiagaraParameterBindingInterfaceCustomization::CollectAllActions)
				.AutoExpandActionMenu(false)
				.bAllowPreselectedItemActivation(true)
				.ShowFilterTextBox(true)
			]
		];

	for (const TSharedPtr<SComboButton>& ComboButton : { ConstantComboButton, BindingComboButton })
	{
		if (ComboButton.IsValid())
		{
			ComboButton->SetMenuContentWidgetToFocus(ActionMenu->GetFilterTextBox());
		}
	}
	return MenuContent;
}

void FNiagaraParameterBindingInterfaceCustomization::CollectAllActions(FGraphActionListBuilderBase& OutAllActions)
{
	using namespace NiagaraParameterBindingInterfaceCustomizationPrivate;

	UObject* Owner = WeakOwner.Get();
	const FNiagaraParameterBindingInterface* Binding = GetBinding();
	if (Owner == nullptr || Binding == nullptr)
	{
		return;
	}

	if (Binding->CanClearBoundParameter())
	{
		OutAllActions.AddAction(MakeClearAction(*Binding));
	}
	for (const FNiagaraVariableBase& Candidate : UE::Niagara::ParameterBindings::GatherParameterBindingCandidates(*Owner, *Binding))
	{
		OutAllActions.AddAction(MakeCandidateAction(Candidate));
	}
}

TSharedRef<SWidget> FNiagaraParameterBindingInterfaceCustomization::OnCreateWidgetForAction(struct FCreateWidgetForActionData* const InCreateData)
{
	using namespace NiagaraParameterBindingInterfaceCustomizationPrivate;

	const FBindingAction* BindingAction = static_cast<const FBindingAction*>(InCreateData->Action.Get());
	if (BindingAction != nullptr && !BindingAction->Candidate.GetName().IsNone())
	{
		return SNew(SNiagaraParameterName)
			.ParameterName(BindingAction->Candidate.GetName())
			.IsReadOnly(true)
			.ToolTipText(InCreateData->Action->GetTooltipDescription());
	}
	return SNew(STextBlock)
		.Text(InCreateData->Action->GetMenuDescription())
		.ToolTipText(InCreateData->Action->GetTooltipDescription());
}

void FNiagaraParameterBindingInterfaceCustomization::OnActionSelected(const TArray<TSharedPtr<FEdGraphSchemaAction>>& SelectedActions, ESelectInfo::Type InSelectionType)
{
	using namespace NiagaraParameterBindingInterfaceCustomizationPrivate;

	if (InSelectionType != ESelectInfo::OnMouseClick && InSelectionType != ESelectInfo::OnKeyPress)
	{
		return;
	}

	for (const TSharedPtr<FEdGraphSchemaAction>& EdAction : SelectedActions)
	{
		if (!EdAction.IsValid())
		{
			continue;
		}

		FSlateApplication::Get().DismissAllMenus();
		const FNiagaraVariableBase Candidate = static_cast<const FBindingAction*>(EdAction.Get())->Candidate;
		const FNiagaraParameterBindingInterface* CurrentBinding = GetBinding();
		const FNiagaraVariableBase Current = CurrentBinding != nullptr ? CurrentBinding->GetAliasedParameter() : FNiagaraVariableBase();
		const bool bWillChange = Current.GetName() != Candidate.GetName() || (CurrentBinding != nullptr && CurrentBinding->SupportsImplicitBindingSource());
		CommitEdit(LOCTEXT("ChangeParameterBinding", "Change Parameter Binding"), bWillChange, [&Candidate](UObject& Owner, FNiagaraParameterBindingInterface& Binding)
		{
			return Candidate.GetName().IsNone()
				? UE::Niagara::AssetOperations::ClearParameterBinding(Owner, Binding, false)
				: UE::Niagara::AssetOperations::SetParameterBinding(Owner, Binding, Candidate, false);
		});
	}
}

EVisibility FNiagaraParameterBindingInterfaceCustomization::GetResetToDefaultVisibility() const
{
	UObject* Owner = WeakOwner.Get();
	const FNiagaraParameterBindingInterface* Binding = GetBinding();
	const FNiagaraParameterBindingInterface* Default = DefaultBinding.IsValid() ? reinterpret_cast<const FNiagaraParameterBindingInterface*>(DefaultBinding.GetMemory()) : nullptr;
	if (Owner == nullptr || Binding == nullptr || (Binding->UsesOwnerDefault() && Default == nullptr))
	{
		return EVisibility::Hidden;
	}

	FNiagaraParameterBindingContext Context;
	Context.Owner = Owner;
	Context.Property = PropertyHandle->GetProperty();
	Context.SourceMode = UE::Niagara::ParameterBindings::GetBindingSourceMode(*Owner, *Binding);
	return Binding->IsBindingAtDefault(Default, Context) ? EVisibility::Hidden : EVisibility::Visible;
}

FReply FNiagaraParameterBindingInterfaceCustomization::OnResetToDefaultClicked()
{
	CommitEdit(LOCTEXT("ResetBinding", "Reset Parameter Binding"), GetResetToDefaultVisibility() == EVisibility::Visible, [](UObject& Owner, FNiagaraParameterBindingInterface& Binding)
	{
		return UE::Niagara::AssetOperations::ResetParameterBinding(Owner, Binding, false);
	});
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
