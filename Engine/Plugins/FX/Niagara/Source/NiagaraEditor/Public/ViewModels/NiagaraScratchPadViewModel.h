// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "NiagaraCommon.h"
#include "NiagaraScratchPadViewModel.generated.h"

class FNiagaraSystemViewModel;
class FNiagaraScratchPadScriptViewModel;
class FNiagaraObjectSelection;
class FTransactionObjectEvent;
class UNiagaraEmitter;
class UNiagaraScript;

UCLASS(MinimalAPI)
class UNiagaraScratchPadViewModel : public UObject
{
	GENERATED_BODY()

public:
	DECLARE_MULTICAST_DELEGATE(FOnScriptViewModelsChanged);
	DECLARE_MULTICAST_DELEGATE(FOnActiveScriptChanged);
	DECLARE_MULTICAST_DELEGATE(FOnScriptRenamed);
	DECLARE_MULTICAST_DELEGATE(FOnScriptDeleted);

public:
	NIAGARAEDITOR_API void Initialize(TSharedRef<FNiagaraSystemViewModel> InSystemViewModel);

	NIAGARAEDITOR_API void Finalize();

	NIAGARAEDITOR_API void RefreshScriptViewModels();

	NIAGARAEDITOR_API void ApplyScratchPadChanges();
	
	NIAGARAEDITOR_API const TArray<TSharedRef<FNiagaraScratchPadScriptViewModel>>& GetScriptViewModels() const;

	NIAGARAEDITOR_API const TArray<TSharedRef<FNiagaraScratchPadScriptViewModel>>& GetEditScriptViewModels() const;

	/** Inherited scripts are listed but not found here, so their callers keep being treated as inherited rather than as scratch pads of this asset. */
	NIAGARAEDITOR_API TSharedPtr<FNiagaraScratchPadScriptViewModel> GetViewModelForScript(UNiagaraScript* InScript);
	NIAGARAEDITOR_API TSharedPtr<FNiagaraScratchPadScriptViewModel> GetViewModelForScript(FName InScriptName);

	NIAGARAEDITOR_API TSharedPtr<FNiagaraScratchPadScriptViewModel> GetViewModelForEditScript(UNiagaraScript* InEditScript);

	NIAGARAEDITOR_API const TArray<ENiagaraScriptUsage>& GetAvailableUsages() const;

	NIAGARAEDITOR_API FText GetDisplayNameForUsage(ENiagaraScriptUsage InUsage) const;

	NIAGARAEDITOR_API TSharedRef<FNiagaraObjectSelection> GetObjectSelection();

	NIAGARAEDITOR_API TSharedPtr<FNiagaraScratchPadScriptViewModel> GetActiveScriptViewModel();

	NIAGARAEDITOR_API void SetActiveScriptViewModel(TSharedRef<FNiagaraScratchPadScriptViewModel> InActiveScriptViewModel);

	NIAGARAEDITOR_API void FocusScratchPadScriptViewModel(TSharedRef<FNiagaraScratchPadScriptViewModel> InScriptViewModel);

	NIAGARAEDITOR_API void ResetActiveScriptViewModel();

	NIAGARAEDITOR_API void CopyActiveScript();

	NIAGARAEDITOR_API bool CanPasteScript() const;

	NIAGARAEDITOR_API void PasteScript();

	NIAGARAEDITOR_API void DeleteActiveScript();

	/** The new scratch pad is the emitter's when one is given, else the system's, or the emitter asset's when that is what is edited. */
	NIAGARAEDITOR_API TSharedPtr<FNiagaraScratchPadScriptViewModel> CreateNewScript(ENiagaraScriptUsage InScriptUsage, ENiagaraScriptUsage InTargetSupportedUsage, FNiagaraTypeDefinition InOutputType, UNiagaraEmitter* InOwningEmitter = nullptr);

	NIAGARAEDITOR_API TSharedPtr<FNiagaraScratchPadScriptViewModel> CreateNewScriptAsDuplicate(const UNiagaraScript* ScriptToDuplicate, UNiagaraEmitter* InOwningEmitter = nullptr);

	/** The emitter of the system whose scratch pad the script is; null for a scratch pad of the system, or of the emitter asset being edited. */
	NIAGARAEDITOR_API UNiagaraEmitter* GetOwningEmitter(const UNiagaraScript* InScript) const;

	/** Whether the stacks of the emitter, or the system's own stacks for null, can call the scratch pad: it is the system's or that emitter's. */
	NIAGARAEDITOR_API bool CanStackCallScript(const UNiagaraScript* InScript, const UNiagaraEmitter* InStackEmitter) const;

	/** The emitters of the system which can own scratch pads; none when an emitter asset is edited. */
	NIAGARAEDITOR_API TArray<UNiagaraEmitter*> GetOwningEmitterChoices() const;

	/** The emitter's name in the system; empty for null. */
	NIAGARAEDITOR_API FText GetOwnerDisplayName(const UNiagaraEmitter* InOwningEmitter) const;

	/** The script's display name, prefixed with its emitter's name when an emitter owns it, to tell same named scripts of different scopes apart. */
	NIAGARAEDITOR_API FText GetScopedDisplayName(const FNiagaraScratchPadScriptViewModel& InScriptViewModel) const;

	/** Whether the active script can become a scratch pad of the emitter, or of the system for null, and if not, why when there is a reason to give. */
	NIAGARAEDITOR_API bool CanMoveActiveScript(const UNiagaraEmitter* InTargetEmitter, FText& OutReason) const;

	NIAGARAEDITOR_API void MoveActiveScript(UNiagaraEmitter* InTargetEmitter);

	/** The script a stack of the emitter, or of the system for null, calls for a script pasted from the clipboard: the script itself when the stack can call it, else a new copy it can. */
	NIAGARAEDITOR_API UNiagaraScript* GetOrCreateScriptForPaste(UNiagaraScript* InClipboardScript, UNiagaraEmitter* InStackEmitter);

	/** Has the listeners list the scripts again after an emitter was renamed, as they are shown and sorted by their owner's name. */
	NIAGARAEDITOR_API void NotifyOwnerNamesChanged();

	/** Whether the emitter can be given scratch pads of its own: it is an emitter of the system being edited. */
	NIAGARAEDITOR_API bool CanEmitterOwnScripts(const UNiagaraEmitter* InEmitter) const;

	/** Whether the script is an emitter's copy of a scratch pad of its parent emitter, which is listed read only and is edited in the parent. */
	NIAGARAEDITOR_API bool IsInheritedScript(const UNiagaraScript* InScript) const;

	/** Opens the parent emitter an inherited script comes from, on that script when the parent owns one of its name. */
	NIAGARAEDITOR_API void OpenParentOfInheritedScript(const UNiagaraScript* InScript);

	NIAGARAEDITOR_API void CreateAssetFromActiveScript();

	NIAGARAEDITOR_API bool CanSelectNextUsageForActiveScript();

	NIAGARAEDITOR_API void SelectNextUsageForActiveScript();

	NIAGARAEDITOR_API bool HasUnappliedChanges() const;

	/** Rebuilds the edit copy of a script changed outside the scratch pad, dropping any unapplied edits to it. */
	void ResetScriptViewModel(UNiagaraScript& OriginalScript);

	NIAGARAEDITOR_API FOnScriptViewModelsChanged& OnScriptViewModelsChanged();

	NIAGARAEDITOR_API FOnScriptViewModelsChanged& OnEditScriptViewModelsChanged();

	NIAGARAEDITOR_API FOnActiveScriptChanged& OnActiveScriptChanged();

	NIAGARAEDITOR_API FOnScriptRenamed& OnScriptRenamed();

	NIAGARAEDITOR_API FOnScriptDeleted& OnScriptDeleted();

	NIAGARAEDITOR_API void OpenEditorForActive();

private:
	TSharedRef<FNiagaraSystemViewModel> GetSystemViewModel();

	TSharedRef<FNiagaraScratchPadScriptViewModel> CreateAndSetupScriptviewModel(UNiagaraScript* ScratchPadScript, UNiagaraScript* ScratchPadEditScript);

	/** Swaps the view model at the index for a new one on its original script, which stays active if it was and takes over its open graph tabs. */
	TSharedRef<FNiagaraScratchPadScriptViewModel> ReplaceScriptViewModel(int32 ViewModelIndex);

	void TearDownScriptViewModel(TSharedRef<FNiagaraScratchPadScriptViewModel> InScriptViewModel);

	void ResetActiveScriptViewModelInternal(bool bRefreshEditScriptViewModels);

	void RefreshEditScriptViewModels();

	/** Edit copies don't follow their original script, so undo/redo inside one is noted here and the copy rebuilt once every undo client has run. */
	void ObjectTransacted(UObject* Object, const FTransactionObjectEvent& TransactionEvent);

	void ResetUndoneScriptViewModels(TConstArrayView<UObject*> Objects);

	/** Lists the scratch pads again after an operation added or removed some, closing the graph tabs of removed ones. */
	void ScratchPadListChanged(UObject& Owner);

	void ScratchPadChanged(UNiagaraScript& Script);

	void ScriptGraphNodeSelectionChanged(TWeakPtr<FNiagaraScratchPadScriptViewModel> InScriptViewModelWeak);

	void ScriptViewModelScriptRenamed(TWeakPtr<FNiagaraScratchPadScriptViewModel> ScriptViewModelWeak);

	void ScriptViewModelPinnedChanged(TWeakPtr<FNiagaraScratchPadScriptViewModel> ScriptViewModelWeak);

	void ScriptViewModelHasUnappliedChangesChanged();

	void ScriptViewModelChangesApplied(TSharedRef<FNiagaraScratchPadScriptViewModel> ViewModel);

	void ScriptViewModelRequestDiscardChanges(TWeakPtr<FNiagaraScratchPadScriptViewModel> ScriptViewModelWeak);

	void ScriptViewModelVariableSelectionChanged(TWeakPtr<FNiagaraScratchPadScriptViewModel> ScriptViewModelWeak);

	void ScriptViewModelGraphSelectionChanged(const UObject* Obj, TWeakPtr<FNiagaraScratchPadScriptViewModel> ScriptViewModelWeak);


private:
	TSharedPtr<FNiagaraObjectSelection> ObjectSelection;

	TSharedPtr<FNiagaraScratchPadScriptViewModel> ActiveScriptViewModel;

	TWeakPtr<FNiagaraSystemViewModel> SystemViewModelWeak;

	TArray<TSharedRef<FNiagaraScratchPadScriptViewModel>> ScriptViewModels;

	TArray<TSharedRef<FNiagaraScratchPadScriptViewModel>> PinnedScriptViewModels;

	TArray<TSharedRef<FNiagaraScratchPadScriptViewModel>> EditScriptViewModels;

	TArray<TWeakPtr<FNiagaraScratchPadScriptViewModel>> WeakInheritedScriptViewModels;

	TArray<ENiagaraScriptUsage> AvailableUsages;

	TArray<TWeakObjectPtr<UNiagaraScript>> UndoneScripts;

	mutable TOptional<bool> bHasUnappliedChangesCache;

	FOnScriptViewModelsChanged OnScriptViewModelsChangedDelegate;

	FOnScriptViewModelsChanged OnEditScriptViewModelsChangedDelegate;

	FOnActiveScriptChanged OnActiveScriptChangedDelegate;

	FOnScriptRenamed OnScriptRenamedDelegate;

	FOnScriptDeleted OnScriptDeletedDelegate;
};
