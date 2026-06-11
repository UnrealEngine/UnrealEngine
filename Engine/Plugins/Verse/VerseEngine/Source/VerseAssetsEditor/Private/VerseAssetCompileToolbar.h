// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/IDelegateInstance.h"

class FExtender;
class FToolBarBuilder;
class FUICommandList;

class FVerseCompileToolbar
{
public:
	static void Register();
	static void Unregister();

	static void CompileVerse();
	static bool CanCompileVerse();

private:
	static void RegisterMaterialEditorButton();
	static void RegisterNiagaraSystemEditorButton();

	static TSharedRef<FExtender> GetNiagaraSystemToolbarExtender(const TSharedRef<FUICommandList> CommandList, const TArray<UObject*> EditingObjects);
	static void BuildNiagaraToolbarButton(FToolBarBuilder& ToolBarBuilder);

	static FDelegateHandle NiagaraToolBarExtenderHandle;

	static const FName MaterialMenuOwnerName;
};
