// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraParameterNavigation.h"

#include "Framework/Application/SlateApplication.h"
#include "IDetailTreeNode.h"
#include "PropertyHandle.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Notifications/NotificationManager.h"
#include "NiagaraEditorCommon.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraParameterReferences.h"
#include "NiagaraRendererProperties.h"
#include "Stateless/NiagaraStatelessModule.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraEmitterViewModel.h"
#include "ViewModels/NiagaraSystemSelectionViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/Stack/NiagaraStackFunctionInput.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"
#include "ViewModels/Stack/NiagaraStackItemGroup.h"
#include "ViewModels/Stack/NiagaraStackModuleItem.h"
#include "ViewModels/Stack/NiagaraStackObject.h"
#include "ViewModels/Stack/NiagaraStackPropertyRow.h"
#include "ViewModels/Stack/NiagaraStackRendererItem.h"
#include "ViewModels/Stack/NiagaraStackStatelessEmitterSimulateGroup.h"
#include "ViewModels/Stack/NiagaraStackViewModel.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "NiagaraParameterNavigation"

namespace NiagaraParameterNavigationPrivate
{
	void ShowNotification(const FText& Message)
	{
		FNotificationInfo Info(Message);
		Info.ExpireDuration = 5.0f;
		FSlateNotificationManager::Get().AddNotification(Info);
	}

	TArray<UNiagaraStackEntry*> GetAllStackEntries(FNiagaraSystemViewModel& SystemViewModel)
	{
		TArray<UNiagaraStackEntry*> Entries;

		auto AppendFromStack = [&Entries](UNiagaraStackViewModel* StackViewModel)
		{
			if (UNiagaraStackEntry* RootEntry = StackViewModel != nullptr ? StackViewModel->GetRootEntry() : nullptr)
			{
				RootEntry->GetUnfilteredChildrenOfType(Entries, true);
			}
		};

		AppendFromStack(SystemViewModel.GetSystemStackViewModel());
		for (const TSharedRef<FNiagaraEmitterHandleViewModel>& EmitterHandleViewModel : SystemViewModel.GetEmitterHandleViewModels())
		{
			AppendFromStack(EmitterHandleViewModel->GetEmitterStackViewModel());
		}

		return Entries;
	}

	/** The object whose serialized bindings a selected entry, or its owning row, belongs to. */
	UObject* FindBindingHost(UNiagaraStackEntry& Entry)
	{
		if (const UNiagaraStackStatelessModuleItem* StatelessItem = Cast<UNiagaraStackStatelessModuleItem>(&Entry))
		{
			return StatelessItem->GetStatelessModule();
		}

		if (UNiagaraStackObject* StackObject = Cast<UNiagaraStackObject>(&Entry))
		{
			return StackObject->GetDisplayedObject();
		}

		if (UNiagaraStackRendererItem* RendererItem = Cast<UNiagaraStackRendererItem>(&Entry))
		{
			return RendererItem->GetRendererProperties();
		}

		if (const UNiagaraStackStatelessModuleItem* OwningStatelessItem = Entry.GetTypedOuter<UNiagaraStackStatelessModuleItem>())
		{
			return OwningStatelessItem->GetStatelessModule();
		}

		if (UNiagaraStackObject* OwningStackObject = Entry.GetTypedOuter<UNiagaraStackObject>())
		{
			return OwningStackObject->GetDisplayedObject();
		}

		return nullptr;
	}

	/** The address a property row edits, used to tell which binding the row is. */
	const void* GetPropertyRowAddress(UNiagaraStackEntry& Entry)
	{
		const UNiagaraStackPropertyRow* PropertyRow = Cast<UNiagaraStackPropertyRow>(&Entry);
		if (PropertyRow == nullptr)
		{
			return nullptr;
		}

		const TSharedPtr<IPropertyHandle> PropertyHandle = PropertyRow->GetDetailTreeNode()->CreatePropertyHandle();
		if (PropertyHandle.IsValid() == false || PropertyHandle->IsValidHandle() == false)
		{
			return nullptr;
		}

		TArray<void*> RawData;
		PropertyHandle->AccessRawData(RawData);
		return RawData.Num() == 1 ? RawData[0] : nullptr;
	}

	bool MatchesParameter(const FNiagaraVariableBase& Candidate, const FNiagaraVariableBase& Parameter)
	{
		return Candidate.GetName() == Parameter.GetName();
	}

	/** True when any binding serialized on Object names Parameter. */
	bool ObjectBindsParameter(UObject* Object, const FNiagaraVariableBase& Parameter)
	{
		if (Object == nullptr)
		{
			return false;
		}

		bool bBinds = false;
		FNiagaraParameterReferenceWalk::ForEachReference(
			Object,
			[&bBinds, &Parameter](const FNiagaraParameterReference& Reference)
			{
				bBinds |= MatchesParameter(Reference.Parameter, Parameter) || MatchesParameter(Reference.AliasedParameter, Parameter);
			}
		);

		return bBinds;
	}

	/** The property row under Container that edits a binding on Host naming Parameter. */
	UNiagaraStackEntry* FindBindingRow(UNiagaraStackEntry& Container, UObject* Host, const FNiagaraVariableBase& Parameter)
	{
		if (Host == nullptr)
		{
			return nullptr;
		}

		TSet<const void*> BindingAddresses;
		FNiagaraParameterReferenceWalk::ForEachReference(
			Host,
			[&BindingAddresses, &Parameter](const FNiagaraParameterReference& Reference)
			{
				if (MatchesParameter(Reference.Parameter, Parameter) || MatchesParameter(Reference.AliasedParameter, Parameter))
				{
					BindingAddresses.Add(Reference.Binding);
				}
			}
		);

		if (BindingAddresses.IsEmpty())
		{
			return nullptr;
		}

		TArray<UNiagaraStackPropertyRow*> PropertyRows;
		Container.GetUnfilteredChildrenOfType(PropertyRows, true);
		for (UNiagaraStackPropertyRow* PropertyRow : PropertyRows)
		{
			if (BindingAddresses.Contains(GetPropertyRowAddress(*PropertyRow)))
			{
				return PropertyRow;
			}
		}

		return nullptr;
	}

	UNiagaraStackFunctionInput* FindReadingInput(UNiagaraStackModuleItem& ModuleItem, const FNiagaraVariableBase& Parameter)
	{
		TArray<UNiagaraStackFunctionInput*> Inputs;
		ModuleItem.GetUnfilteredChildrenOfType(Inputs, true);

		for (UNiagaraStackFunctionInput* Input : Inputs)
		{
			if (Input != nullptr && Input->GetValueMode() == UNiagaraStackFunctionInput::EValueMode::Linked && MatchesParameter(Input->GetLinkedParameterValue(), Parameter))
			{
				return Input;
			}
		}

		return nullptr;
	}

	/** The Set Parameters row assigning Parameter, whose input name is the assignment target. */
	UNiagaraStackFunctionInput* FindAssignmentInput(UNiagaraStackModuleItem& ModuleItem, const FNiagaraVariableBase& Parameter)
	{
		if (Cast<UNiagaraNodeAssignment>(&ModuleItem.GetModuleNode()) == nullptr)
		{
			return nullptr;
		}

		TArray<UNiagaraStackFunctionInput*> Inputs;
		ModuleItem.GetUnfilteredChildrenOfType(Inputs, true);

		for (UNiagaraStackFunctionInput* Input : Inputs)
		{
			if (Input != nullptr && Input->GetInputParameterHandlePath().Num() == 1 && Input->GetInputParameterHandle().GetName() == Parameter.GetName())
			{
				return Input;
			}
		}

		return nullptr;
	}

	/** Covers every module, not only the Set Parameters modules that assign a parameter directly. */
	bool ModuleWritesParameter(UNiagaraStackModuleItem& ModuleItem, const FNiagaraVariableBase& Parameter)
	{
		UNiagaraNodeFunctionCall& ModuleNode = ModuleItem.GetModuleNode();

		if (const UNiagaraNodeAssignment* AssignmentNode = Cast<UNiagaraNodeAssignment>(&ModuleNode))
		{
			return AssignmentNode->GetAssignmentTargets().ContainsByPredicate(
				[&Parameter](const FNiagaraVariable& Target) { return MatchesParameter(Target, Parameter); });
		}

		const UNiagaraNodeOutput* OutputNode = FNiagaraStackGraphUtilities::GetEmitterOutputNodeForStackNode(ModuleNode);
		const TSharedPtr<FNiagaraEmitterViewModel> EmitterViewModel = ModuleItem.GetEmitterViewModel();
		FCompileConstantResolver ConstantResolver = OutputNode != nullptr && EmitterViewModel.IsValid()
			? FCompileConstantResolver(EmitterViewModel->GetEmitter(), OutputNode->GetUsage(), ModuleNode.DebugState)
			: FCompileConstantResolver();

		TArray<FNiagaraVariable> OutputVariables;
		TArray<FNiagaraVariable> OutputVariablesWithOriginalAliasesIntact;
		FNiagaraStackGraphUtilities::GetStackFunctionOutputVariables(ModuleNode, ConstantResolver, OutputVariables, OutputVariablesWithOriginalAliasesIntact);

		return OutputVariables.ContainsByPredicate([&Parameter](const FNiagaraVariable& Output) { return MatchesParameter(Output, Parameter); })
			|| OutputVariablesWithOriginalAliasesIntact.ContainsByPredicate([&Parameter](const FNiagaraVariable& Output) { return MatchesParameter(Output, Parameter); });
	}

	bool StatelessModuleWritesParameter(UNiagaraStatelessModule& StatelessModule, const FNiagaraVariableBase& Parameter)
	{
		TArray<FNiagaraVariableBase> OutputVariables;
		StatelessModule.GetOutputVariables(OutputVariables, UNiagaraStatelessModule::EVariableFilter::Used);

		return OutputVariables.ContainsByPredicate([&Parameter](const FNiagaraVariableBase& Output) { return MatchesParameter(Output, Parameter); });
	}

	void AddParameterSubMenus(FMenuBuilder& MenuBuilder, TSharedRef<FNiagaraSystemViewModel> SystemViewModel, TConstArrayView<FNiagaraVariableBase> Parameters)
	{
		for (const FNiagaraVariableBase& Parameter : Parameters)
		{
			MenuBuilder.AddSubMenu(
				FText::FromName(Parameter.GetName()),
				LOCTEXT("ParameterUsagesToolTip", "Select a place in the stack that reads or writes this parameter."),
				FNewMenuDelegate::CreateLambda(
					[SystemViewModel, Parameter](FMenuBuilder& SubMenuBuilder)
					{
						FNiagaraParameterNavigation::BuildUsageMenu(SubMenuBuilder, SystemViewModel, Parameter);
					}
				)
			);
		}
	}
}

FText FNiagaraParameterUsageLocation::GetDisplayText() const
{
	const UNiagaraStackEntry* StackEntry = Entry.Get();
	if (StackEntry == nullptr)
	{
		return FText::GetEmpty();
	}

	TArray<FText> LocationParts;

	const TSharedPtr<FNiagaraEmitterViewModel> EmitterViewModel = StackEntry->GetEmitterViewModel();
	if (EmitterViewModel.IsValid())
	{
		for (const TSharedRef<FNiagaraEmitterHandleViewModel>& HandleViewModel : StackEntry->GetSystemViewModel()->GetEmitterHandleViewModels())
		{
			if (HandleViewModel->GetEmitterViewModel() == EmitterViewModel)
			{
				LocationParts.Add(HandleViewModel->GetNameText());
				break;
			}
		}
	}

	if (const UNiagaraStackItemGroup* OwningGroup = StackEntry->GetTypedOuter<UNiagaraStackItemGroup>())
	{
		LocationParts.Add(OwningGroup->GetDisplayName());
	}

	LocationParts.Add(StackEntry->GetDisplayName());
	const FText Location = FText::Join(INVTEXT(" - "), LocationParts);

	if (bRead && bWrite)
	{
		return FText::Format(LOCTEXT("ReadWriteUsage", "Read+Write {0}"), Location);
	}

	return bRead ? FText::Format(LOCTEXT("ReadUsage", "Read {0}"), Location) : FText::Format(LOCTEXT("WriteUsage", "Write {0}"), Location);
}

TArray<FNiagaraParameterUsageLocation> FNiagaraParameterNavigation::GatherUsages(FNiagaraSystemViewModel& SystemViewModel, const FNiagaraVariableBase& Parameter)
{
	using namespace NiagaraParameterNavigationPrivate;

	TArray<FNiagaraParameterUsageLocation> Usages;
	if (Parameter.GetName().IsNone())
	{
		return Usages;
	}

	auto AddUsage = [&Usages](UNiagaraStackEntry* Entry, UNiagaraStackEntry* Row, bool bRead, bool bWrite)
	{
		if (Entry == nullptr || (bRead == false && bWrite == false))
		{
			return;
		}

		if (FNiagaraParameterUsageLocation* Existing = Usages.FindByPredicate([Entry](const FNiagaraParameterUsageLocation& Usage) { return Usage.Entry == Entry; }))
		{
			Existing->bRead |= bRead;
			Existing->bWrite |= bWrite;
			if (Existing->Row.IsValid() == false)
			{
				Existing->Row = Row;
			}
			return;
		}

		Usages.Add({ Entry, Row, bRead, bWrite });
	};

	// A stateless module item owns a stack object displaying the same module; without this the
	// module is reported twice, once through an entry that has no name of its own.
	TSet<const UObject*> ObjectsCoveredBySpecificEntries;
	for (UNiagaraStackEntry* Entry : GetAllStackEntries(SystemViewModel))
	{
		if (const UNiagaraStackStatelessModuleItem* StatelessItem = Cast<UNiagaraStackStatelessModuleItem>(Entry))
		{
			ObjectsCoveredBySpecificEntries.Add(StatelessItem->GetStatelessModule());
		}
		else if (const UNiagaraStackRendererItem* RendererItem = Cast<UNiagaraStackRendererItem>(Entry))
		{
			ObjectsCoveredBySpecificEntries.Add(RendererItem->GetRendererProperties());
		}
	}

	for (UNiagaraStackEntry* Entry : GetAllStackEntries(SystemViewModel))
	{
		if (UNiagaraStackModuleItem* ModuleItem = Cast<UNiagaraStackModuleItem>(Entry))
		{
			UNiagaraStackFunctionInput* ReadingInput = FindReadingInput(*ModuleItem, Parameter);
			const bool bWrites = ModuleWritesParameter(*ModuleItem, Parameter);
			UNiagaraStackFunctionInput* AssignmentInput = bWrites ? FindAssignmentInput(*ModuleItem, Parameter) : nullptr;
			AddUsage(Entry, AssignmentInput != nullptr ? AssignmentInput : ReadingInput, ReadingInput != nullptr, bWrites);
		}
		else if (UNiagaraStackStatelessModuleItem* StatelessItem = Cast<UNiagaraStackStatelessModuleItem>(Entry))
		{
			if (UNiagaraStatelessModule* StatelessModule = StatelessItem->GetStatelessModule())
			{
				const bool bReads = ObjectBindsParameter(StatelessModule, Parameter);
				AddUsage(Entry, bReads ? FindBindingRow(*Entry, StatelessModule, Parameter) : nullptr, bReads, StatelessModuleWritesParameter(*StatelessModule, Parameter));
			}
		}
		else if (UNiagaraStackRendererItem* RendererItem = Cast<UNiagaraStackRendererItem>(Entry))
		{
			UNiagaraRendererProperties* Renderer = RendererItem->GetRendererProperties();
			bool bReads = ObjectBindsParameter(Renderer, Parameter);
			if (bReads == false && Renderer != nullptr)
			{
				bReads = Renderer->GetBoundAttributes().ContainsByPredicate(
					[&Parameter](const FNiagaraVariable& Bound) { return MatchesParameter(Bound, Parameter); });
			}

			AddUsage(Entry, bReads ? FindBindingRow(*Entry, Renderer, Parameter) : nullptr, bReads, false);
		}
		else if (UNiagaraStackObject* StackObject = Cast<UNiagaraStackObject>(Entry))
		{
			UObject* DisplayedObject = StackObject->GetDisplayedObject();
			if (ObjectsCoveredBySpecificEntries.Contains(DisplayedObject) == false)
			{
				const bool bReads = ObjectBindsParameter(DisplayedObject, Parameter);
				AddUsage(Entry, bReads ? FindBindingRow(*Entry, DisplayedObject, Parameter) : nullptr, bReads, false);
			}
		}
	}

	return Usages;
}

void FNiagaraParameterNavigation::SelectUsage(TSharedRef<FNiagaraSystemViewModel> SystemViewModel, const FNiagaraParameterUsageLocation& Usage)
{
	using namespace NiagaraParameterNavigationPrivate;

	// Weak, because the stack destroys and recreates entries on refresh and a menu can outlive that.
	UNiagaraStackEntry* Entry = Usage.Entry.Get();
	if (Entry == nullptr)
	{
		ShowNotification(LOCTEXT("UsageUnavailable", "That usage is no longer in the stack."));
		return;
	}

	UNiagaraSystemSelectionViewModel* SelectionViewModel = SystemViewModel->GetSelectionViewModel();
	SelectionViewModel->UpdateSelectedEntries({ Entry }, {}, true);

	// The selection stack shows the selected entry itself, so its rows can be selected directly.
	if (UNiagaraStackEntry* Row = Usage.Row.Get())
	{
		FNiagaraStackEntrySelectionConfig Config;
		Config.bScrollToAndExpand = true;
		Config.bSelectRow = true;
		Config.bPulse = true;
		SelectionViewModel->GetSelectionStackViewModel()->SelectStackEntry(Row, Config);
	}
}

void FNiagaraParameterNavigation::BuildUsageMenu(FMenuBuilder& MenuBuilder, TSharedRef<FNiagaraSystemViewModel> SystemViewModel, const FNiagaraVariableBase& Parameter)
{
	const TArray<FNiagaraParameterUsageLocation> Usages = GatherUsages(*SystemViewModel, Parameter);
	if (Usages.IsEmpty())
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("NoUsages", "No usages found"),
			FText::GetEmpty(),
			FSlateIcon(),
			FUIAction(FExecuteAction(), FCanExecuteAction::CreateLambda([]() { return false; })));
		return;
	}

	for (const FNiagaraParameterUsageLocation& Usage : Usages)
	{
		MenuBuilder.AddMenuEntry(
			Usage.GetDisplayText(),
			LOCTEXT("SelectUsageToolTip", "Select this location in the stack."),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda([SystemViewModel, Usage]() { SelectUsage(SystemViewModel, Usage); })));
	}
}

TArray<FNiagaraVariableBase> FNiagaraParameterNavigation::GetParametersForSelection(TConstArrayView<UNiagaraStackEntry*> SelectedEntries)
{
	using namespace NiagaraParameterNavigationPrivate;

	TArray<FNiagaraVariableBase> Parameters;
	if (SelectedEntries.Num() != 1 || SelectedEntries[0] == nullptr)
	{
		return Parameters;
	}

	UNiagaraStackEntry& Entry = *SelectedEntries[0];

	if (const UNiagaraStackFunctionInput* Input = Cast<UNiagaraStackFunctionInput>(&Entry))
	{
		if (Input->GetValueMode() == UNiagaraStackFunctionInput::EValueMode::Linked && Input->GetLinkedParameterValue().GetName().IsNone() == false)
		{
			Parameters.Add(Input->GetLinkedParameterValue());
		}

		return Parameters;
	}

	// A row inside a lightweight emitter module is a property row, so the binding lives on the
	// module the row is outered to rather than on the row itself.
	UObject* BindingHost = FindBindingHost(Entry);
	if (BindingHost != nullptr)
	{
		const void* RowAddress = GetPropertyRowAddress(Entry);

		TArray<FNiagaraVariableBase> RowParameters;
		FNiagaraParameterReferenceWalk::ForEachReference(
			BindingHost,
			[&Parameters, &RowParameters, RowAddress](const FNiagaraParameterReference& Reference)
			{
				if (Reference.Parameter.GetName().IsNone())
				{
					return;
				}

				Parameters.AddUnique(Reference.Parameter);
				if (RowAddress != nullptr && Reference.Binding == RowAddress)
				{
					RowParameters.AddUnique(Reference.Parameter);
				}
			}
		);

		// Narrowed to the selected row when it is itself a binding.
		if (RowParameters.IsEmpty() == false)
		{
			return RowParameters;
		}
	}

	TArray<UNiagaraStackFunctionInput*> Inputs;
	Entry.GetUnfilteredChildrenOfType(Inputs, true);
	for (const UNiagaraStackFunctionInput* ChildInput : Inputs)
	{
		if (ChildInput != nullptr && ChildInput->GetValueMode() == UNiagaraStackFunctionInput::EValueMode::Linked && ChildInput->GetLinkedParameterValue().GetName().IsNone() == false)
		{
			Parameters.AddUnique(ChildInput->GetLinkedParameterValue());
		}
	}

	return Parameters;
}

void FNiagaraParameterNavigation::BuildSelectionJumpMenu(FMenuBuilder& MenuBuilder, TConstArrayView<UNiagaraStackEntry*> SelectedEntries)
{
	using namespace NiagaraParameterNavigationPrivate;

	const TArray<FNiagaraVariableBase> Parameters = GetParametersForSelection(SelectedEntries);
	if (Parameters.IsEmpty())
	{
		return;
	}

	TSharedRef<FNiagaraSystemViewModel> SystemViewModel = SelectedEntries[0]->GetSystemViewModel();
	if (Parameters.Num() == 1)
	{
		const FNiagaraVariableBase& Parameter = Parameters[0];
		MenuBuilder.AddSubMenu(
			FText::Format(LOCTEXT("JumpToParameter", "Jump to {0}"), FText::FromName(Parameter.GetName())),
			LOCTEXT("JumpToParameterToolTip", "Select a place in the stack that reads or writes this parameter."),
			FNewMenuDelegate::CreateLambda(
				[SystemViewModel, Parameter](FMenuBuilder& SubMenuBuilder)
				{
					BuildUsageMenu(SubMenuBuilder, SystemViewModel, Parameter);
				}
			)
		);
		return;
	}

	MenuBuilder.AddSubMenu(
		LOCTEXT("JumpToParameters", "Jump To"),
		LOCTEXT("JumpToParametersToolTip", "Select a place in the stack that reads or writes one of the parameters this row uses."),
		FNewMenuDelegate::CreateLambda(
			[SystemViewModel, Parameters](FMenuBuilder& SubMenuBuilder)
			{
				AddParameterSubMenus(SubMenuBuilder, SystemViewModel, Parameters);
			}
		)
	);
}

bool FNiagaraParameterNavigation::CanJumpToUsage(TConstArrayView<UNiagaraStackEntry*> SelectedEntries)
{
	return GetParametersForSelection(SelectedEntries).IsEmpty() == false;
}

void FNiagaraParameterNavigation::JumpToFirstWrite(TConstArrayView<UNiagaraStackEntry*> SelectedEntries)
{
	using namespace NiagaraParameterNavigationPrivate;

	const TArray<FNiagaraVariableBase> Parameters = GetParametersForSelection(SelectedEntries);
	if (Parameters.IsEmpty())
	{
		ShowNotification(LOCTEXT("SelectRowForWrite", "Select a row that reads a parameter."));
		return;
	}

	TSharedRef<FNiagaraSystemViewModel> SystemViewModel = SelectedEntries[0]->GetSystemViewModel();
	for (const FNiagaraVariableBase& Parameter : Parameters)
	{
		for (const FNiagaraParameterUsageLocation& Usage : GatherUsages(*SystemViewModel, Parameter))
		{
			if (Usage.bWrite)
			{
				SelectUsage(SystemViewModel, Usage);
				return;
			}
		}
	}

	ShowNotification(FText::Format(LOCTEXT("NoWriteToJumpTo", "Nothing writes {0}."), FText::FromName(Parameters[0].GetName())));
}

void FNiagaraParameterNavigation::JumpToUsage(TConstArrayView<UNiagaraStackEntry*> SelectedEntries)
{
	using namespace NiagaraParameterNavigationPrivate;

	const TArray<FNiagaraVariableBase> Parameters = GetParametersForSelection(SelectedEntries);
	if (Parameters.IsEmpty())
	{
		ShowNotification(LOCTEXT("SelectLinkedInput", "Select a row that reads a parameter."));
		return;
	}

	TSharedRef<FNiagaraSystemViewModel> SystemViewModel = SelectedEntries[0]->GetSystemViewModel();

	FMenuBuilder MenuBuilder(true, nullptr);
	if (Parameters.Num() == 1)
	{
		MenuBuilder.BeginSection("Usages", FText::Format(LOCTEXT("UsagesOf", "Usages of {0}"), FText::FromName(Parameters[0].GetName())));
		BuildUsageMenu(MenuBuilder, SystemViewModel, Parameters[0]);
		MenuBuilder.EndSection();
	}
	else
	{
		MenuBuilder.BeginSection("Usages", LOCTEXT("JumpToSection", "Jump To"));
		AddParameterSubMenus(MenuBuilder, SystemViewModel, Parameters);
		MenuBuilder.EndSection();
	}

	// Parented to the focused stack widget so the menu dismisses with it.
	const TSharedPtr<SWidget> FocusedWidget = FSlateApplication::Get().GetUserFocusedWidget(0);
	if (FocusedWidget.IsValid() == false)
	{
		return;
	}

	FSlateApplication::Get().PushMenu(
		FocusedWidget.ToSharedRef(),
		FWidgetPath(),
		MenuBuilder.MakeWidget(),
		FSlateApplication::Get().GetCursorPos(),
		FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
}

#undef LOCTEXT_NAMESPACE
