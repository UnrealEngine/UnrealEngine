// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAFSandboxStateTreeUXValueEditors.h"

#include "Conditions/AnimNextStateTreeRigVMConditionBase.h"
#include "ContentBrowserModule.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IContentBrowserSingleton.h"
#include "Input/DragAndDrop.h"
#include "Modules/ModuleManager.h"
#include "SStateTreeUXPicker.h"
#include "StateTree.h"
#include "StateTreeEditorNode.h"
#include "StateTreeUXBinding.h"
#include "StateTreeState.h"
#include "StateTreeViewModel.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Tasks/AnimNextStateTreeRigVMTaskBase.h"
#include "Types/ISlateMetaData.h"
#include "UAFSandboxStateTreeUXEdits.h"
#include "UAFSandboxStateTreeUXLibrary.h"
#include "UAFSandboxStateTreeUXStyle.h"
#include "UAFSandboxStateTreeUXWidgets.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "UAFSandboxStateTreeUXValueEditors"

namespace UE::UAF::StateTreeUX
{
namespace Private
{
	constexpr float ValueFieldWidth = 64.0f;

	FText GetOperatorLabel(UE::StateTree::EComparisonOperator Operator)
	{
		switch (Operator)
		{
		case UE::StateTree::EComparisonOperator::Less:
			return FText::FromString(TEXT("<"));
		case UE::StateTree::EComparisonOperator::LessOrEqual:
			return FText::FromString(TEXT("<="));
		case UE::StateTree::EComparisonOperator::Equal:
			return FText::FromString(TEXT("="));
		case UE::StateTree::EComparisonOperator::NotEqual:
			return FText::FromString(TEXT("!="));
		case UE::StateTree::EComparisonOperator::GreaterOrEqual:
			return FText::FromString(TEXT(">="));
		default:
			return FText::FromString(TEXT(">"));
		}
	}

	FText GetEnumEntryLabel(const UEnum* Enum, int64 Value)
	{
		return Enum ? Enum->GetDisplayNameTextByValue(Value) : FText::AsNumber(Value);
	}

	TSharedRef<SWidget> MakeCompactCombo(FName Tag, const FText& Label, const FText& ToolTip, FOnGetContent OnGetMenu)
	{
		return SNew(SComboButton)
			.AddMetaData<FTagMetaData>(FTagMetaData(Tag))
			.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButton")
			.ContentPadding(FMargin(4.0f, 0.0f))
			.ToolTipText(ToolTip)
			.OnGetMenuContent(OnGetMenu)
			.ButtonContent()
			[
				SNew(STextBlock)
				.Text(Label)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
				.ColorAndOpacity(FStyle::Color("Text"))
			];
	}

	TSharedRef<SWidget> MakeEnumMenu(const UEnum* Enum, TFunction<void(int64)> OnPicked)
	{
		FMenuBuilder MenuBuilder(true, nullptr);
		for (int32 Index = 0; Enum && Index < Enum->NumEnums() - 1; ++Index)
		{
			if (Enum->HasMetaData(TEXT("Hidden"), Index))
			{
				continue;
			}
			const int64 Value = Enum->GetValueByIndex(Index);
			MenuBuilder.AddMenuEntry(Enum->GetDisplayNameTextByIndex(Index), FText::GetEmpty(), FSlateIcon(),
				FUIAction(FExecuteAction::CreateLambda([OnPicked, Value]() { OnPicked(Value); })));
		}
		return MenuBuilder.MakeWidget();
	}

	TSharedRef<SWidget> MakeNumberField(double Value, bool bInteger, TFunction<void(double)> OnCommitted)
	{
		return SNew(SBox)
			.AddMetaData<FTagMetaData>(FTagMetaData("UX.ValueField"))
			.WidthOverride(ValueFieldWidth)
			[
				SNew(SNumericEntryBox<double>)
				.Value(Value)
				.AllowSpin(false)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
				.MinDesiredValueWidth(36.0f)
				.Delta(bInteger ? 1.0 : 0.1)
				.OnValueCommitted_Lambda([OnCommitted, bInteger](double NewValue, ETextCommit::Type)
				{
					OnCommitted(bInteger ? FMath::RoundToDouble(NewValue) : NewValue);
				})
			];
	}

	/** Binds an edit to one node by ID, so the callback still finds it after the card rebuilds. */
	template<typename ValueType>
	TFunction<void(ValueType)> MakeNodeEdit(UStateTreeState& State, const FGuid& NodeID, TFunction<void(UStateTreeState&, const FGuid&, ValueType)> Edit)
	{
		return [WeakState = TWeakObjectPtr<UStateTreeState>(&State), NodeID, Edit = MoveTemp(Edit)](ValueType Value)
		{
			if (UStateTreeState* EditedState = WeakState.Get())
			{
				Edit(*EditedState, NodeID, Value);
			}
		};
	}

	void AddEntry(FMenuBuilder& MenuBuilder, const FText& Label, const FText& Note, TFunction<void()> OnPicked)
	{
		MenuBuilder.AddMenuEntry(Label, Note, FSlateIcon(), FUIAction(FExecuteAction::CreateLambda(MoveTemp(OnPicked))));
	}
}

FText GetConditionRowText(const FStateTreeViewModel& ViewModel, const FStateTreeEditorNode& Condition)
{
	const TOptional<Edits::FCompareInfo> Compare = Edits::GetCompareInfo(Condition);
	if (Compare.IsSet() && !Compare->VariableName.IsNone())
	{
		return FText::FromName(Compare->VariableName);
	}
	return GetNodeText(ViewModel, Condition);
}

FText GetTaskRowText(const FStateTreeViewModel& ViewModel, const FStateTreeEditorNode& Task)
{
	const TOptional<Edits::FSetValueInfo> SetValue = Edits::GetSetValueInfo(Task);
	if (SetValue.IsSet() && !SetValue->VariableName.IsNone())
	{
		return FText::Format(LOCTEXT("SetRowText", "Set {0}"), FText::FromName(SetValue->VariableName));
	}
	return GetNodeText(ViewModel, Task);
}

TSharedPtr<SWidget> MakeConditionValueEditor(UStateTreeState& State, const FStateTreeEditorNode& Condition)
{
	const TOptional<Edits::FCompareInfo> Compare = Edits::GetCompareInfo(Condition);
	if (!Compare.IsSet() || Compare->Kind == Edits::ECompareKind::Bool)
	{
		return nullptr;
	}

	const FGuid NodeID = Condition.ID;
	TSharedRef<SHorizontalBox> Editor = SNew(SHorizontalBox);
	if (Compare->Kind == Edits::ECompareKind::Enum)
	{
		Editor->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.0f, 0.0f, 4.0f, 0.0f)
		[
			SNew(STextBlock)
			.Text(FText::FromString(TEXT("=")))
			.ColorAndOpacity(FStyle::Color("TextDim"))
		];
		const TFunction<void(int64)> OnPicked = Private::MakeNodeEdit<int64>(State, NodeID, [](UStateTreeState& EditedState, const FGuid& ID, int64 Value) { Edits::SetCompareValue(EditedState, ID, static_cast<double>(Value)); });
		const UEnum* Enum = Compare->Enum;
		Editor->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			Private::MakeCompactCombo("UX.EnumValue", Private::GetEnumEntryLabel(Enum, static_cast<int64>(Compare->Number)), LOCTEXT("EnumValueTip", "The entry the variable must equal (the tick flips it to must not equal)"),
				FOnGetContent::CreateLambda([Enum, OnPicked]() { return Private::MakeEnumMenu(Enum, OnPicked); }))
		];
		return Editor;
	}

	const TFunction<void(UE::StateTree::EComparisonOperator)> OnOperatorPicked = Private::MakeNodeEdit<UE::StateTree::EComparisonOperator>(State, NodeID, [](UStateTreeState& EditedState, const FGuid& ID, UE::StateTree::EComparisonOperator Operator) { Edits::SetCompareOperator(EditedState, ID, Operator); });
	Editor->AddSlot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	.Padding(0.0f, 0.0f, 4.0f, 0.0f)
	[
		Private::MakeCompactCombo("UX.Operator", Private::GetOperatorLabel(Compare->Operator), LOCTEXT("OperatorTip", "How the variable is compared"),
			FOnGetContent::CreateLambda([OnOperatorPicked]()
			{
				FMenuBuilder MenuBuilder(true, nullptr);
				for (const UE::StateTree::EComparisonOperator Operator : { UE::StateTree::EComparisonOperator::Less, UE::StateTree::EComparisonOperator::LessOrEqual,
					UE::StateTree::EComparisonOperator::Equal, UE::StateTree::EComparisonOperator::NotEqual, UE::StateTree::EComparisonOperator::GreaterOrEqual,
					UE::StateTree::EComparisonOperator::Greater })
				{
					Private::AddEntry(MenuBuilder, Private::GetOperatorLabel(Operator), FText::GetEmpty(), [OnOperatorPicked, Operator]() { OnOperatorPicked(Operator); });
				}
				return MenuBuilder.MakeWidget();
			}))
	];

	const TFunction<void(double)> OnValueCommitted = Private::MakeNodeEdit<double>(State, NodeID, [](UStateTreeState& EditedState, const FGuid& ID, double Value) { Edits::SetCompareValue(EditedState, ID, Value); });
	Editor->AddSlot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	[
		Private::MakeNumberField(Compare->Number, Compare->Kind == Edits::ECompareKind::Integer, OnValueCommitted)
	];
	return Editor;
}

TSharedPtr<SWidget> MakeTaskValueEditor(UStateTreeState& State, const FStateTreeEditorNode& Task)
{
	const TOptional<Edits::FSetValueInfo> SetValue = Edits::GetSetValueInfo(Task);
	if (!SetValue.IsSet())
	{
		return nullptr;
	}

	const TFunction<void(double)> OnValue = Private::MakeNodeEdit<double>(State, Task.ID, [](UStateTreeState& EditedState, const FGuid& ID, double Value) { Edits::SetSetVariableValue(EditedState, ID, Value); });
	switch (SetValue->ValueType)
	{
	case EPropertyBagPropertyType::Bool:
		return SNew(SCheckBox)
			.AddMetaData<FTagMetaData>(FTagMetaData("UX.ValueCheck"))
			.IsChecked(SetValue->Number != 0.0 ? ECheckBoxState::Checked : ECheckBoxState::Unchecked)
			.OnCheckStateChanged_Lambda([OnValue](ECheckBoxState NewState) { OnValue(NewState == ECheckBoxState::Checked ? 1.0 : 0.0); });
	case EPropertyBagPropertyType::Float:
	case EPropertyBagPropertyType::Double:
	case EPropertyBagPropertyType::Int32:
	case EPropertyBagPropertyType::Int64:
	{
		const bool bInteger = SetValue->ValueType == EPropertyBagPropertyType::Int32 || SetValue->ValueType == EPropertyBagPropertyType::Int64;
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 4.0f, 0.0f)
			[
				SNew(STextBlock).Text(FText::FromString(TEXT("="))).ColorAndOpacity(FStyle::Color("TextDim"))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				Private::MakeNumberField(SetValue->Number, bInteger, OnValue)
			];
	}
	case EPropertyBagPropertyType::Enum:
	{
		const UEnum* Enum = SetValue->Enum;
		return Private::MakeCompactCombo("UX.EnumValue", Private::GetEnumEntryLabel(Enum, static_cast<int64>(SetValue->Number)), LOCTEXT("SetEnumTip", "The entry to set"),
			FOnGetContent::CreateLambda([Enum, OnValue]() { return Private::MakeEnumMenu(Enum, [OnValue](int64 Value) { OnValue(static_cast<double>(Value)); }); }));
	}
	default:
		// Vectors, curves and other values have no single field here; their value is edited in Details
		return SNew(STextBlock)
			.Text(LOCTEXT("NoValueField", "\u2014"))
			.Font(FCoreStyle::GetDefaultFontStyle("Regular", 11))
			.ToolTipText(FText::Format(LOCTEXT("SetInDetails", "A {0} value has no field here \u2014 set it in Details"), UEnum::GetDisplayValueAsText(SetValue->ValueType)))
			.ColorAndOpacity(FStyle::Color("TextFaint"));
	}
}

namespace Private
{
	void AddManageFooter(TArray<FPickerSection>& Sections, const UStateTree* StateTree)
	{
		FPickerSection& Footer = Sections.AddDefaulted_GetRef();
		Footer.bFooter = true;
		const TWeakObjectPtr<const UStateTree> WeakTree = StateTree;
		const auto MakeManageEntry = [WeakTree](const FText& Label, FName TabName)
		{
			FPickerEntry Entry{ Label, FText::GetEmpty(), [WeakTree, TabName]()
			{
				if (!FStateTreeUXBinding::InvokeWorkspaceTab(WeakTree.Get(), TabName))
				{
					ShowToast(LOCTEXT("NoWorkspaceTab", "Open this State Tree in its UAF workspace to manage variables and functions."));
				}
			} };
			Entry.Icon = "gear";
			Entry.IconColor = FStyle::Color("TextDim");
			return Entry;
		};
		Footer.Entries.Add(MakeManageEntry(LOCTEXT("ManageVariables", "Manage in the Variables tab"), "VariablesTab"));
		Footer.Entries.Add(MakeManageEntry(LOCTEXT("ManageFunctions", "Manage in the Functions tab"), "FunctionsTab"));
	}
}

TSharedRef<SWidget> MakeConditionPickerMenu(const FStateTreeViewModel& ViewModel, UStateTreeState& State, const FGuid& TransitionID)
{
	const UStateTree* StateTree = ViewModel.GetStateTree();
	const TWeakObjectPtr<UStateTreeState> WeakState = &State;
	TArray<FPickerSection> Sections;

	if (StateTree)
	{
		FPickerSection& VariableSection = Sections.AddDefaulted_GetRef();
		VariableSection.Heading = LOCTEXT("VariablesSection", "Variables");
		for (const Library::FVariableEntry& Variable : Library::GetVariables(*StateTree))
		{
			if (Library::CanTestVariable(Variable.Type))
			{
				FPickerEntry& Entry = VariableSection.Entries.Add_GetRef({ FText::FromName(Variable.Name), Library::GetTypeLabel(Variable.Type), [WeakState, TransitionID, Variable]()
				{
					if (UStateTreeState* EditedState = WeakState.Get())
					{
						Edits::AddVariableCondition(*EditedState, TransitionID, Variable);
					}
				} });
				Entry.Icon = "condVar";
				Entry.IconColor = GetValueTypeColor(Variable.Type.GetValueType());
			}
		}

		FPickerSection& FunctionSection = Sections.AddDefaulted_GetRef();
		FunctionSection.Heading = LOCTEXT("FunctionsSection", "Functions");
		for (const Library::FFunctionEntry& Function : Library::GetFunctions(*StateTree))
		{
			if (Function.bReturnsBool)
			{
				FPickerEntry& Entry = FunctionSection.Entries.Add_GetRef({ Function.GetDisplayName(), LOCTEXT("ReturnsBool", "bool"), [WeakState, TransitionID, Function]()
				{
					if (UStateTreeState* EditedState = WeakState.Get())
					{
						Edits::AddFunctionCondition(*EditedState, TransitionID, Function);
					}
				} });
				Entry.Icon = "fx";
				Entry.IconColor = GetConditionKindColor(EConditionKind::Function);
			}
		}
	}

	// Branch Windows only mean something on a transition, so they get their own section there and stay in Other on a state
	FPickerSection& BranchSection = Sections.AddDefaulted_GetRef();
	BranchSection.Heading = LOCTEXT("BranchWindowSection", "Branch Window");
	FPickerSection& OtherSection = Sections.AddDefaulted_GetRef();
	OtherSection.Heading = LOCTEXT("OtherConditions", "Other conditions");
	for (const UScriptStruct* Struct : Edits::GetPickableNodeStructs(ViewModel, Edits::ENodePickerKind::EnterCondition))
	{
		// A function condition picked here would have no function; the Functions section makes bound ones
		if (Struct->IsChildOf(FAnimNextStateTreeRigVMConditionBase::StaticStruct()))
		{
			continue;
		}
		const bool bBranchWindow = TransitionID.IsValid() && Struct->GetName().Contains(TEXT("BranchWindow"));
		FPickerSection& TargetSection = bBranchWindow ? BranchSection : OtherSection;
		TargetSection.Entries.Add({ Struct->GetDisplayNameText(), FText::GetEmpty(), [WeakState, TransitionID, WeakStruct = TWeakObjectPtr<const UScriptStruct>(Struct)]()
		{
			UStateTreeState* EditedState = WeakState.Get();
			const UScriptStruct* Picked = WeakStruct.Get();
			if (EditedState && Picked)
			{
				if (TransitionID.IsValid())
				{
					Edits::AddTransitionCondition(*EditedState, TransitionID, *Picked);
				}
				else
				{
					Edits::AddEnterCondition(*EditedState, *Picked);
				}
			}
		} });
	}
	for (FPickerEntry& Entry : BranchSection.Entries)
	{
		Entry.Icon = "condBranch";
		Entry.IconColor = GetConditionKindColor(EConditionKind::BranchWindow);
	}
	Private::AddManageFooter(Sections, ViewModel.GetStateTree());
	return SNew(SStateTreeUXPicker)
		.Title(TransitionID.IsValid() ? LOCTEXT("AddTransitionConditionTitle", "Add a transition condition") : LOCTEXT("AddEnterConditionTitle", "Add an enter condition"))
		.Sections(MoveTemp(Sections))
		.EmptyText(LOCTEXT("NothingToPick", "(nothing to pick \u2014 add a variable or function)"));
}

TSharedRef<SWidget> MakeTaskPickerMenu(const FStateTreeViewModel& ViewModel, UStateTreeState& State, ETaskPhase Phase)
{
	const UStateTree* StateTree = ViewModel.GetStateTree();
	const TWeakObjectPtr<UStateTreeState> WeakState = &State;
	TArray<FPickerSection> Sections;

	if (StateTree)
	{
		FPickerSection& FunctionSection = Sections.AddDefaulted_GetRef();
		FunctionSection.Heading = LOCTEXT("FunctionsSection", "Functions");
		for (const Library::FFunctionEntry& Function : Library::GetFunctions(*StateTree))
		{
			FPickerEntry& Entry = FunctionSection.Entries.Add_GetRef({ Function.GetDisplayName(), FText::GetEmpty(), [WeakState, Phase, Function]()
			{
				if (UStateTreeState* EditedState = WeakState.Get())
				{
					Edits::AddFunctionTask(*EditedState, Function, Phase);
				}
			} });
			Entry.Icon = "fx";
			Entry.IconColor = FStyle::Color("Task");
		}

		FPickerSection& SetSection = Sections.AddDefaulted_GetRef();
		SetSection.Heading = LOCTEXT("SetVariableSection", "Set a variable");
		for (const Library::FVariableEntry& Variable : Library::GetVariables(*StateTree))
		{
			FPickerEntry& Entry = SetSection.Entries.Add_GetRef({ FText::Format(LOCTEXT("SetEntry", "Set {0}"), FText::FromName(Variable.Name)), Library::GetTypeLabel(Variable.Type), [WeakState, Phase, Variable]()
			{
				if (UStateTreeState* EditedState = WeakState.Get())
				{
					Edits::AddSetVariableTask(*EditedState, Variable, Phase);
				}
			} });
			Entry.Icon = "condVar";
			Entry.IconColor = GetValueTypeColor(Variable.Type.GetValueType());
		}
	}

	FPickerSection& OtherSection = Sections.AddDefaulted_GetRef();
	OtherSection.Heading = LOCTEXT("OtherTasks", "Other tasks");
	for (const UScriptStruct* Struct : Edits::GetPickableNodeStructs(ViewModel, Edits::ENodePickerKind::Task))
	{
		// A function task picked here would have no function; the Functions section makes bound ones
		if (Struct->IsChildOf(FAnimNextStateTreeRigVMTaskBase::StaticStruct()))
		{
			continue;
		}
		OtherSection.Entries.Add({ Struct->GetDisplayNameText(), FText::GetEmpty(), [WeakState, Phase, WeakStruct = TWeakObjectPtr<const UScriptStruct>(Struct)]()
		{
			UStateTreeState* EditedState = WeakState.Get();
			const UScriptStruct* Picked = WeakStruct.Get();
			if (EditedState && Picked)
			{
				Edits::AddTask(*EditedState, *Picked, Phase);
			}
		} });
	}
	Private::AddManageFooter(Sections, ViewModel.GetStateTree());
	return SNew(SStateTreeUXPicker)
		.Title(FText::Format(LOCTEXT("AddTaskTitle", "Add a task to {0}"), GetPhaseLabel(Phase)))
		.Sections(MoveTemp(Sections))
		.EmptyText(LOCTEXT("NothingToPickTask", "(nothing to pick)"));
}

TSharedRef<SWidget> MakeAnimationAssetPicker(UStateTreeState& State)
{
	FAssetPickerConfig Config;
	for (const UClass* Class : Edits::GetAnimationAssetClasses())
	{
		Config.Filter.ClassPaths.Add(Class->GetClassPathName());
	}
	Config.Filter.bRecursiveClasses = true;
	Config.OnShouldFilterAsset = FOnShouldFilterAsset::CreateLambda([](const FAssetData& AssetData) { return !Edits::CanUseAsAnimationAsset(AssetData); });
	Config.OnAssetSelected = FOnAssetSelected::CreateLambda([WeakState = TWeakObjectPtr<UStateTreeState>(&State)](const FAssetData& AssetData)
	{
		UStateTreeState* EditedState = WeakState.Get();
		UObject* Asset = AssetData.GetAsset();
		if (EditedState && Asset)
		{
			FSlateApplication::Get().DismissAllMenus();
			Edits::SetAnimationAsset(*EditedState, *Asset);
		}
	});
	Config.InitialAssetViewType = EAssetViewType::List;
	Config.bAllowNullSelection = false;
	Config.bFocusSearchBoxWhenOpened = true;
	Config.bShowBottomToolbar = true;

	FContentBrowserModule& ContentBrowser = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser");
	return SNew(SBox)
		.AddMetaData<FTagMetaData>(FTagMetaData("UX.AssetPicker"))
		.WidthOverride(420.0f)
		.HeightOverride(480.0f)
		[
			ContentBrowser.Get().CreateAssetPicker(Config)
		];
}

bool DropLibraryItemOnConditions(UStateTreeState& State, const FGuid& TransitionID, const FDragDropOperation& Operation, const TSharedPtr<UE::Workspace::IWorkspaceEditor>& WorkspaceEditor)
{
	TOptional<Library::FVariableEntry> Variable;
	TOptional<Library::FFunctionEntry> Function;
	if (!Library::ResolveLibraryDrag(Operation, WorkspaceEditor, Variable, Function))
	{
		return false;
	}

	if (Variable.IsSet())
	{
		if (!Library::CanTestVariable(Variable->Type))
		{
			ShowToast(FText::Format(LOCTEXT("UntestableVariable", "{0} is a {1}, which has no single test, so it cannot be a condition."), FText::FromName(Variable->Name), Library::GetTypeLabel(Variable->Type)));
			return false;
		}
		Edits::AddVariableCondition(State, TransitionID, *Variable);
		ShowToast(FText::Format(LOCTEXT("VariableGates", "{0} gates {1} \u2014 set the test on the row"), FText::FromName(Variable->Name), TransitionID.IsValid() ? LOCTEXT("TheTransition", "the transition") : FText::FromName(State.Name)));
		return true;
	}

	if (!Function->bReturnsBool)
	{
		ShowToast(FText::Format(LOCTEXT("TaskFunctionRefused", "\"{0}\" returns no bool, so it cannot gate anything \u2014 drop it into a Logical Task box instead."), Function->GetDisplayName()));
		return false;
	}
	Edits::AddFunctionCondition(State, TransitionID, *Function);
	ShowToast(FText::Format(LOCTEXT("FunctionGates", "{0} gates {1}"), Function->GetDisplayName(), TransitionID.IsValid() ? LOCTEXT("TheTransition", "the transition") : FText::FromName(State.Name)));
	return true;
}

bool DropLibraryItemOnPhase(UStateTreeState& State, ETaskPhase Phase, const FDragDropOperation& Operation, const TSharedPtr<UE::Workspace::IWorkspaceEditor>& WorkspaceEditor)
{
	TOptional<Library::FVariableEntry> Variable;
	TOptional<Library::FFunctionEntry> Function;
	if (!Library::ResolveLibraryDrag(Operation, WorkspaceEditor, Variable, Function))
	{
		return false;
	}

	if (Variable.IsSet())
	{
		Edits::AddSetVariableTask(State, *Variable, Phase);
		ShowToast(FText::Format(LOCTEXT("PhaseSets", "{0} on {1} sets {2} \u2014 choose the value on the row"), GetPhaseLabel(Phase), FText::FromName(State.Name), FText::FromName(Variable->Name)));
		return true;
	}

	Edits::AddFunctionTask(State, *Function, Phase);
	ShowToast(FText::Format(LOCTEXT("FunctionRuns", "{0} runs {1} on {2}"), Function->GetDisplayName(), GetPhaseLabel(Phase), FText::FromName(State.Name)));
	return true;
}

bool CanDropLibraryItemAsCondition(const FDragDropOperation& Operation, const TSharedPtr<UE::Workspace::IWorkspaceEditor>& WorkspaceEditor)
{
	TOptional<Library::FVariableEntry> Variable;
	TOptional<Library::FFunctionEntry> Function;
	if (!Library::ResolveLibraryDrag(Operation, WorkspaceEditor, Variable, Function))
	{
		return false;
	}
	return Variable.IsSet() ? Library::CanTestVariable(Variable->Type) : Function.IsSet() && Function->bReturnsBool;
}

bool CanDropLibraryItemAsTask(const FDragDropOperation& Operation, const TSharedPtr<UE::Workspace::IWorkspaceEditor>& WorkspaceEditor)
{
	TOptional<Library::FVariableEntry> Variable;
	TOptional<Library::FFunctionEntry> Function;
	if (!Library::ResolveLibraryDrag(Operation, WorkspaceEditor, Variable, Function))
	{
		return false;
	}
	return Variable.IsSet() ? Library::CanSetVariable(Variable->Type) : Function.IsSet();
}
}

#undef LOCTEXT_NAMESPACE
