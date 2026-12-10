// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SMVVMFunctionParameter.h" 
#include "Bindings/MVVMConversionFunctionHelper.h"
#include "DetailLayoutBuilder.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraph/EdGraphSchema.h"
#include "EdGraphSchema_K2.h"
#include "Editor.h"
#include "Framework/MVVMConversionHelper.h"
#include "Framework/MVVMRowHelper.h"
#include "K2Node_CallFunction.h"
#include "Materials/MaterialInterface.h"
#include "MVVMBlueprintFunctionReference.h"
#include "MVVMBlueprintView.h"
#include "MVVMBlueprintViewConversionFunction.h"
#include "MVVMDeveloperProjectSettings.h"
#include "MVVMEditorSubsystem.h"
#include "MVVMPropertyPath.h"
#include "NodeFactory.h"
#include "SGraphPin.h"
#include "ScopedTransaction.h"
#include "Styling/MVVMEditorStyle.h"
#include "Types/MVVMBindingMode.h"
#include "Validation/MVVMMaterialParameterValidator.h"
#include "Widgets/Input/SComboBox.h"

#include "WidgetBlueprint.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SMVVMFieldSelector.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "FunctionParameter"

namespace UE::MVVM
{

namespace MaterialParameterPickerPrivate
{
	// Returns a sorted list of material parameter names for the binding's destination, or an empty list if the
	// material is unresolvable at design time. Callers fall back to FNodeFactory::CreatePinWidget(Pin) on empty.
	static TArray<TSharedPtr<FName>> BuildMaterialParameterNames(
		UWidgetBlueprint* WidgetBlueprint,
		UMVVMBlueprintViewConversionFunction* Conversion,
		const UEdGraphPin* Pin)
	{
		using namespace UE::MVVM::MaterialParameterValidator;

		TArray<TSharedPtr<FName>> Result;

		if (!WidgetBlueprint || !Conversion || !Pin)
		{
			return Result;
		}

		const UK2Node_CallFunction* CallNode = Cast<UK2Node_CallFunction>(Pin->GetOwningNodeUnchecked());
		if (!CallNode)
		{
			return Result;
		}

		const FMVVMBlueprintFunctionReference& FunctionRef = Conversion->GetConversionFunction();
		const UFunction* Function = FunctionRef.GetFunction(WidgetBlueprint);
		if (!IsInScopeConversionFunction(Function))
		{
			return Result;
		}

		// Find the "Material" argument pin on _MID variants; non-MID variants get nullptr here.
		static const FName NAME_ArgMaterial(TEXT("Material"));
		UEdGraphPin* MaterialArgPin = UE::MVVM::ConversionFunctionHelper::FindPin(CallNode, MakeArrayView({NAME_ArgMaterial}));

		// Reverse-walk the destination argument (e.g. Brush, Font) back through any Make<Type>-node chain to a property path.
		const FString DestArgName = FConversionHelper::GetBindToDestinationStringFromConversionFunction(WidgetBlueprint, Conversion);
		if (DestArgName.IsEmpty())
		{
			return Result;
		}
		const FName DestArgFName(*DestArgName);
		const FMVVMBlueprintPropertyPath DestPath = UE::MVVM::ConversionFunctionHelper::GetPropertyPathForArgument(
			WidgetBlueprint, CallNode, DestArgFName, /*bSkipResolve=*/ false);

		const UClass* SelfContext = WidgetBlueprint->SkeletonGeneratedClass
			? WidgetBlueprint->SkeletonGeneratedClass
			: WidgetBlueprint->GeneratedClass;

		const UMaterialInterface* Material = nullptr;
		EEdgeCaseScenario Scenario = EEdgeCaseScenario::Scenario_NullResourceObject;
		ResolveMaterialForBinding(
			Function,
			DestPath,
			MaterialArgPin,
			WidgetBlueprint->WidgetTree,
			SelfContext,
			WidgetBlueprint,
			Material,
			Scenario);

		if (!Material)
		{
			return Result;
		}

		TArray<FName> Names;
		EnumerateParameters(Material, Function, Names);
		Names.Sort(FNameLexicalLess());
		Result.Reserve(Names.Num());
		for (const FName& Name : Names)
		{
			Result.Add(MakeShared<FName>(Name));
		}
		return Result;
	}

	// Custom SGraphPin for the ParameterName argument of MVVM Conv_Set*Parameter conversions.
	//
	// Engine-stock SGraphPinNameList derives the closed-state field display from the selected
	// list item via SNameComboBox::GetSelectedNameLabel(); if the stored pin default doesn't
	// match an option in the list, the field renders blank. That hides authored ParameterName
	// values from the designer whenever the bound material has been re-authored to drop or
	// rename the parameter -- precisely the case the validator flags as Scenario_TypoOnResolvedMaterial.
	//
	// To keep the authored value visible while still restricting the dropdown list to valid
	// material parameters, this widget splits the two surfaces: the closed-state field reads
	// the stored pin value via an STextBlock attribute, and the dropdown list shows only the
	// valid-parameter names passed at construction. SNameComboBox cannot do this directly --
	// its API doesn't expose the closed-state content slot -- so we use SComboBox here.
	class SMaterialParameterNamePin : public SGraphPin
	{
	public:
		SLATE_BEGIN_ARGS(SMaterialParameterNamePin) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, UEdGraphPin* InGraphPinObj, const TArray<TSharedPtr<FName>>& InNameList)
		{
			NameList = InNameList;
			SGraphPin::Construct(SGraphPin::FArguments(), InGraphPinObj);
		}

	protected:
		//~ Begin SGraphPin interface
		virtual TSharedRef<SWidget> GetDefaultValueWidget() override
		{
			return SAssignNew(ComboBox, SComboBox<TSharedPtr<FName>>)
				.OptionsSource(&NameList)
				.IsEnabled(this, &SGraphPin::GetDefaultValueIsEditable)
				.Visibility(this, &SGraphPin::GetDefaultValueVisibility)
				.InitiallySelectedItem(FindListEntryForPinValue())
				.OnGenerateWidget(this, &SMaterialParameterNamePin::MakeRowWidget)
				.OnSelectionChanged(this, &SMaterialParameterNamePin::OnSelectionChanged)
				.OnComboBoxOpening(this, &SMaterialParameterNamePin::OnComboBoxOpening)
				[
					SNew(STextBlock)
					.Text(this, &SMaterialParameterNamePin::GetSelectedParameterText)
					.Font(IDetailLayoutBuilder::GetDetailFont())
				];
		}
		//~ End SGraphPin interface

	private:
		// Closed-state field label: reads the stored pin default directly so authored values
		// remain visible even when not present in the valid-parameter list.
		FText GetSelectedParameterText() const
		{
			if (!GraphPinObj)
			{
				return FText::GetEmpty();
			}
			const FString& Value = GraphPinObj->GetDefaultAsString();
			if (Value.IsEmpty())
			{
				return LOCTEXT("MaterialParameterPicker.None", "<select parameter>");
			}
			return FText::FromString(Value);
		}

		TSharedRef<SWidget> MakeRowWidget(TSharedPtr<FName> InItem) const
		{
			return SNew(STextBlock)
				.Text(InItem.IsValid() ? FText::FromName(*InItem) : FText::GetEmpty())
				.Font(IDetailLayoutBuilder::GetDetailFont());
		}

		// NameList entry matching the stored pin value; null when empty or stale (re-authored material).
		TSharedPtr<FName> FindListEntryForPinValue() const
		{
			if (!GraphPinObj)
			{
				return nullptr;
			}
			const FString& Value = GraphPinObj->GetDefaultAsString();
			if (Value.IsEmpty())
			{
				return nullptr;
			}
			const FName StoredName(*Value);
			const TSharedPtr<FName>* Found = NameList.FindByPredicate([&StoredName](const TSharedPtr<FName>& Entry)
				{
					return Entry.IsValid() && *Entry == StoredName;
				});
			return Found ? *Found : nullptr;
		}

		// Re-sync highlight on each open: the pin value can drift under a live combo (undo/redo,
		// another picker writing the same pin).
		void OnComboBoxOpening()
		{
			if (ComboBox.IsValid())
			{
				ComboBox->SetSelectedItem(FindListEntryForPinValue());
			}
		}

		void OnSelectionChanged(TSharedPtr<FName> Item, ESelectInfo::Type SelectInfo)
		{
			// Ignore the programmatic Direct path; only user picks should mutate the pin.
			if (SelectInfo == ESelectInfo::Direct || !Item.IsValid() || !GraphPinObj)
			{
				return;
			}
			const FString NewValue = Item->IsNone() ? FString() : Item->ToString();
			if (GraphPinObj->GetDefaultAsString() == NewValue)
			{
				return;
			}
			const FScopedTransaction Transaction(LOCTEXT(
				"MaterialParameterPicker.SetParameterName.Transaction",
				"Set MVVM Material Parameter Name"));
			GraphPinObj->Modify();
			if (const UEdGraphSchema* Schema = GraphPinObj->GetSchema())
			{
				Schema->TrySetDefaultValue(*GraphPinObj, NewValue);
			}
			else
			{
				GraphPinObj->DefaultValue = NewValue;
			}
		}

		TArray<TSharedPtr<FName>> NameList;
		TSharedPtr<SComboBox<TSharedPtr<FName>>> ComboBox;
	};
} // namespace MaterialParameterPickerPrivate

void SFunctionParameter::Construct(const FArguments& InArgs, UWidgetBlueprint* InWidgetBlueprint)
{
	WidgetBlueprint = InWidgetBlueprint;
	check(InWidgetBlueprint != nullptr);

	BindingId = InArgs._BindingId;
	check(BindingId.IsValid());

	ParameterId = InArgs._ParameterId;
	check(ParameterId.IsValid());
	
	bSourceToDestination = InArgs._SourceToDestination;
	bAllowDefault = InArgs._AllowDefault;

	UMVVMEditorSubsystem* EditorSubsystem = GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>();
	UMVVMBlueprintView* View = EditorSubsystem->GetView(InWidgetBlueprint);
	check(View);

	const FMVVMBlueprintViewBinding* Binding = View->GetBinding(BindingId);
	check(Binding);

	TSharedRef<SWidget> ValueWidget = SNullWidget::NullWidget;
	bool bIsBooleanPin = false;

	if (UEdGraphPin* Pin = EditorSubsystem->GetConversionFunctionArgumentPin(InWidgetBlueprint, *Binding, ParameterId, bSourceToDestination))
	{
		bIsBooleanPin = Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Boolean;

		// If this is the ParameterName arg of an in-scope Conv_Set*Parameter conversion, build a
		// MaterialParameterPickerPrivate::SMaterialParameterNamePin populated from the bound
		// material's parameters. Empty list (material unresolvable at design time) falls through
		// to the default Name pin so authors can free-text edit.
		TSharedPtr<SGraphPin> PinWidget;
		if (Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Name && Pin->GetFName() == TEXT("ParameterName"))
		{
			if (UMVVMBlueprintViewConversionFunction* Conversion = Binding->Conversion.GetConversionFunction(bSourceToDestination))
			{
				TArray<TSharedPtr<FName>> Names = MaterialParameterPickerPrivate::BuildMaterialParameterNames(InWidgetBlueprint, Conversion, Pin);
				if (Names.Num() > 0)
				{
					PinWidget = SNew(MaterialParameterPickerPrivate::SMaterialParameterNamePin, Pin, Names);
				}
			}
		}

		// create a new pin widget so that we can get the default value widget out of it
		if (!PinWidget.IsValid())
		{
			PinWidget = FNodeFactory::CreatePinWidget(Pin);
		}
		if (PinWidget.IsValid())
		{
			GraphPin = PinWidget;
			ValueWidget = PinWidget->GetDefaultValueWidget();
			if (ValueWidget != SNullWidget::NullWidget)
			{
				// Hide it once an undo or graph rebuild replaces the pin it reads, until the row is regenerated.
				ValueWidget = SNew(SBox)
					.Visibility_Lambda([PinReference = FEdGraphPinReference(Pin), Pin]()
						{
							return PinReference.Get() == Pin ? EVisibility::Visible : EVisibility::Collapsed;
						})
					[
						ValueWidget
					];
			}
		}
	}

	if (ValueWidget == SNullWidget::NullWidget)
	{
		ValueWidget = SNew(STextBlock)
			.Text(LOCTEXT("DefaultValue", "Default Value"))
			.TextStyle(FAppStyle::Get(), "HintText");
	}
	// booleans are represented by a checkbox which doesn't expand to the minsize we have, so don't put a border around them
	else if (!bIsBooleanPin)
	{
		ValueWidget = SNew(SBorder)
			.Padding(0.0f)
			.BorderImage(FMVVMEditorStyle::Get().GetBrush("FunctionParameter.Border"))
			[
				ValueWidget
			];
	}

	// A nested function that no longer resolves isn't in the graph; show it as bound, a typed literal would be lost on save.
	const UMVVMBlueprintViewConversionFunction* ConversionFunction = Binding->Conversion.GetConversionFunction(bSourceToDestination);
	const FMVVMBlueprintPin* SavedPin = ConversionFunction ? ConversionFunction->GetPins().FindByPredicate([this](const FMVVMBlueprintPin& Pin) { return Pin.GetId() == ParameterId; }) : nullptr;
	bDefaultValueVisible = !OnGetSelectedField().IsValid() && !(SavedPin && SavedPin->UsedConversionFunctionAsValue());

	bool bFromViewModel = UE::MVVM::IsForwardBinding(Binding->BindingType);
	TSharedPtr<SHorizontalBox> HBox;

	ChildSlot
	[
		SNew(SBox)
		.MinDesiredWidth(bIsBooleanPin ? FOptionalSize() : 100)
		[
			SAssignNew(HBox, SHorizontalBox)
			+ SHorizontalBox::Slot()
			.Padding(0.0f, 2.0f)
			.VAlign(VAlign_Center)
			[
				SNew(SWidgetSwitcher)
				.WidgetIndex(this, &SFunctionParameter::GetCurrentWidgetIndex)
				+ SWidgetSwitcher::Slot()
				[
					ValueWidget
				]
				+ SWidgetSwitcher::Slot()
				[
					SNew(SFieldSelector, WidgetBlueprint.Get())
					.OnDrop(this, &SFunctionParameter::HandleFieldSelectorDrop)
					.OnDragOver(this, &SFunctionParameter::HandleFieldSelectorDragOver)
					.OnGetLinkedValue(this, &SFunctionParameter::OnGetSelectedField)
					.OnSelectionChanged(this, &SFunctionParameter::HandleFieldSelectionChanged)
					.OnGetSelectionContext(this, &SFunctionParameter::GetSelectedSelectionContext)
				]
			]
		]
	];

	if (InArgs._AllowDefault)
	{
		HBox->AddSlot()
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Center)
			.Padding(8, 0, 0, 0)
			.AutoWidth()
			[
				SNew(SCheckBox)
				.ToolTipText(LOCTEXT("BindArgument", "Bind this argument to a property."))
				.Style(FAppStyle::Get(), "ToggleButtonCheckbox")
				.IsChecked(this, &SFunctionParameter::OnGetIsBindArgumentChecked)
				.OnCheckStateChanged(this, &SFunctionParameter::OnBindArgumentChecked)
				.Padding(FMargin(4))
				[
					SNew(SImage)
					.DesiredSizeOverride(FVector2D(16, 16))
					.Image_Lambda([this]()
						{
							ECheckBoxState CheckState = OnGetIsBindArgumentChecked();
							return (CheckState == ECheckBoxState::Checked) ? FAppStyle::GetBrush("Icons.Link") : FAppStyle::GetBrush("Icons.Unlink");
						})
				]
			];		
	}
}

int32 SFunctionParameter::GetCurrentWidgetIndex() const
{
	return bDefaultValueVisible && bAllowDefault ? 0 : 1;
}

ECheckBoxState SFunctionParameter::OnGetIsBindArgumentChecked() const 
{
	return bDefaultValueVisible ? ECheckBoxState::Unchecked : ECheckBoxState::Checked;
}

void SFunctionParameter::OnBindArgumentChecked(ECheckBoxState Checked)
{
	UMVVMEditorSubsystem* EditorSubsystem = GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>();

	bDefaultValueVisible = (Checked != ECheckBoxState::Checked);

	if (bDefaultValueVisible)
	{
		PreviousSelectedField = OnGetSelectedField();
		SetSelectedField(FMVVMLinkedPinValue());
	}
	else
	{
		SetSelectedField(PreviousSelectedField);
	}
}

FMVVMLinkedPinValue SFunctionParameter::OnGetSelectedField() const
{
	if (const UWidgetBlueprint* WidgetBlueprintPtr = WidgetBlueprint.Get())
	{
		const UMVVMEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>();
		if (const UMVVMBlueprintView* View = Subsystem->GetView(WidgetBlueprintPtr))
		{
			if (const FMVVMBlueprintViewBinding* Binding = View->GetBinding(BindingId))
			{
				const UEdGraphPin* ArgumentPin = Subsystem->GetConversionFunctionArgumentPin(WidgetBlueprintPtr, *Binding, ParameterId, bSourceToDestination);
				const FMVVMBlueprintFunctionReference NestedConversion = UE::MVVM::ConversionFunctionHelper::GetConversionFunctionForPin(WidgetBlueprintPtr, ArgumentPin);
				if (NestedConversion.GetType() != EMVVMBlueprintFunctionReferenceType::None)
				{
					return FMVVMLinkedPinValue(WidgetBlueprintPtr, NestedConversion);
				}
				return FMVVMLinkedPinValue(Subsystem->GetPathForConversionFunctionArgument(WidgetBlueprint.Get(), *Binding, ParameterId, bSourceToDestination));
			}
		}
	}
	return FMVVMLinkedPinValue();
}

void SFunctionParameter::SetSelectedField(const FMVVMLinkedPinValue& Value)
{
	if (const UWidgetBlueprint* WidgetBlueprintPtr = WidgetBlueprint.Get())
	{
		const UMVVMEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>();
		if (UMVVMBlueprintView* View = Subsystem->GetView(WidgetBlueprintPtr))
		{
			if (FMVVMBlueprintViewBinding* Binding = View->GetBinding(BindingId))
			{
				if (Value.IsConversionNode())
				{
					// Nested conversions are UFunction only.
					return;
				}
				else if (Value.IsConversionFunction())
				{
					Subsystem->SetConversionFunctionForConversionFunctionArgument(WidgetBlueprint.Get(), Binding->BindingId, TArray<FName>(ParameterId.GetNames()), Value.GetConversionFunction(), bSourceToDestination);
				}
				else
				{
					Subsystem->SetPathForConversionFunctionArgument(WidgetBlueprint.Get(), *Binding, ParameterId, Value.IsPropertyPath() ? Value.GetPropertyPath() : FMVVMBlueprintPropertyPath(), bSourceToDestination);
				}
			}
		}
	}
}

void SFunctionParameter::HandleFieldSelectionChanged(FMVVMLinkedPinValue Value, SFieldSelectorMenu::ESelectionType SelectionType)
{
	SetSelectedField(Value);
}

FFieldSelectionContext SFunctionParameter::GetSelectedSelectionContext() const
{
	FFieldSelectionContext Result;

	UWidgetBlueprint* WidgetBlueprintPtr = WidgetBlueprint.Get();
	if (WidgetBlueprintPtr == nullptr)
	{
		return Result;
	}

	UMVVMBlueprintView* View = GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>()->GetView(WidgetBlueprintPtr);
	check(View);

	const FMVVMBlueprintViewBinding* Binding = View->GetBinding(BindingId);
	if (Binding == nullptr)
	{
		return Result;
	}

	UMVVMBlueprintViewConversionFunction* ConversionFunction = Binding->Conversion.GetConversionFunction(bSourceToDestination);
	if (ConversionFunction == nullptr)
	{
		return Result;
	}

	FProperty* PinProperty = nullptr;
	const TArrayView<const FName> ParameterNames = ParameterId.GetNames();
	if (ParameterNames.Num() > 0)
	{
		// A nested argument belongs to the function saved on its parent pin.
		FMVVMBlueprintFunctionReference FunctionReference = ConversionFunction->GetConversionFunction();
		if (ParameterNames.Num() > 1)
		{
			const TArrayView<const FName> ParentNames = ParameterNames.LeftChop(1);
			const FMVVMBlueprintPin* ParentPin = ConversionFunction->GetPins().FindByPredicate([ParentNames](const FMVVMBlueprintPin& Pin)
				{
					return Pin.GetId() == ParentNames;
				});
			FunctionReference = ParentPin ? ParentPin->GetConversionFunction() : FMVVMBlueprintFunctionReference();
		}

		if (FunctionReference.GetType() == EMVVMBlueprintFunctionReferenceType::Function)
		{
			const UFunction* Function = FunctionReference.GetFunction(WidgetBlueprintPtr);
			PinProperty = Function ? Function->FindPropertyByName(ParameterNames.Last()) : nullptr;
		}
		else if (FunctionReference.GetType() == EMVVMBlueprintFunctionReferenceType::Node)
		{
			// A K2 node argument has no FProperty. Without a target the field list would offer every type.
			Result.AssignableToPin = GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>()->GetConversionFunctionArgumentPin(WidgetBlueprintPtr, *Binding, ParameterId, bSourceToDestination);
		}
	}

	Result.BindingMode = EMVVMBindingMode::OneWayToDestination;
	Result.AssignableTo = PinProperty;
	Result.bAllowWidgets = true;
	Result.bAllowViewModels = true;
	Result.bAllowConversionFunctions = ConversionFunction->GetWrapperNode() && !ConversionFunction->IsUbergraphPage()
		&& ParameterNames.Num() < GetDefault<UMVVMDeveloperProjectSettings>()->MaxConversionFunctionChainLength;
	Result.bAllowConversionNodes = false;
	Result.bReadable = true;
	Result.bWritable = false;

	return Result;
}

FReply SFunctionParameter::HandleFieldSelectorDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	if (const UWidgetBlueprint* WidgetBlueprintPtr = WidgetBlueprint.Get())
	{
		const UMVVMEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>();
		if (UMVVMBlueprintView* View = Subsystem->GetView(WidgetBlueprintPtr))
		{
			if (FMVVMBlueprintViewBinding* Binding = View->GetBinding(BindingId))
			{
				TOptional<FMVVMBlueprintPropertyPath> PropertyPath = BindingEntry::FRowHelper::DropFieldSelector(WidgetBlueprintPtr, DragDropEvent, bSourceToDestination);
				if (PropertyPath.IsSet())
				{
					Subsystem->SetPathForConversionFunctionArgument(WidgetBlueprint.Get(), *Binding, ParameterId, PropertyPath.GetValue(), bSourceToDestination);
				}
				return FReply::Handled();
			}
		}
	}

	return FReply::Unhandled();
}

FReply SFunctionParameter::HandleFieldSelectorDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	UWidgetBlueprint* WidgetBlueprintPtr = WidgetBlueprint.Get();
	if (WidgetBlueprintPtr == nullptr)
	{
		return FReply::Unhandled();
	}

	return BindingEntry::FRowHelper::DragOverFieldSelector(WidgetBlueprintPtr, DragDropEvent, bSourceToDestination);
}

}//namespace
#undef LOCTEXT_NAMESPACE
