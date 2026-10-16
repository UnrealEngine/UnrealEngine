// Copyright Epic Games, Inc. All Rights Reserved.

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
#include "ToolMenus.h"

IMPLEMENT_MODULE(FNiagaraLightweightConversionModule, NiagaraLightweightConversion);
DEFINE_LOG_CATEGORY(LogNiagaraLightweightConversion);

#define LOCTEXT_NAMESPACE "NiagaraLightweightConversion"

namespace NiagaraLightweightConversionMenu
{
	static const FName MenuOwner = TEXT("NiagaraLightweightConversion");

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
		const bool bSingleSelection = SystemViewModel->GetSelectionViewModel()->GetSelectedEmitterHandleIds().Num() == 1;

		bool bIsStandardEmitter = false;
		for (const FNiagaraEmitterHandle& Handle : OwningSystem->GetEmitterHandles())
		{
			if (Handle.GetId() == EmitterHandleGuid)
			{
				bIsStandardEmitter = Handle.GetEmitterMode() == ENiagaraEmitterMode::Standard;
				break;
			}
		}

		FToolMenuSection& Section = Menu->FindOrAddSection("Emitter Actions", LOCTEXT("EmitterActions", "Emitter Actions"));
		Section.AddMenuEntry(
			"ConvertToLightweight",
			LOCTEXT("ConvertToLightweight", "Convert to Lightweight"),
			LOCTEXT("ConvertToLightweightTooltip", "Create a lightweight (stateless) copy of this emitter beside the original."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([SystemViewModel, EmitterHandleGuid]()
				{
					FNiagaraLightweightConverter::ConvertToLightweight(*SystemViewModel, EmitterHandleGuid);
				}),
				FCanExecuteAction::CreateLambda([bSingleSelection, bIsStandardEmitter]()
				{
					return bSingleSelection && bIsStandardEmitter;
				})
			));

		const TWeakPtr<FNiagaraSystemViewModel> WeakSystemViewModel = SystemViewModel;
		Section.AddMenuEntry(
			TEXT("ConvertToStandard"),
			LOCTEXT("ConvertToStandard", "Convert to Standard"),
			LOCTEXT("ConvertToStandardTooltip", "Create a standard emitter copy using existing Niagara modules. Unsupported settings are reported; the original is preserved."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([WeakSystemViewModel, EmitterHandleGuid]()
				{
					if (TSharedPtr<FNiagaraSystemViewModel> PinnedViewModel = WeakSystemViewModel.Pin())
					{
						FNiagaraLightweightConverter::ConvertToStandard(*PinnedViewModel, EmitterHandleGuid);
					}
				}),
				FCanExecuteAction::CreateLambda([WeakSystemViewModel, EmitterHandleGuid]()
				{
					TSharedPtr<FNiagaraSystemViewModel> PinnedViewModel = WeakSystemViewModel.Pin();
					if (!PinnedViewModel.IsValid() || PinnedViewModel->GetEditMode() != ENiagaraSystemViewModelEditMode::SystemAsset
						|| PinnedViewModel->GetSelectionViewModel() == nullptr)
					{
						return false;
					}

					const UNiagaraSystemSelectionViewModel* Selection = PinnedViewModel->GetSelectionViewModel();
					const TArray<FGuid>& SelectedIds = Selection->GetSelectedEmitterHandleIds();
					if (Selection->GetSystemIsSelected() || SelectedIds.Num() != 1 || SelectedIds[0] != EmitterHandleGuid)
					{
						return false;
					}

					for (const FNiagaraEmitterHandle& EmitterHandle : PinnedViewModel->GetSystem().GetEmitterHandles())
					{
						if (EmitterHandle.GetId() == EmitterHandleGuid)
						{
							return EmitterHandle.GetEmitterMode() == ENiagaraEmitterMode::Stateless && EmitterHandle.GetStatelessEmitter() != nullptr;
						}
					}
					return false;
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
