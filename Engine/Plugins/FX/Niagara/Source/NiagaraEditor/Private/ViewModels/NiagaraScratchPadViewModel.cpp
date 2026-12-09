// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ViewModels/NiagaraScratchPadViewModel.h"

#include "AssetOperations/NiagaraScratchPadAssetOperations.h"

#include "NiagaraTrace.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/UObjectIterator.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/NiagaraSystemSelectionViewModel.h"
#include "ViewModels/NiagaraScratchPadScriptViewModel.h"
#include "ViewModels/NiagaraScriptGraphViewModel.h"
#include "ViewModels/NiagaraParameterPanelViewModel.h"
#include "ViewModels/NiagaraSystemEditorDocumentsViewModel.h"
#include "ViewModels/Stack/NiagaraStackModuleItem.h"
#include "ViewModels/Stack/NiagaraStackFunctionInput.h"
#include "ViewModels/Stack/NiagaraStackViewModel.h"
#include "Toolkits/SystemToolkitModes/NiagaraSystemToolkitModeBase.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraScratchPadContainer.h"
#include "NiagaraSystem.h"
#include "NiagaraScriptSource.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraObjectSelection.h"
#include "NiagaraEditorSettings.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraEditorModule.h"
#include "NiagaraClipboard.h"
#include "Toolkits/NiagaraSystemToolkit.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraScriptFactoryNew.h"

#include "ScopedTransaction.h"
#include "Editor.h"
#include "Misc/ITransaction.h"
#include "Misc/TransactionObjectEvent.h"
#include "Modules/ModuleManager.h"
#include "AssetToolsModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Misc/PackageName.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Misc/MessageDialog.h"
#include "GenericPlatform/GenericPlatformMisc.h"
#include "HAL/PlatformApplicationMisc.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraScratchPadViewModel)

#define LOCTEXT_NAMESPACE "NiagaraScratchPadViewModel"

namespace UE::Niagara::ScratchPadViewModelPrivate
{
	/** One list of scratch pads of the asset being edited. */
	struct FScriptList
	{
		/** The outer of the list's scripts. */
		UObject* Outer = nullptr;
		TArray<TObjectPtr<UNiagaraScript>>* Scripts = nullptr;
		/** The emitter whose stacks alone can call these; null for the system's scratch pads, or those of the emitter asset being edited, which every stack can. */
		UNiagaraEmitter* Emitter = nullptr;
		/** That emitter's handle in the system, valid while the lists are in use; null where Emitter is. A pointer, as these lists are rebuilt for UI text and a handle copy carries its delegate. */
		const FNiagaraEmitterHandle* EmitterHandle = nullptr;
		/** The emitter's copies of its parent's scratch pads, which are read only. */
		bool bInherited = false;
		FVersionedNiagaraEmitter Parent;
	};

	using FScriptLists = TArray<FScriptList, TInlineAllocator<8>>;

	void AddInheritedList(FVersionedNiagaraEmitterData* EmitterData, UNiagaraEmitter* Emitter, const FNiagaraEmitterHandle* EmitterHandle, FScriptLists& OutLists)
	{
		if (EmitterData != nullptr && EmitterData->GetParent().Emitter != nullptr && EmitterData->ParentScratchPads != nullptr && EmitterData->ParentScratchPads->Scripts.Num() > 0)
		{
			OutLists.Add({ EmitterData->ParentScratchPads, &EmitterData->ParentScratchPads->Scripts, Emitter, EmitterHandle, true, EmitterData->GetParent() });
		}
	}

	/** The lists the view model shows. New scratch pads go to the first unless an emitter is asked for, and an emitter's own list comes before one a former parent left it. */
	void GetScriptLists(FNiagaraSystemViewModel& SystemViewModel, FScriptLists& OutLists)
	{
		UNiagaraSystem& System = SystemViewModel.GetSystem();
		if (SystemViewModel.GetEditMode() != ENiagaraSystemViewModelEditMode::SystemAsset)
		{
			FVersionedNiagaraEmitterData* EmitterData = System.GetEmitterHandles().Num() == 1 ? System.GetEmitterHandles()[0].GetEmitterData() : nullptr;
			if (EmitterData != nullptr && EmitterData->ScratchPads != nullptr)
			{
				OutLists.Add({ EmitterData->ScratchPads, &EmitterData->ScratchPads->Scripts, nullptr, nullptr });
			}
			AddInheritedList(EmitterData, nullptr, nullptr, OutLists);
			return;
		}
		OutLists.Add({ &System, &System.ScratchPadScripts, nullptr, nullptr });
		for (const FNiagaraEmitterHandle& Handle : System.GetEmitterHandles())
		{
			FVersionedNiagaraEmitterData* EmitterData = Handle.GetEmitterMode() == ENiagaraEmitterMode::Standard ? Handle.GetEmitterData() : nullptr;
			if (EmitterData == nullptr)
			{
				continue;
			}
			if (EmitterData->ScratchPads != nullptr)
			{
				OutLists.Add({ EmitterData->ScratchPads, &EmitterData->ScratchPads->Scripts, Handle.GetInstance().Emitter, &Handle });
			}
			if (EmitterData->GetParent().Emitter == nullptr && EmitterData->ParentScratchPads != nullptr)
			{
				OutLists.Add({ EmitterData->ParentScratchPads, &EmitterData->ParentScratchPads->Scripts, Handle.GetInstance().Emitter, &Handle });
			}
			AddInheritedList(EmitterData, Handle.GetInstance().Emitter, &Handle, OutLists);
		}
	}

	const FScriptList* FindListForScript(const FScriptLists& Lists, const UNiagaraScript* Script)
	{
		return Script != nullptr ? Lists.FindByPredicate([Script](const FScriptList& List) { return List.Scripts->Contains(Script); }) : nullptr;
	}

	const FScriptList* FindListForNewScript(const FScriptLists& Lists, const UNiagaraEmitter* Emitter)
	{
		return Lists.FindByPredicate([Emitter](const FScriptList& List) { return List.bInherited == false && (Emitter == nullptr || List.Emitter == Emitter); });
	}
} // namespace UE::Niagara::ScratchPadViewModelPrivate

void UNiagaraScratchPadViewModel::Initialize(TSharedRef<FNiagaraSystemViewModel> InSystemViewModel)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_ON_CHANNEL(UNiagaraScratchPadViewModel::Initialize, NiagaraChannel);

	SystemViewModelWeak = InSystemViewModel;
	ObjectSelection = MakeShared<FNiagaraObjectSelection>();
	RefreshScriptViewModels();
	if (ScriptViewModels.Num() > 0)
	{
		SetActiveScriptViewModel(ScriptViewModels[0]);
	}
	AvailableUsages = { ENiagaraScriptUsage::DynamicInput, ENiagaraScriptUsage::Module };
	FCoreUObjectDelegates::OnObjectTransacted.AddUObject(this, &UNiagaraScratchPadViewModel::ObjectTransacted);
	FEditorDelegates::PostUndoRedo.AddUObject(this, &UNiagaraScratchPadViewModel::ResetUndoneScriptViewModels);
	UE::Niagara::AssetOperations::OnScratchPadListChanged().AddUObject(this, &UNiagaraScratchPadViewModel::ScratchPadListChanged);
	UE::Niagara::AssetOperations::OnScratchPadChanged().AddUObject(this, &UNiagaraScratchPadViewModel::ScratchPadChanged);
}

void UNiagaraScratchPadViewModel::Finalize()
{
	TRACE_CPUPROFILER_EVENT_SCOPE_ON_CHANNEL(UNiagaraScratchPadViewModel::Finalize, NiagaraChannel);

	FCoreUObjectDelegates::OnObjectTransacted.RemoveAll(this);
	FEditorDelegates::PostUndoRedo.RemoveAll(this);
	UE::Niagara::AssetOperations::OnScratchPadListChanged().RemoveAll(this);
	UE::Niagara::AssetOperations::OnScratchPadChanged().RemoveAll(this);
	UndoneScripts.Empty();
	for (TSharedRef<FNiagaraScratchPadScriptViewModel> ScriptViewModel : ScriptViewModels)
	{
		TearDownScriptViewModel(ScriptViewModel);
	}
	ScriptViewModels.Empty();
	PinnedScriptViewModels.Empty();
	EditScriptViewModels.Empty();
	ActiveScriptViewModel.Reset();
}

void UpdateChangeId(TSharedRef<FNiagaraSystemViewModel> SystemViewModel)
{
	if (SystemViewModel->GetEditMode() == ENiagaraSystemViewModelEditMode::EmitterAsset)
	{
		if (SystemViewModel->GetSystem().GetEmitterHandles().Num() == 1)
		{
			UNiagaraEmitter* TargetEmitter = SystemViewModel->GetSystem().GetEmitterHandles()[0].GetInstance().Emitter;
			TargetEmitter->NotifyScratchPadScriptsChanged();
		}
	}
}

void UNiagaraScratchPadViewModel::RefreshScriptViewModels()
{
	TRACE_CPUPROFILER_EVENT_SCOPE_ON_CHANNEL(UNiagaraScratchPadViewModel::RefreshScriptViewModels, NiagaraChannel);

	TArray<TSharedRef<FNiagaraScratchPadScriptViewModel>> OldScriptViewModelsRemaining = ScriptViewModels;
	ScriptViewModels.Empty();
	bHasUnappliedChangesCache.Reset();
	const TArray<TWeakPtr<FNiagaraScratchPadScriptViewModel>> OldWeakInheritedScriptViewModels = MoveTemp(WeakInheritedScriptViewModels);
	WeakInheritedScriptViewModels.Reset();
	auto WasInherited = [&OldWeakInheritedScriptViewModels](const TSharedRef<FNiagaraScratchPadScriptViewModel>& ScriptViewModel)
	{
		return OldWeakInheritedScriptViewModels.ContainsByPredicate([&ScriptViewModel](const TWeakPtr<FNiagaraScratchPadScriptViewModel>& WeakScriptViewModel) { return WeakScriptViewModel.HasSameObject(&ScriptViewModel.Get()); });
	};

	bool bViewModelsChanged = false;

	using namespace UE::Niagara::ScratchPadViewModelPrivate;
	FScriptLists ScriptLists;
	GetScriptLists(*GetSystemViewModel(), ScriptLists);
	const bool bIsSystemAsset = GetSystemViewModel()->GetEditMode() == ENiagaraSystemViewModelEditMode::SystemAsset;

	TSharedPtr<FNiagaraScratchPadScriptViewModel> ForceSetActiveDocumentAtEnd;

	if (ScriptLists.Num() > 0)
	{
		TSharedPtr<FNiagaraScratchPadScriptViewModel> ActiveScratchViewModel = GetSystemViewModel()->GetDocumentViewModel()->GetActiveScratchPadViewModelIfSet();
		for (const FScriptList& ScriptList : ScriptLists)
		{
			for (UNiagaraScript* ScratchPadScript : *ScriptList.Scripts)
			{
				if (ScratchPadScript == nullptr)
				{
					continue;
				}
				TSharedPtr<FNiagaraScratchPadScriptViewModel> ScriptViewModel;

				// A system's scripts are only replaced by a merge, which only an emitter with a parent has, so their view models are reused. An inherited script is never edited, so its view model has nothing a merge could wipe.
				TSharedRef<FNiagaraScratchPadScriptViewModel>* ReusableScriptViewModel = bIsSystemAsset || ScriptList.bInherited
					? OldScriptViewModelsRemaining.FindByPredicate([ScratchPadScript](TSharedRef<FNiagaraScratchPadScriptViewModel> ScriptViewModel) { return ScriptViewModel->GetOriginalScript() == ScratchPadScript; })
					: nullptr;
				if (ReusableScriptViewModel != nullptr)
				{
					ScriptViewModel = *ReusableScriptViewModel;
					OldScriptViewModelsRemaining.Remove(ScriptViewModel.ToSharedRef());
					ScriptViewModels.Add(ScriptViewModel.ToSharedRef());
					if (ScriptList.bInherited)
					{
						WeakInheritedScriptViewModels.Add(ScriptViewModel);
					}
					continue;
				}

				// Emitter scripts may already be opened for edit but not yet applied so mergers can refresh and would wipe out the base scripts. These need to be kept up to date.
				// Because the merge could wipe out view models, we can't just reuse the old ones, but we can steal their graphs.
				// We need to match by name as indices are not stable.
				TSharedRef<FNiagaraScratchPadScriptViewModel>* OldScriptViewModelRef = nullptr;
				if (ScriptList.bInherited)
				{
					// Nothing unapplied to hand over.
				}
				else if (bIsSystemAsset == false)
				{
					OldScriptViewModelRef = OldScriptViewModelsRemaining.FindByPredicate(
						[ScratchPadScript, &WasInherited](TSharedRef<FNiagaraScratchPadScriptViewModel> ScriptViewModel) { return ScriptViewModel->GetOriginalScript()->GetFName() == ScratchPadScript->GetFName() && WasInherited(ScriptViewModel) == false; });
				}
				else if (ScriptList.Emitter != nullptr)
				{
					// Only a view model whose script the merge dropped stands for this one; one still listed is reused for its own script.
					OldScriptViewModelRef = OldScriptViewModelsRemaining.FindByPredicate(
						[ScratchPadScript, &ScriptList, &ScriptLists, &WasInherited](TSharedRef<FNiagaraScratchPadScriptViewModel> ScriptViewModel)
						{
							const UNiagaraScript* OldScript = ScriptViewModel->GetOriginalScript();
							return OldScript != nullptr && OldScript->GetFName() == ScratchPadScript->GetFName() && OldScript->GetTypedOuter<UNiagaraEmitter>() == ScriptList.Emitter
								&& FindListForScript(ScriptLists, OldScript) == nullptr && WasInherited(ScriptViewModel) == false;
						});
				}

				if (OldScriptViewModelRef != nullptr)
				{
					TSharedPtr<FNiagaraScratchPadScriptViewModel> OldScriptViewModel = (*OldScriptViewModelRef);
					// Pass the baton of the script to the new generation. Make sure to clear out references in the previous generation.
					ScriptViewModel = CreateAndSetupScriptviewModel(ScratchPadScript, OldScriptViewModel->GetEditScript().Script);
					// This will copy over apply state and anything else that would otherwise be lost in the handoff
					ScriptViewModel->TransferFromOldWhenDoingApply(OldScriptViewModel);

					// We need to keep track of the active document and reset again after we have the full array built up.
					if (ActiveScratchViewModel == OldScriptViewModel)
					{
						ForceSetActiveDocumentAtEnd = ScriptViewModel;
					}

					// We now need to make sure that all the UI/UX is transferred to the right objects for event handlers/etc.
					GetSystemViewModel()->GetDocumentViewModel()->SwapEditableScripts(OldScriptViewModel, ScriptViewModel);
					// Clear out the old to make sure it isn't touching anything
					OldScriptViewModel->SetScript(FVersionedNiagaraScript());
					OldScriptViewModelsRemaining.Remove(OldScriptViewModel.ToSharedRef());
					OldScriptViewModel.Reset();
				}
				else
				{
					ScriptViewModel = CreateAndSetupScriptviewModel(ScratchPadScript, nullptr);
				}
				bViewModelsChanged = true;
				ScriptViewModels.Add(ScriptViewModel.ToSharedRef());
				if (ScriptList.bInherited)
				{
					WeakInheritedScriptViewModels.Add(ScriptViewModel);
				}
			}
		}
	}

	if (OldScriptViewModelsRemaining.Num() > 0)
	{
		for (TSharedRef<FNiagaraScratchPadScriptViewModel> OldScriptViewModel : OldScriptViewModelsRemaining)
		{
			TearDownScriptViewModel(OldScriptViewModel);
		}
		bViewModelsChanged = true;
	}

	bool bEditViewModelsChanged = false;
	if (ActiveScriptViewModel.IsValid() && ScriptViewModels.Contains(ActiveScriptViewModel.ToSharedRef()) == false)
	{
		bool bRefreshEditScriptViewModels = false;
		ResetActiveScriptViewModelInternal(bRefreshEditScriptViewModels);
		bEditViewModelsChanged = true;
	}

	TArray<TSharedRef<FNiagaraScratchPadScriptViewModel>> OldPinnedScriptViewModels = PinnedScriptViewModels;
	PinnedScriptViewModels.Empty();
	for (TSharedRef<FNiagaraScratchPadScriptViewModel> OldPinnedScriptViewModel : OldPinnedScriptViewModels)
	{
		// Remove pinned view models which are no longer valid, but add them one at a time to maintain the pin order.
		if (ScriptViewModels.Contains(OldPinnedScriptViewModel))
		{
			PinnedScriptViewModels.Add(OldPinnedScriptViewModel);
		}
		else
		{
			bEditViewModelsChanged = true;
		}
	}

	if (bEditViewModelsChanged)
	{
		RefreshEditScriptViewModels();
	}

	{
		for (int32 i = 0; i < ScriptViewModels.Num(); i++)
		{
			TArray<TSharedPtr<FNiagaraScriptViewModel>> ExistingViewModels;
			TNiagaraViewModelManager<UNiagaraScript, FNiagaraScriptViewModel>::GetAllViewModelsForObject(ScriptViewModels[i]->GetEditScript().Script, ExistingViewModels);

			(ensureMsgf(ExistingViewModels.Num() == 1, TEXT("Missing or duplicate script view models detected.  Can not create script details customization.")));
		}
	}
	
	if (bViewModelsChanged)
	{
		OnScriptViewModelsChangedDelegate.Broadcast();
	}

	if (ForceSetActiveDocumentAtEnd.IsValid())
	{
		FocusScratchPadScriptViewModel(ForceSetActiveDocumentAtEnd.ToSharedRef());
	}
}

void UNiagaraScratchPadViewModel::ApplyScratchPadChanges()
{
	for(const TSharedRef<FNiagaraScratchPadScriptViewModel>& ScriptViewModel : ScriptViewModels)
	{
		if(ScriptViewModel->HasUnappliedChanges() && WeakInheritedScriptViewModels.Contains(ScriptViewModel) == false)
		{
			ScriptViewModel->ApplyChanges();
		}
	}
}

const TArray<TSharedRef<FNiagaraScratchPadScriptViewModel>>& UNiagaraScratchPadViewModel::GetScriptViewModels() const
{
	return ScriptViewModels;
}

const TArray<TSharedRef<FNiagaraScratchPadScriptViewModel>>& UNiagaraScratchPadViewModel::GetEditScriptViewModels() const
{
	return EditScriptViewModels;
}

TSharedPtr<FNiagaraScratchPadScriptViewModel> UNiagaraScratchPadViewModel::GetViewModelForScript(UNiagaraScript* InScript)
{
	TSharedRef<FNiagaraScratchPadScriptViewModel>* ViewModelForScript = ScriptViewModels.FindByPredicate([InScript](TSharedRef<FNiagaraScratchPadScriptViewModel>& ScriptViewModel) { return ScriptViewModel->GetOriginalScript() == InScript; });
	if (ViewModelForScript != nullptr && WeakInheritedScriptViewModels.Contains(*ViewModelForScript) == false)
	{
		return *ViewModelForScript;
	}
	return TSharedPtr<FNiagaraScratchPadScriptViewModel>();
}

TSharedPtr<FNiagaraScratchPadScriptViewModel> UNiagaraScratchPadViewModel::GetViewModelForScript(FName InScriptName)
{
	TSharedRef<FNiagaraScratchPadScriptViewModel>* ViewModelForScript = ScriptViewModels.FindByPredicate([this, InScriptName](TSharedRef<FNiagaraScratchPadScriptViewModel>& ScriptViewModel)
	{
		return ScriptViewModel->GetOriginalScript()->GetFName().IsEqual(InScriptName, ENameCase::IgnoreCase, false) && WeakInheritedScriptViewModels.Contains(ScriptViewModel) == false;
	});
	if (ViewModelForScript != nullptr)
	{
		return *ViewModelForScript;
	}
	return TSharedPtr<FNiagaraScratchPadScriptViewModel>();
}



TSharedPtr<FNiagaraScratchPadScriptViewModel> UNiagaraScratchPadViewModel::GetViewModelForEditScript(UNiagaraScript* InEditScript)
{
	TSharedRef<FNiagaraScratchPadScriptViewModel>* ViewModelForEditScript = ScriptViewModels.FindByPredicate([InEditScript](TSharedRef<FNiagaraScratchPadScriptViewModel>& ScriptViewModel) { return ScriptViewModel->GetEditScript().Script == InEditScript; });
	if (ViewModelForEditScript != nullptr)
	{
		return *ViewModelForEditScript;
	}
	return TSharedPtr<FNiagaraScratchPadScriptViewModel>();
}

const TArray<ENiagaraScriptUsage>& UNiagaraScratchPadViewModel::GetAvailableUsages() const
{
	return AvailableUsages;
}

FText UNiagaraScratchPadViewModel::GetDisplayNameForUsage(ENiagaraScriptUsage InUsage) const
{
	switch (InUsage)
	{
	case ENiagaraScriptUsage::DynamicInput:
		return LOCTEXT("DynamicInputDisplayName", "Dynamic Inputs");
	case ENiagaraScriptUsage::Module:
		return LOCTEXT("ModuleDisplayName", "Modules");
	case ENiagaraScriptUsage::Function:
		return LOCTEXT("FunctionDisplayName", "Functions");
	default: 
		return LOCTEXT("InvalidUsageDisplayName", "Invalid");
	}
}

TSharedRef<FNiagaraObjectSelection> UNiagaraScratchPadViewModel::GetObjectSelection()
{
	return ObjectSelection.ToSharedRef();
}

TSharedPtr<FNiagaraScratchPadScriptViewModel> UNiagaraScratchPadViewModel::GetActiveScriptViewModel()
{
	return ActiveScriptViewModel;
}

void UNiagaraScratchPadViewModel::SetActiveScriptViewModel(TSharedRef<FNiagaraScratchPadScriptViewModel> InActiveScriptViewModel )
{
	if (ensureMsgf(ScriptViewModels.Contains(InActiveScriptViewModel), TEXT("Can only set an active view model from this scratch pad view model.")))
	{
		ActiveScriptViewModel = InActiveScriptViewModel;
		if (WeakInheritedScriptViewModels.Contains(InActiveScriptViewModel))
		{
			// Read only, so its edit copy is not offered to the details panel.
			ObjectSelection->ClearSelectedObjects();
		}
		else
		{
			const FVersionedNiagaraScript& EditScript = ActiveScriptViewModel->GetEditScript();
			ObjectSelection->SetSelectedObject(EditScript.Script, &EditScript.Version);
		}
		RefreshEditScriptViewModels();
		OnActiveScriptChangedDelegate.Broadcast();
	}
}

void UNiagaraScratchPadViewModel::FocusScratchPadScriptViewModel(TSharedRef<FNiagaraScratchPadScriptViewModel> InScriptViewModel)
{
	if (ensureMsgf(ScriptViewModels.Contains(InScriptViewModel), TEXT("Can only focus a view model from this scratch pad view model.")))
	{
		SetActiveScriptViewModel(InScriptViewModel);
		if (WeakInheritedScriptViewModels.Contains(InScriptViewModel))
		{
			OpenParentOfInheritedScript(InScriptViewModel->GetOriginalScript());
			return;
		}
		GetSystemViewModel()->GetDocumentViewModel()->OpenChildScript(InScriptViewModel->GetGraphViewModel()->GetGraph());
	}
}

void UNiagaraScratchPadViewModel::ResetActiveScriptViewModel()
{
	bool bRefreshEditScriptViewModels = true;
	ResetActiveScriptViewModelInternal(bRefreshEditScriptViewModels);
}

void UNiagaraScratchPadViewModel::ResetActiveScriptViewModelInternal(bool bRefreshEditScriptViewModels)
{
	if (ActiveScriptViewModel.IsValid())
	{
		ActiveScriptViewModel.Reset();
		ObjectSelection->ClearSelectedObjects();

		if (bRefreshEditScriptViewModels)
		{
			RefreshEditScriptViewModels();
		}

		OnActiveScriptChangedDelegate.Broadcast();
	}
}

void UNiagaraScratchPadViewModel::CopyActiveScript()
{
	if (ActiveScriptViewModel.IsValid())
	{
		UNiagaraClipboardContent* ClipboardContent = UNiagaraClipboardContent::Create();
		ClipboardContent->Scripts.Add(CastChecked<UNiagaraScript>(StaticDuplicateObject(ActiveScriptViewModel->GetOriginalScript(), ClipboardContent)));
		FNiagaraEditorModule::Get().GetClipboard().SetClipboardContent(ClipboardContent);
	}
}

void GetScriptsFromClipboard(TArray<const UNiagaraScript*>& OutScripts, const TArray<ENiagaraScriptUsage>& AvailableUsages)
{
	const UNiagaraClipboardContent* ClipboardContent = FNiagaraEditorModule::Get().GetClipboard().GetClipboardContent();
	if (ClipboardContent != nullptr)
	{
		OutScripts.Append(ClipboardContent->Scripts);
	}
	else
	{
		FString ClipboardString;
		FPlatformApplicationMisc::ClipboardPaste(ClipboardString);
		IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
		if (ClipboardString.IsEmpty() == false && ClipboardString.Len() < NAME_SIZE && AssetRegistry != nullptr)
		{
			TArray<FAssetData> Assets;
			FAssetData AssetFoundByObjectPath = AssetRegistry->GetAssetByObjectPath(FSoftObjectPath(ClipboardString));
			if (AssetFoundByObjectPath.IsValid())
			{
				Assets.Add(AssetFoundByObjectPath);
			}
			else
			{
				AssetRegistry->GetAssetsByPackageName(*ClipboardString, Assets);
			}

			for (const FAssetData& Asset : Assets)
			{
				UNiagaraScript* Script = Cast<UNiagaraScript>(Asset.GetAsset());
				if (Script != nullptr && AvailableUsages.Contains(Script->GetUsage()))
				{
					OutScripts.Add(Script);
				}
			}
		}
	}
}

bool UNiagaraScratchPadViewModel::CanPasteScript() const
{
	TArray<const UNiagaraScript*> ClipboardScripts;
	GetScriptsFromClipboard(ClipboardScripts, AvailableUsages);
	return ClipboardScripts.Num() > 0;
}

void UNiagaraScratchPadViewModel::PasteScript()
{
	TArray<const UNiagaraScript*> ClipboardScripts;
	GetScriptsFromClipboard(ClipboardScripts, AvailableUsages);
	if (ClipboardScripts.Num() > 0)
	{
		FScopedTransaction Transaction(LOCTEXT("PasteScratchPadScriptTransaction", "Paste the scripts from the system clipboard."));
		TSharedPtr<FNiagaraScratchPadScriptViewModel> PastedScriptViewModel;
		for(const UNiagaraScript* ClipboardScript : ClipboardScripts)
		{
			PastedScriptViewModel = CreateNewScriptAsDuplicate(ClipboardScript);
		}
		if (PastedScriptViewModel.IsValid())
		{
			FocusScratchPadScriptViewModel(PastedScriptViewModel.ToSharedRef());
		}
	}
}

void UNiagaraScratchPadViewModel::DeleteActiveScript()
{
	if (ActiveScriptViewModel.IsValid())
	{
		UNiagaraScript* ActiveScript = ActiveScriptViewModel->GetOriginalScript();
		FScopedTransaction DeleteTransaction(LOCTEXT("DeleteScratchPadScriptTransaction", "Delete scratch pad script."));

		using namespace UE::Niagara::ScratchPadViewModelPrivate;
		FScriptLists ScriptLists;
		GetScriptLists(*GetSystemViewModel(), ScriptLists);
		const FScriptList* ScriptList = FindListForScript(ScriptLists, ActiveScript);
		if (ScriptList == nullptr || ScriptList->bInherited)
		{
			return;
		}
		// Its notification closes the script's tabs and lists the scratch pads again.
		UE::Niagara::AssetOperations::RemoveScratchPadAndCallers(GetSystemViewModel()->GetSystem(), *ScriptList->Outer, *ScriptList->Scripts, *ActiveScript, false);

		OnScriptDeletedDelegate.Broadcast();
		UpdateChangeId(GetSystemViewModel());
	}
}

FName GetUniqueScriptName(UObject* Outer, const FString& CandidateName)
{
	return FNiagaraEditorUtilities::GetUniqueObjectName<UNiagaraScript>(Outer, CandidateName);
}

TSharedPtr<FNiagaraScratchPadScriptViewModel> UNiagaraScratchPadViewModel::CreateNewScript(ENiagaraScriptUsage InScriptUsage, ENiagaraScriptUsage InTargetSupportedUsage, FNiagaraTypeDefinition InOutputType, UNiagaraEmitter* InOwningEmitter)
{
	using namespace UE::Niagara::ScratchPadViewModelPrivate;
	FScriptLists ScriptLists;
	GetScriptLists(*GetSystemViewModel(), ScriptLists);
	const FScriptList* ScriptList = FindListForNewScript(ScriptLists, InOwningEmitter);
	if (ScriptList == nullptr)
	{
		return nullptr;
	}
	UObject* ScriptOuter = ScriptList->Outer;
	TArray<TObjectPtr<UNiagaraScript>>* TargetScripts = ScriptList->Scripts;

	// The new scratch pad copies the default dynamic input or module the editor settings name, else a new script of the usage.
	const UNiagaraScript* Template = nullptr;
	FName Name;
	bool bFromDefaultDynamicInput = false;
	switch (InScriptUsage)
	{
	case ENiagaraScriptUsage::DynamicInput:
	{
		UNiagaraScript* DefaultDynamicInput = Cast<UNiagaraScript>(GetDefault<UNiagaraEditorSettings>()->DefaultDynamicInputScript.TryLoad());
		if (DefaultDynamicInput != nullptr &&
			Cast<UNiagaraScriptSource>(DefaultDynamicInput->GetLatestSource()) != nullptr &&
			Cast<UNiagaraScriptSource>(DefaultDynamicInput->GetLatestSource())->NodeGraph != nullptr)
		{
			Template = DefaultDynamicInput;
			Name = GetUniqueScriptName(ScriptOuter, TEXT("ScratchDynamicInput"));
			bFromDefaultDynamicInput = true;
		}
		break;
	}
	case ENiagaraScriptUsage::Module:
	{
		UNiagaraScript* DefaultModule = Cast<UNiagaraScript>(GetDefault<UNiagaraEditorSettings>()->DefaultModuleScript.TryLoad());
		if (DefaultModule != nullptr &&
			Cast<UNiagaraScriptSource>(DefaultModule->GetLatestSource()) != nullptr &&
			Cast<UNiagaraScriptSource>(DefaultModule->GetLatestSource())->NodeGraph != nullptr)
		{
			Template = DefaultModule;
			Name = GetUniqueScriptName(ScriptOuter, TEXT("ScratchModule"));
		}
		break;
	}
	}

	if (Template == nullptr)
	{
		UNiagaraScript* EmptyScript = NewObject<UNiagaraScript>(GetTransientPackage(), NAME_None, RF_Transient);
		EmptyScript->Usage = InScriptUsage;
		UNiagaraScriptFactoryNew::InitializeScript(EmptyScript);
		Template = EmptyScript;
		Name = MakeUniqueObjectName(ScriptOuter, UNiagaraScript::StaticClass());
	}

	UNiagaraScript* NewScript = UE::Niagara::AssetOperations::AddScratchPad(*ScriptOuter, *TargetScripts, *Template, Name, true, false);
	if (bFromDefaultDynamicInput && InOutputType.IsValid())
	{
		TArray<UNiagaraNodeOutput*> OutputNodes;
		CastChecked<UNiagaraScriptSource>(NewScript->GetLatestSource())->NodeGraph->GetNodesOfClass(OutputNodes);
		if (OutputNodes.Num() == 1)
		{
			UNiagaraNodeOutput* DynamicInputOutputNode = OutputNodes[0];

			// Break pin links before changing outputs to prevent old linked inputs from being retained as orphaned.
			DynamicInputOutputNode->BreakAllNodeLinks();

			// Add the new output and then refresh by notifying that the outputs property changed.
			DynamicInputOutputNode->Outputs.Empty();
			DynamicInputOutputNode->Outputs.Add(FNiagaraVariable(InOutputType, "Output"));
			FPropertyChangedEvent OutputsChangedEvent(FindFieldChecked<FProperty>(UNiagaraNodeOutput::StaticClass(), GET_MEMBER_NAME_CHECKED(UNiagaraNodeOutput, Outputs)));
			DynamicInputOutputNode->PostEditChangeProperty(OutputsChangedEvent);
		}
	}
	NewScript->GetLatestScriptData()->ModuleUsageBitmask |= (1 << (int32)InTargetSupportedUsage);
	RefreshScriptViewModels();
	UpdateChangeId(GetSystemViewModel());

	return GetViewModelForScript(NewScript);
}

TSharedPtr<FNiagaraScratchPadScriptViewModel> UNiagaraScratchPadViewModel::CreateNewScriptAsDuplicate(const UNiagaraScript* ScriptToDuplicate, UNiagaraEmitter* InOwningEmitter)
{
	using namespace UE::Niagara::ScratchPadViewModelPrivate;
	FScriptLists ScriptLists;
	GetScriptLists(*GetSystemViewModel(), ScriptLists);
	const FScriptList* ScriptList = FindListForNewScript(ScriptLists, InOwningEmitter);
	if (ScriptList == nullptr)
	{
		return nullptr;
	}
	UObject* ScriptOuter = ScriptList->Outer;
	TArray<TObjectPtr<UNiagaraScript>>* TargetScripts = ScriptList->Scripts;

	UNiagaraScript* NewScript = UE::Niagara::AssetOperations::AddScratchPad(*ScriptOuter, *TargetScripts, *ScriptToDuplicate, GetUniqueScriptName(ScriptOuter, *ScriptToDuplicate->GetFName().ToString()), true, false);
	RefreshScriptViewModels();
	UpdateChangeId(GetSystemViewModel());

	return GetViewModelForScript(NewScript);
}

UNiagaraEmitter* UNiagaraScratchPadViewModel::GetOwningEmitter(const UNiagaraScript* InScript) const
{
	using namespace UE::Niagara::ScratchPadViewModelPrivate;
	TSharedPtr<FNiagaraSystemViewModel> SystemViewModel = SystemViewModelWeak.Pin();
	if (SystemViewModel.IsValid() == false)
	{
		return nullptr;
	}
	FScriptLists ScriptLists;
	GetScriptLists(*SystemViewModel, ScriptLists);
	const FScriptList* ScriptList = FindListForScript(ScriptLists, InScript);
	return ScriptList != nullptr ? ScriptList->Emitter : nullptr;
}

bool UNiagaraScratchPadViewModel::CanStackCallScript(const UNiagaraScript* InScript, const UNiagaraEmitter* InStackEmitter) const
{
	using namespace UE::Niagara::ScratchPadViewModelPrivate;
	TSharedPtr<FNiagaraSystemViewModel> SystemViewModel = SystemViewModelWeak.Pin();
	if (SystemViewModel.IsValid() == false)
	{
		return false;
	}
	FScriptLists ScriptLists;
	GetScriptLists(*SystemViewModel, ScriptLists);
	const FScriptList* ScriptList = FindListForScript(ScriptLists, InScript);
	return ScriptList != nullptr && ScriptList->bInherited == false && (ScriptList->Emitter == nullptr || ScriptList->Emitter == InStackEmitter);
}

void UNiagaraScratchPadViewModel::NotifyOwnerNamesChanged()
{
	OnScriptViewModelsChangedDelegate.Broadcast();
}

bool UNiagaraScratchPadViewModel::CanEmitterOwnScripts(const UNiagaraEmitter* InEmitter) const
{
	return InEmitter != nullptr && GetOwningEmitterChoices().Contains(InEmitter);
}

bool UNiagaraScratchPadViewModel::IsInheritedScript(const UNiagaraScript* InScript) const
{
	using namespace UE::Niagara::ScratchPadViewModelPrivate;
	TSharedPtr<FNiagaraSystemViewModel> SystemViewModel = SystemViewModelWeak.Pin();
	if (SystemViewModel.IsValid() == false)
	{
		return false;
	}
	FScriptLists ScriptLists;
	GetScriptLists(*SystemViewModel, ScriptLists);
	const FScriptList* ScriptList = FindListForScript(ScriptLists, InScript);
	return ScriptList != nullptr && ScriptList->bInherited;
}

void UNiagaraScratchPadViewModel::OpenParentOfInheritedScript(const UNiagaraScript* InScript)
{
	using namespace UE::Niagara::ScratchPadViewModelPrivate;
	FScriptLists ScriptLists;
	GetScriptLists(*GetSystemViewModel(), ScriptLists);
	const FScriptList* ScriptList = FindListForScript(ScriptLists, InScript);
	if (ScriptList == nullptr || ScriptList->bInherited == false || ScriptList->Parent.Emitter == nullptr)
	{
		return;
	}
	// Copied because opening an editor can reallocate what the list points into.
	const FVersionedNiagaraEmitter Parent = ScriptList->Parent;
	const FName ScriptName = InScript->GetFName();
	UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	if (AssetEditorSubsystem->OpenEditorForAsset(Parent.Emitter) == false)
	{
		return;
	}
	if (FNiagaraSystemToolkit* ParentEditor = static_cast<FNiagaraSystemToolkit*>(AssetEditorSubsystem->FindEditorForAsset(Parent.Emitter, true)))
	{
		ParentEditor->SwitchToVersion(Parent.Version);
		// A script the parent itself inherits is not found, and is listed there as inherited in turn.
		UNiagaraScratchPadViewModel* ParentPanel = ParentEditor->GetSystemViewModel()->GetScriptScratchPadViewModel();
		const TSharedPtr<FNiagaraScratchPadScriptViewModel> ParentScriptViewModel = ParentPanel->GetViewModelForScript(ScriptName);
		if (ParentScriptViewModel.IsValid())
		{
			ParentPanel->FocusScratchPadScriptViewModel(ParentScriptViewModel.ToSharedRef());
		}
	}
}

TArray<UNiagaraEmitter*> UNiagaraScratchPadViewModel::GetOwningEmitterChoices() const
{
	using namespace UE::Niagara::ScratchPadViewModelPrivate;
	TArray<UNiagaraEmitter*> Emitters;
	if (TSharedPtr<FNiagaraSystemViewModel> SystemViewModel = SystemViewModelWeak.Pin())
	{
		FScriptLists ScriptLists;
		GetScriptLists(*SystemViewModel, ScriptLists);
		for (const FScriptList& ScriptList : ScriptLists)
		{
			if (ScriptList.Emitter != nullptr)
			{
				Emitters.AddUnique(ScriptList.Emitter);
			}
		}
	}
	return Emitters;
}

FText UNiagaraScratchPadViewModel::GetOwnerDisplayName(const UNiagaraEmitter* InOwningEmitter) const
{
	TSharedPtr<FNiagaraSystemViewModel> SystemViewModel = SystemViewModelWeak.Pin();
	if (InOwningEmitter != nullptr && SystemViewModel.IsValid())
	{
		for (const FNiagaraEmitterHandle& Handle : SystemViewModel->GetSystem().GetEmitterHandles())
		{
			if (Handle.GetInstance().Emitter == InOwningEmitter)
			{
				return FText::FromName(Handle.GetName());
			}
		}
	}
	return FText();
}

FText UNiagaraScratchPadViewModel::GetScopedDisplayName(const FNiagaraScratchPadScriptViewModel& InScriptViewModel) const
{
	const FText OwnerName = GetOwnerDisplayName(GetOwningEmitter(InScriptViewModel.GetOriginalScript()));
	return OwnerName.IsEmpty() ? InScriptViewModel.GetDisplayName() : FText::Format(NSLOCTEXT("NiagaraScratchPadViewModel", "ScopedDisplayNameFormat", "{0}.{1}"), OwnerName, InScriptViewModel.GetDisplayName());
}

bool UNiagaraScratchPadViewModel::CanMoveActiveScript(const UNiagaraEmitter* InTargetEmitter, FText& OutReason) const
{
	using namespace UE::Niagara::ScratchPadViewModelPrivate;
	TSharedPtr<FNiagaraSystemViewModel> SystemViewModel = SystemViewModelWeak.Pin();
	if (ActiveScriptViewModel.IsValid() == false || SystemViewModel.IsValid() == false || SystemViewModel->GetEditMode() != ENiagaraSystemViewModelEditMode::SystemAsset || WeakInheritedScriptViewModels.Contains(ActiveScriptViewModel))
	{
		return false;
	}
	FScriptLists ScriptLists;
	GetScriptLists(*SystemViewModel, ScriptLists);
	const FScriptList* TargetList = FindListForNewScript(ScriptLists, InTargetEmitter);
	return TargetList != nullptr && UE::Niagara::AssetOperations::CanMoveScratchPad(SystemViewModel->GetSystem(), *ActiveScriptViewModel->GetOriginalScript(), TargetList->EmitterHandle != nullptr ? *TargetList->EmitterHandle : FNiagaraEmitterHandle(), OutReason);
}

void UNiagaraScratchPadViewModel::MoveActiveScript(UNiagaraEmitter* InTargetEmitter)
{
	using namespace UE::Niagara::ScratchPadViewModelPrivate;
	FText Reason;
	if (CanMoveActiveScript(InTargetEmitter, Reason) == false)
	{
		return;
	}
	FScriptLists ScriptLists;
	GetScriptLists(*GetSystemViewModel(), ScriptLists);
	const FNiagaraEmitterHandle* TargetEmitterHandle = FindListForNewScript(ScriptLists, InTargetEmitter)->EmitterHandle;
	// Its notification lists the scratch pads again; the view model stays with the script.
	UE::Niagara::AssetOperations::MoveScratchPad(GetSystemViewModel()->GetSystem(), *ActiveScriptViewModel->GetOriginalScript(), TargetEmitterHandle != nullptr ? *TargetEmitterHandle : FNiagaraEmitterHandle());
	OnScriptViewModelsChangedDelegate.Broadcast();
	OnScriptRenamedDelegate.Broadcast();
}

UNiagaraScript* UNiagaraScratchPadViewModel::GetOrCreateScriptForPaste(UNiagaraScript* InClipboardScript, UNiagaraEmitter* InStackEmitter)
{
	if (InClipboardScript == nullptr || InClipboardScript->IsAsset() || CanStackCallScript(InClipboardScript, InStackEmitter))
	{
		return InClipboardScript;
	}
	// A scratch pad of another asset is copied to this one's, as it always was; one of another emitter of this system is copied to the stack's own emitter.
	const bool bIsScratchPadOfAnotherEmitter = GetViewModelForScript(InClipboardScript).IsValid() || IsInheritedScript(InClipboardScript);
	TSharedPtr<FNiagaraScratchPadScriptViewModel> CopyViewModel = CreateNewScriptAsDuplicate(InClipboardScript, bIsScratchPadOfAnotherEmitter ? InStackEmitter : nullptr);
	return CopyViewModel.IsValid() ? CopyViewModel->GetOriginalScript() : nullptr;
}

void UNiagaraScratchPadViewModel::CreateAssetFromActiveScript()
{
	if (ActiveScriptViewModel.IsValid())
	{
		if (ActiveScriptViewModel->HasUnappliedChanges() && WeakInheritedScriptViewModels.Contains(ActiveScriptViewModel) == false)
		{
			EAppReturnType::Type DialogResult = FMessageDialog::Open(EAppMsgType::YesNoCancel, EAppReturnType::Cancel,
				LOCTEXT("ScriptHasUnappliedChangesMessage", "The selected scratch pad script has unapplied changes.\nWould you like to apply the changes before saving?\n"),
				LOCTEXT("ScriptHasUnappliedchangesLabel", "Apply Changes?"));
			if (DialogResult == EAppReturnType::Cancel)
			{
				return;
			}
			else if(DialogResult == EAppReturnType::Yes)
			{
				ActiveScriptViewModel->ApplyChanges();
			}
		}

		UNiagaraScript* ScriptToCopy = ActiveScriptViewModel->GetOriginalScript();
		const FString StartingPath = FPackageName::GetLongPackagePath(ScriptToCopy->GetOutermost()->GetName());
		FAssetToolsModule& AssetToolsModule = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools");
		UNiagaraScript* NewAssetScript = Cast<UNiagaraScript>(AssetToolsModule.Get().DuplicateAssetWithDialogAndTitle(
			ScriptToCopy->GetName(), StartingPath, ScriptToCopy, LOCTEXT("CreateScriptAssetTitle", "Create Script As")));
		if (NewAssetScript != nullptr)
		{
			GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(NewAssetScript);
		}
	}
}

void UNiagaraScratchPadViewModel::OpenEditorForActive()
{
	if (ActiveScriptViewModel.IsValid())
	{
		if (WeakInheritedScriptViewModels.Contains(ActiveScriptViewModel))
		{
			OpenParentOfInheritedScript(ActiveScriptViewModel->GetOriginalScript());
			return;
		}
		UEdGraph* Graph = ActiveScriptViewModel->GetGraphViewModel()->GetGraph();
		if (Graph)
		{
			GetSystemViewModel()->GetDocumentViewModel()->OpenChildScript(Graph);
		}
	}
}

bool UNiagaraScratchPadViewModel::CanSelectNextUsageForActiveScript()
{
	if (ActiveScriptViewModel.IsValid())
	{
		TArray<UNiagaraNodeFunctionCall*> ReferencingFunctionCallNodes;
		FNiagaraEditorUtilities::GetReferencingFunctionCallNodes(ActiveScriptViewModel->GetOriginalScript(), ReferencingFunctionCallNodes);
		return ReferencingFunctionCallNodes.Num() > 0;
	}
	return false;
}

void UNiagaraScratchPadViewModel::SelectNextUsageForActiveScript()
{
	if (ActiveScriptViewModel.IsValid())
	{
		UNiagaraScript* OriginalScript = ActiveScriptViewModel->GetOriginalScript();

		// Only gather from this system's stacks; other live stack items (stale or from other editors) can't be selected here.
		TArray<UNiagaraStackViewModel*> StackViewModels;
		StackViewModels.Add(GetSystemViewModel()->GetSystemStackViewModel());
		for (const TSharedRef<FNiagaraEmitterHandleViewModel>& EmitterHandleViewModel : GetSystemViewModel()->GetEmitterHandleViewModels())
		{
			StackViewModels.Add(EmitterHandleViewModel->GetEmitterStackViewModel());
		}

		TArray<UNiagaraStackModuleItem*> ModuleItems;
		for (UNiagaraStackViewModel* StackViewModel : StackViewModels)
		{
			if (StackViewModel != nullptr && StackViewModel->GetRootEntry() != nullptr)
			{
				StackViewModel->GetRootEntry()->GetUnfilteredChildrenOfType(ModuleItems, true);
			}
		}

		TArray<UNiagaraStackEntry*> ReferencingSelectableEntries;
		if (OriginalScript->GetUsage() == ENiagaraScriptUsage::Module)
		{
			for (UNiagaraStackModuleItem* ModuleItem : ModuleItems)
			{
				if (ModuleItem->GetModuleNode().FunctionScript == OriginalScript)
				{
					ReferencingSelectableEntries.Add(ModuleItem);
				}
			}
		}
		else if (OriginalScript->GetUsage() == ENiagaraScriptUsage::DynamicInput)
		{
			for (UNiagaraStackModuleItem* ModuleItem : ModuleItems)
			{
				TArray<UNiagaraStackFunctionInput*> FunctionInputs;
				ModuleItem->GetUnfilteredChildrenOfType(FunctionInputs, true);
				for (UNiagaraStackFunctionInput* FunctionInput : FunctionInputs)
				{
					if (FunctionInput->GetValueMode() == UNiagaraStackFunctionInput::EValueMode::Dynamic &&
						FunctionInput->GetDynamicInputNode()->FunctionScript == OriginalScript)
					{
						ReferencingSelectableEntries.Add(ModuleItem);
						break;
					}
				}
			}
		}

		if (ReferencingSelectableEntries.Num() > 0)
		{
			int32 CurrentIndex = INDEX_NONE;
			TArray<UNiagaraStackEntry*> SelectedEntries;
			GetSystemViewModel()->GetSelectionViewModel()->GetSelectedEntries(SelectedEntries);
			if (SelectedEntries.Num() == 1)
			{
				CurrentIndex = ReferencingSelectableEntries.IndexOfByKey(SelectedEntries[0]);
			}

			CurrentIndex++;
			if (CurrentIndex >= ReferencingSelectableEntries.Num())
			{
				CurrentIndex = 0;
			}

			TArray<UNiagaraStackEntry*> NewSelectedEntries;
			NewSelectedEntries.Add(ReferencingSelectableEntries[CurrentIndex]);
			GetSystemViewModel()->GetSelectionViewModel()->UpdateSelectedEntries(NewSelectedEntries, SelectedEntries, true);
		}
	}
}

bool UNiagaraScratchPadViewModel::HasUnappliedChanges() const
{
	if (bHasUnappliedChangesCache.IsSet() == false)
	{
		bool bHasUnappliedChanges = false;
		for (TSharedRef<FNiagaraScratchPadScriptViewModel> ScriptViewModel : ScriptViewModels)
		{
			bHasUnappliedChanges |= ScriptViewModel->HasUnappliedChanges();
		}
		bHasUnappliedChangesCache = bHasUnappliedChanges;
	}
	return bHasUnappliedChangesCache.GetValue();
}

UNiagaraScratchPadViewModel::FOnScriptViewModelsChanged& UNiagaraScratchPadViewModel::OnScriptViewModelsChanged()
{
	return OnScriptViewModelsChangedDelegate;
}

UNiagaraScratchPadViewModel::FOnScriptViewModelsChanged& UNiagaraScratchPadViewModel::OnEditScriptViewModelsChanged()
{
	return OnEditScriptViewModelsChangedDelegate;
}

UNiagaraScratchPadViewModel::FOnActiveScriptChanged& UNiagaraScratchPadViewModel::OnActiveScriptChanged()
{
	return OnActiveScriptChangedDelegate;
}

UNiagaraScratchPadViewModel::FOnScriptRenamed& UNiagaraScratchPadViewModel::OnScriptRenamed()
{
	return OnScriptRenamedDelegate;
}

UNiagaraScratchPadViewModel::FOnScriptDeleted& UNiagaraScratchPadViewModel::OnScriptDeleted()
{
	return OnScriptDeletedDelegate;
}

TSharedRef<FNiagaraSystemViewModel> UNiagaraScratchPadViewModel::GetSystemViewModel()
{
	TSharedPtr<FNiagaraSystemViewModel> SystemViewModel = SystemViewModelWeak.Pin();
	checkf(SystemViewModel.IsValid(), TEXT("SystemViewModel destroyed before scratch pad view model."));
	return SystemViewModel.ToSharedRef();
}

TSharedRef<FNiagaraScratchPadScriptViewModel> UNiagaraScratchPadViewModel::CreateAndSetupScriptviewModel(UNiagaraScript* ScratchPadScript, UNiagaraScript* ScratchPadEditScript)
{
	TSharedRef<FNiagaraScratchPadScriptViewModel> ScriptViewModel = MakeShared<FNiagaraScratchPadScriptViewModel>(GetSystemViewModel()->GetIsForDataProcessingOnly());
	ScriptViewModel->Initialize(ScratchPadScript, ScratchPadEditScript, SystemViewModelWeak);
	ScriptViewModel->GetGraphViewModel()->GetNodeSelection()->OnSelectedObjectsChanged().AddUObject(this, &UNiagaraScratchPadViewModel::ScriptGraphNodeSelectionChanged, TWeakPtr<FNiagaraScratchPadScriptViewModel>(ScriptViewModel));
	ScriptViewModel->OnRenamed().AddUObject(this, &UNiagaraScratchPadViewModel::ScriptViewModelScriptRenamed, TWeakPtr<FNiagaraScratchPadScriptViewModel>(ScriptViewModel));
	ScriptViewModel->OnGraphSelectionChanged().AddUObject(this, &UNiagaraScratchPadViewModel::ScriptViewModelGraphSelectionChanged, TWeakPtr<FNiagaraScratchPadScriptViewModel>(ScriptViewModel));
	ScriptViewModel->OnPinnedChanged().AddUObject(this, &UNiagaraScratchPadViewModel::ScriptViewModelPinnedChanged, TWeakPtr<FNiagaraScratchPadScriptViewModel>(ScriptViewModel));
	ScriptViewModel->OnHasUnappliedChangesChanged().AddUObject(this, &UNiagaraScratchPadViewModel::ScriptViewModelHasUnappliedChangesChanged);
	ScriptViewModel->OnChangesApplied().AddUObject(this, &UNiagaraScratchPadViewModel::ScriptViewModelChangesApplied);
	ScriptViewModel->OnRequestDiscardChanges().BindUObject(this, &UNiagaraScratchPadViewModel::ScriptViewModelRequestDiscardChanges, TWeakPtr<FNiagaraScratchPadScriptViewModel>(ScriptViewModel));
	ScriptViewModel->GetVariableSelection()->OnSelectedObjectsChanged().AddUObject(this, &UNiagaraScratchPadViewModel::ScriptViewModelVariableSelectionChanged, TWeakPtr<FNiagaraScratchPadScriptViewModel>(ScriptViewModel));
	return ScriptViewModel;
}

void UNiagaraScratchPadViewModel::TearDownScriptViewModel(TSharedRef<FNiagaraScratchPadScriptViewModel> InScriptViewModel)
{
	InScriptViewModel->GetGraphViewModel()->GetNodeSelection()->OnSelectedObjectsChanged().RemoveAll(this);
	InScriptViewModel->OnRenamed().RemoveAll(this);
	InScriptViewModel->OnGraphSelectionChanged().RemoveAll(this);
	InScriptViewModel->OnPinnedChanged().RemoveAll(this);
	InScriptViewModel->OnHasUnappliedChangesChanged().RemoveAll(this);
	InScriptViewModel->OnChangesApplied().RemoveAll(this);
	InScriptViewModel->OnRequestDiscardChanges().Unbind();
	InScriptViewModel->GetVariableSelection()->OnSelectedObjectsChanged().RemoveAll(this);
	InScriptViewModel->Finalize();
}

void UNiagaraScratchPadViewModel::RefreshEditScriptViewModels()
{
	TRACE_CPUPROFILER_EVENT_SCOPE_ON_CHANNEL(UNiagaraScratchPadViewModel::RefreshEditScriptViewModels, NiagaraChannel);

	EditScriptViewModels.Empty();
	EditScriptViewModels.Append(PinnedScriptViewModels);
	if (ActiveScriptViewModel.IsValid())
	{
		EditScriptViewModels.AddUnique(ActiveScriptViewModel.ToSharedRef());
	}
	OnEditScriptViewModelsChangedDelegate.Broadcast();
}

void UNiagaraScratchPadViewModel::ScriptGraphNodeSelectionChanged(TWeakPtr<FNiagaraScratchPadScriptViewModel> InScriptViewModelWeak)
{
	TSharedPtr<FNiagaraScratchPadScriptViewModel> InScriptViewModel = InScriptViewModelWeak.Pin();
	if (InScriptViewModel.IsValid())
	{
		TSet<UObject*> SelectedNodes = InScriptViewModel->GetGraphViewModel()->GetNodeSelection()->GetSelectedObjectsResolved();
		if (SelectedNodes.Num() > 0)
		{
			ObjectSelection->SetSelectedObjects(SelectedNodes);
		}
		else if (ActiveScriptViewModel.IsValid())
		{
			const FVersionedNiagaraScript& EditScript = ActiveScriptViewModel->GetEditScript();
			ObjectSelection->SetSelectedObject(EditScript.Script, &EditScript.Version);
		}
		else
		{
			ObjectSelection->ClearSelectedObjects();
		}
	}
}

void UNiagaraScratchPadViewModel::ScriptViewModelScriptRenamed(TWeakPtr<FNiagaraScratchPadScriptViewModel> ScriptViewModelWeak)
{
	UpdateChangeId(GetSystemViewModel());
	OnScriptRenamed().Broadcast();
}

void UNiagaraScratchPadViewModel::ScriptViewModelGraphSelectionChanged(const UObject* Obj, TWeakPtr<FNiagaraScratchPadScriptViewModel> ScriptViewModelWeak)
{
	const UNiagaraScriptVariable* Var = Cast<UNiagaraScriptVariable>(Obj);
	if (Var)
	{
		GetSystemViewModel()->GetParameterPanelViewModel()->SelectParameterItemByName(Var->Variable.GetName(), false);
	}
}

void UNiagaraScratchPadViewModel::ScriptViewModelPinnedChanged(TWeakPtr<FNiagaraScratchPadScriptViewModel> ScriptViewModelWeak)
{
	TSharedPtr<FNiagaraScratchPadScriptViewModel> ScriptViewModel = ScriptViewModelWeak.Pin();
	bool bPinnedCollectionChanged = false;
	if (ScriptViewModel.IsValid())
	{
		if (ScriptViewModel->GetIsPinned())
		{
			PinnedScriptViewModels.AddUnique(ScriptViewModel.ToSharedRef());
			if (ActiveScriptViewModel != ScriptViewModel)
			{
				SetActiveScriptViewModel(ScriptViewModel.ToSharedRef());
			}
			else
			{
				RefreshEditScriptViewModels();
			}
		}
		else
		{
			PinnedScriptViewModels.Remove(ScriptViewModel.ToSharedRef());
			if (PinnedScriptViewModels.Num() == 0)
			{
				if (ActiveScriptViewModel.IsValid() == false)
				{
					// When unpinning the last script, and there is no active script set it as the active script so that it remains displayed in the UI.
					SetActiveScriptViewModel(ScriptViewModel.ToSharedRef());
				}	
			}
			else
			{
				if (ActiveScriptViewModel == ScriptViewModel)
				{
					SetActiveScriptViewModel(PinnedScriptViewModels.Last());
				}
				else
				{
					RefreshEditScriptViewModels();
				}
			}
		}
	}
}

void UNiagaraScratchPadViewModel::ScriptViewModelHasUnappliedChangesChanged()
{
	bHasUnappliedChangesCache.Reset();
}

void UNiagaraScratchPadViewModel::ScriptViewModelChangesApplied(TSharedRef<FNiagaraScratchPadScriptViewModel> ViewModel)
{
	UpdateChangeId(GetSystemViewModel());
	FNiagaraEditorModule::Get().ScriptApplied(ViewModel->GetOriginalScript(), FGuid());
}

void UNiagaraScratchPadViewModel::ScriptViewModelRequestDiscardChanges(TWeakPtr<FNiagaraScratchPadScriptViewModel> ScriptViewModelWeak)
{
	TSharedPtr<FNiagaraScratchPadScriptViewModel> ScriptViewModel = ScriptViewModelWeak.Pin();
	if (ScriptViewModel.IsValid() && ScriptViewModel->HasUnappliedChanges())
	{
		EAppReturnType::Type DialogResult = FMessageDialog::Open(EAppMsgType::YesNo, EAppReturnType::No,
			LOCTEXT("DiscardChangesMessage", "Are you sure you want to discard changes?\nThis operation can not be undone."),
			LOCTEXT("DiscardChangesTitle", "Discard Changes?"));
		if (DialogResult == EAppReturnType::No)
		{
			return;
		}

		int32 ViewModelIndex = ScriptViewModels.IndexOfByKey(ScriptViewModel.ToSharedRef());
		if (ensureMsgf(ViewModelIndex != INDEX_NONE, TEXT("Active script view model wasn't in script view model collection!")))
		{
			const TSharedRef<FNiagaraScratchPadScriptViewModel> NewScriptViewModel = ReplaceScriptViewModel(ViewModelIndex);
			if (ActiveScriptViewModel != NewScriptViewModel)
			{
				SetActiveScriptViewModel(NewScriptViewModel);
			}
		}
	}
}

TSharedRef<FNiagaraScratchPadScriptViewModel> UNiagaraScratchPadViewModel::ReplaceScriptViewModel(int32 ViewModelIndex)
{
	const TSharedRef<FNiagaraScratchPadScriptViewModel> OldScriptViewModel = ScriptViewModels[ViewModelIndex];
	const bool bWasActive = ActiveScriptViewModel == OldScriptViewModel;
	// Before the old view model leaves the list, which is where the active document's view model is looked up.
	UNiagaraSystemEditorDocumentsViewModel* DocumentViewModel = GetSystemViewModel()->GetDocumentViewModel();
	const bool bWasActiveDocument = DocumentViewModel && DocumentViewModel->GetActiveScratchPadViewModelIfSet() == OldScriptViewModel;
	TSharedRef<FNiagaraScratchPadScriptViewModel> NewScriptViewModel = CreateAndSetupScriptviewModel(OldScriptViewModel->GetOriginalScript(), nullptr);
	ScriptViewModels[ViewModelIndex] = NewScriptViewModel;
	if (WeakInheritedScriptViewModels.Contains(OldScriptViewModel))
	{
		WeakInheritedScriptViewModels.Add(NewScriptViewModel);
	}

	int32 PinnedViewModelIndex = PinnedScriptViewModels.IndexOfByKey(OldScriptViewModel);
	if (PinnedViewModelIndex != INDEX_NONE)
	{
		PinnedScriptViewModels[PinnedViewModelIndex] = NewScriptViewModel;
	}

	// The new view model edits a new copy, so tabs on the old copy's graph are closed rather than left editing it; the one in front is reopened on the new graph.
	if (DocumentViewModel != nullptr)
	{
		DocumentViewModel->CloseChildScript(OldScriptViewModel->GetGraphViewModel()->GetGraph());
		if (bWasActiveDocument)
		{
			DocumentViewModel->OpenChildScript(NewScriptViewModel->GetGraphViewModel()->GetGraph());
		}
	}

	OnScriptViewModelsChangedDelegate.Broadcast();
	if (bWasActive)
	{
		SetActiveScriptViewModel(NewScriptViewModel);
	}
	else if (PinnedViewModelIndex != INDEX_NONE)
	{
		RefreshEditScriptViewModels();
	}
	TearDownScriptViewModel(OldScriptViewModel);
	return NewScriptViewModel;
}

void UNiagaraScratchPadViewModel::ResetScriptViewModel(UNiagaraScript& OriginalScript)
{
	const int32 ViewModelIndex = ScriptViewModels.IndexOfByPredicate([&OriginalScript](const TSharedRef<FNiagaraScratchPadScriptViewModel>& Candidate) { return Candidate->GetOriginalScript() == &OriginalScript; });
	if (ViewModelIndex != INDEX_NONE)
	{
		// Recorded in a caller's transaction, undoing it would empty the new edit copy rather than restore anything.
		TGuardValue<ITransaction*> SuppressTransaction(GUndo, nullptr);
		ReplaceScriptViewModel(ViewModelIndex);
	}
}

void UNiagaraScratchPadViewModel::ObjectTransacted(UObject* Object, const FTransactionObjectEvent& TransactionEvent)
{
	if (TransactionEvent.GetEventType() != ETransactionObjectEventType::UndoRedo)
	{
		return;
	}
	for (const UObject* Outer = Object; Outer != nullptr; Outer = Outer->GetOuter())
	{
		const TSharedRef<FNiagaraScratchPadScriptViewModel>* ScriptViewModel = ScriptViewModels.FindByPredicate([Outer](const TSharedRef<FNiagaraScratchPadScriptViewModel>& Candidate) { return Candidate->GetOriginalScript() == Outer; });
		if (ScriptViewModel != nullptr)
		{
			UndoneScripts.AddUnique((*ScriptViewModel)->GetOriginalScript());
			return;
		}
	}
}

void UNiagaraScratchPadViewModel::ResetUndoneScriptViewModels(TConstArrayView<UObject*> Objects)
{
	const TArray<TWeakObjectPtr<UNiagaraScript>> Scripts = MoveTemp(UndoneScripts);
	UndoneScripts.Reset();
	for (const TWeakObjectPtr<UNiagaraScript>& ScriptWeak : Scripts)
	{
		UNiagaraScript* Script = ScriptWeak.Get();
		if (Script == nullptr)
		{
			continue;
		}
		const TSharedPtr<FNiagaraScratchPadScriptViewModel> ScriptViewModel = GetViewModelForScript(Script);
		// Unapplied edits are kept, as the scratch pad's own discard is how those are dropped.
		if (ScriptViewModel.IsValid() && !ScriptViewModel->HasUnappliedChanges())
		{
			ResetScriptViewModel(*Script);
		}
	}
}

void UNiagaraScratchPadViewModel::ScratchPadListChanged(UObject& Owner)
{
	if (!SystemViewModelWeak.IsValid())
	{
		return;
	}
	using namespace UE::Niagara::ScratchPadViewModelPrivate;
	FScriptLists ScriptLists;
	GetScriptLists(*GetSystemViewModel(), ScriptLists);
	if (!ScriptLists.ContainsByPredicate([&Owner](const FScriptList& List) { return List.Outer == &Owner; }))
	{
		return;
	}
	if (UNiagaraSystemEditorDocumentsViewModel* Documents = GetSystemViewModel()->GetDocumentViewModel())
	{
		for (const TSharedRef<FNiagaraScratchPadScriptViewModel>& ScriptViewModel : TArray<TSharedRef<FNiagaraScratchPadScriptViewModel>>(ScriptViewModels))
		{
			if (FindListForScript(ScriptLists, ScriptViewModel->GetOriginalScript()) == nullptr)
			{
				Documents->CloseChildScript(ScriptViewModel->GetGraphViewModel()->GetGraph());
			}
		}
	}
	RefreshScriptViewModels();
}

void UNiagaraScratchPadViewModel::ScratchPadChanged(UNiagaraScript& Script)
{
	ResetScriptViewModel(Script);
}

void UNiagaraScratchPadViewModel::ScriptViewModelVariableSelectionChanged(TWeakPtr<FNiagaraScratchPadScriptViewModel> ScriptViewModelWeak)
{
	TSharedPtr<FNiagaraScratchPadScriptViewModel> ScriptViewModel = ScriptViewModelWeak.Pin();
	if (ScriptViewModel.IsValid())
	{
		ObjectSelection->SetSelectedObjects(ScriptViewModel->GetVariableSelection()->GetSelectedObjectsResolved());
	}
}

#undef LOCTEXT_NAMESPACE
