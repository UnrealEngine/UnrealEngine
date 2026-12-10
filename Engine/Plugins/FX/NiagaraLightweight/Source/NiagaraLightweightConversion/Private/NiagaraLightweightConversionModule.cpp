// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraLightweightConversionModule.h"
#include "NiagaraLightweightConverter.h"

#include "NiagaraEditorModule.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraOverviewNode.h"
#include "NiagaraSystem.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/NiagaraSystemSelectionViewModel.h"

#include "EdGraph/EdGraphNode.h"
#include "Modules/ModuleManager.h"
#include "ScopedTransaction.h"
#include "ToolMenus.h"

IMPLEMENT_MODULE(FNiagaraLightweightConversionModule, NiagaraLightweightConversion);
DEFINE_LOG_CATEGORY(LogNiagaraLightweightConversion);

#define LOCTEXT_NAMESPACE "NiagaraLightweightConversion"

namespace NiagaraLightweightConversionMenu
{
	static const FName MenuOwner = TEXT("NiagaraLightweightConversion");

	static bool IsSelectionOfMode(FNiagaraSystemViewModel& SystemViewModel, const FGuid& ClickedEmitterId, ENiagaraEmitterMode Mode)
	{
		const UNiagaraSystemSelectionViewModel* Selection = SystemViewModel.GetSelectionViewModel();
		if (Selection == nullptr || !Selection->GetSelectedEmitterHandleIds().Contains(ClickedEmitterId))
		{
			return false;
		}

		for (const FNiagaraEmitterHandle& Handle : SystemViewModel.GetSystem().GetEmitterHandles())
		{
			if (Handle.GetEmitterMode() != Mode && Selection->GetSelectedEmitterHandleIds().Contains(Handle.GetId()))
			{
				return false;
			}
		}
		return true;
	}

	static void ConvertSelection(const TWeakPtr<FNiagaraSystemViewModel>& WeakSystemViewModel, const FText& TransactionText, void (*Convert)(FNiagaraSystemViewModel&, FGuid))
	{
		TSharedPtr<FNiagaraSystemViewModel> SystemViewModel = WeakSystemViewModel.Pin();
		if (!SystemViewModel.IsValid() || SystemViewModel->GetSelectionViewModel() == nullptr)
		{
			return;
		}

		// Copied as adding the converted emitters changes the selection
		const TArray<FGuid> SelectedIds = SystemViewModel->GetSelectionViewModel()->GetSelectedEmitterHandleIds();
		const FScopedTransaction Transaction(TransactionText);
		for (const FGuid& EmitterHandleId : SelectedIds)
		{
			Convert(*SystemViewModel, EmitterHandleId);
		}
	}

	static void BuildSection(UToolMenu* Menu)
	{
		UGraphNodeContextMenuContext* Context = Menu->FindContext<UGraphNodeContextMenuContext>();
		const UNiagaraOverviewNode* OverviewNode = Context ? Cast<UNiagaraOverviewNode>(Context->Node) : nullptr;
		if (OverviewNode == nullptr)
		{
			return;
		}

		UNiagaraSystem* OwningSystem = OverviewNode->GetOwningSystem();
		if (OwningSystem == nullptr)
		{
			return;
		}

		FNiagaraEditorModule& EditorModule = FModuleManager::GetModuleChecked<FNiagaraEditorModule>("NiagaraEditor");
		TSharedPtr<FNiagaraSystemViewModel> SystemViewModel = EditorModule.GetExistingViewModelForSystem(OwningSystem);
		if (!SystemViewModel.IsValid() || SystemViewModel->GetSelectionViewModel() == nullptr)
		{
			return;
		}

		const FGuid EmitterHandleGuid = OverviewNode->GetEmitterHandleGuid();
		const TWeakPtr<FNiagaraSystemViewModel> WeakSystemViewModel = SystemViewModel;

		FToolMenuSection& Section = Menu->FindOrAddSection("Emitter Actions", LOCTEXT("EmitterActions", "Emitter Actions"));
		Section.AddMenuEntry(
			"ConvertToLightweight",
			LOCTEXT("ConvertToLightweight", "Convert to Lightweight"),
			LOCTEXT("ConvertToLightweightTooltip", "Create a lightweight (stateless) copy of each selected emitter beside the original. All selected emitters must be standard emitters."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([WeakSystemViewModel]()
				{
					ConvertSelection(WeakSystemViewModel, LOCTEXT("ConvertSelectionToLightweight", "Convert Emitters to Lightweight"), &FNiagaraLightweightConverter::ConvertToLightweight);
				}),
				FCanExecuteAction::CreateLambda([WeakSystemViewModel, EmitterHandleGuid]()
				{
					TSharedPtr<FNiagaraSystemViewModel> PinnedViewModel = WeakSystemViewModel.Pin();
					return PinnedViewModel.IsValid() && IsSelectionOfMode(*PinnedViewModel, EmitterHandleGuid, ENiagaraEmitterMode::Standard);
				})
			));

		Section.AddMenuEntry(
			TEXT("ConvertToStandard"),
			LOCTEXT("ConvertToStandard", "Convert to Standard"),
			LOCTEXT("ConvertToStandardTooltip", "Create a standard emitter copy of each selected emitter using existing Niagara modules. All selected emitters must be lightweight emitters. Unsupported settings are reported; the originals are preserved."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([WeakSystemViewModel]()
				{
					ConvertSelection(WeakSystemViewModel, LOCTEXT("ConvertSelectionToStandard", "Convert Lightweight Emitters to Standard"), &FNiagaraLightweightConverter::ConvertToStandard);
				}),
				FCanExecuteAction::CreateLambda([WeakSystemViewModel, EmitterHandleGuid]()
				{
					TSharedPtr<FNiagaraSystemViewModel> PinnedViewModel = WeakSystemViewModel.Pin();
					return PinnedViewModel.IsValid() && PinnedViewModel->GetEditMode() == ENiagaraSystemViewModelEditMode::SystemAsset
						&& IsSelectionOfMode(*PinnedViewModel, EmitterHandleGuid, ENiagaraEmitterMode::Stateless);
				})
			));
	}
}

void FNiagaraLightweightConversionModule::RegisterMenus()
{
	FToolMenuOwnerScoped OwnerScoped(NiagaraLightweightConversionMenu::MenuOwner);
	if (UToolMenu* NodeMenu = UToolMenus::Get()->ExtendMenu("GraphEditor.GraphNodeContextMenu.NiagaraOverviewNode"))
	{
		NodeMenu->AddDynamicSection("NiagaraLightweightConversion", FNewToolMenuDelegate::CreateStatic(&NiagaraLightweightConversionMenu::BuildSection));
	}
}

void FNiagaraLightweightConversionModule::StartupModule()
{
	UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FNiagaraLightweightConversionModule::RegisterMenus));
}

void FNiagaraLightweightConversionModule::ShutdownModule()
{
	UToolMenus::UnRegisterStartupCallback(this);
	UToolMenus::UnregisterOwner(NiagaraLightweightConversionMenu::MenuOwner);
}

#undef LOCTEXT_NAMESPACE
