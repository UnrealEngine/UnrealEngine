// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FText;
class UNiagaraEmitter;
class UNiagaraScratchPadViewModel;
class FUICommandList;
class FMenuBuilder;
struct FKeyEvent;

class FNiagaraScratchPadCommandContext : public TSharedFromThis<FNiagaraScratchPadCommandContext>
{
public:
	FNiagaraScratchPadCommandContext(UNiagaraScratchPadViewModel* InScratchPadViewModel);

	TSharedRef<FUICommandList> GetCommands();

	bool ProcessCommandBindings(const FKeyEvent& InKeyEvent);

	void AddMenuItems(FMenuBuilder& MenuBuilder);

private:
	void SetupCommands();

	/** False for a script inherited from a parent emitter, which is read only here. */
	bool CanEditSelectedScript() const;

	void RenameSelectedScript() const;

	bool CanRenameSelectedScript() const;

	FText GetCanRenameSelectedScriptToolTip() const;

	bool CanCutSelectedScripts() const;

	FText GetCanCutSelectedScriptsToolTip() const;

	void CutSelectedScripts() const;

	bool CanCopySelectedScripts() const;

	FText GetCanCopySelectedScriptsToolTip() const;

	void CopySelectedScripts() const;

	bool CanPasteSelectedScripts() const;

	FText GetCanPasteSelectedScriptsToolTip() const;

	void PasteSelectedScripts() const;

	bool CanDeleteSelectedScripts() const;

	FText GetCanDeleteSelectedScriptsToolTip() const;

	void DeleteSelectedScripts() const;

	bool CanApplyChangesToSelectedScripts() const;

	void ApplyChangesToSelectedScripts() const;

	bool CanDiscardChangesFromSelectedScripts() const;

	void DiscardChangesFromSelectedScripts() const;

	bool CanSelectNextUsageForSelectedScript() const;

	void SelectNextUsageForSelectedScript() const;

	bool CanCreateAssetFromSelectedScript() const;

	void CreateAssetFromSelectedScript() const;

	/** The target is the system when the pointer was never set, else the emitter. */
	bool CanMoveSelectedScript(TWeakObjectPtr<UNiagaraEmitter> TargetEmitterWeak) const;

	FText GetMoveSelectedScriptToolTip(TWeakObjectPtr<UNiagaraEmitter> TargetEmitterWeak) const;

	void MoveSelectedScript(TWeakObjectPtr<UNiagaraEmitter> TargetEmitterWeak) const;

private:
	TSharedRef<FUICommandList> Commands;

	bool bCommandsAreSetup;

	bool bProcessingCommandBindings;

	UNiagaraScratchPadViewModel* ScratchPadViewModel;
};