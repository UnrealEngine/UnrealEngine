// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditApi/NiagaraEditApiScripts.h"

#include "AssetOperations/NiagaraScriptAssetOperations.h"
#include "EditApi/NiagaraEditApiUtilities.h"
#include "Editor.h"
#include "NiagaraEditorModule.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "ScopedTransaction.h"
#include "Subsystems/AssetEditorSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraEditApiScripts)

#define LOCTEXT_NAMESPACE "NiagaraEditApiScripts"

using UE::Niagara::EditApi::RaiseError;

namespace NiagaraEditApiScriptsPrivate
{
	/** Why Script cannot have its versions changed, or empty. A script editor edits a copy that applying writes over the asset, so the asset waits for it to close. */
	FString ValidateScript(const UNiagaraScript* Script)
	{
		if (!IsValid(Script) || !Script->IsAsset())
		{
			return TEXT("Supply a Niagara script asset.");
		}
		UAssetEditorSubsystem* AssetEditors = GEditor != nullptr ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
		return AssetEditors != nullptr && AssetEditors->FindEditorForAsset(const_cast<UNiagaraScript*>(Script), false) != nullptr ? FString::Printf(TEXT("'%s' is open in a script editor; close it first."), *Script->GetPathName()) : FString();
	}

	/** As the script editor's apply does: loaded scripts calling Script re-resolve the version they call, and the add menu's cached script data is rebuilt. */
	void RefreshCallers(UNiagaraScript& Script)
	{
		if (UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(Script.GetLatestSource()))
		{
			FRefreshAllScriptsFromExternalChangesArgs Args;
			Args.OriginatingScript = &Script;
			Args.OriginatingGraph = Source->NodeGraph;
			FNiagaraEditorUtilities::RefreshAllScriptsFromExternalChanges(Args);
		}
		FNiagaraEditorModule::Get().InvalidateCachedScriptAssetData();
	}
}

void UNiagaraEditApiScripts::EnableVersioning(UNiagaraScript* Script, bool bShouldTransact)
{
	const FString Error = NiagaraEditApiScriptsPrivate::ValidateScript(Script);
	if (!Error.IsEmpty())
	{
		return RaiseError<void>(Error);
	}
	const FScopedTransaction Transaction(LOCTEXT("EnableVersioning", "Enable versioning"), bShouldTransact);
	FText Reason;
	if (!UE::Niagara::AssetOperations::EnableScriptVersioning(*Script, &Reason, bShouldTransact))
	{
		return RaiseError<void>(Reason.ToString());
	}
	NiagaraEditApiScriptsPrivate::RefreshCallers(*Script);
}

FNiagaraApiScriptVersionId UNiagaraEditApiScripts::AddVersion(UNiagaraScript* Script, int32 MajorVersion, int32 MinorVersion, bool bShouldTransact)
{
	const FString Error = NiagaraEditApiScriptsPrivate::ValidateScript(Script);
	if (!Error.IsEmpty())
	{
		return RaiseError<FNiagaraApiScriptVersionId>(Error);
	}
	FText Reason;
	const FGuid Added = UE::Niagara::AssetOperations::AddScriptVersion(*Script, MajorVersion, MinorVersion, &Reason, bShouldTransact);
	if (!Added.IsValid())
	{
		return RaiseError<FNiagaraApiScriptVersionId>(Reason.ToString());
	}
	return FNiagaraApiScriptVersionId(Added);
}

void UNiagaraEditApiScripts::ExposeVersion(UNiagaraScript* Script, const FNiagaraApiScriptVersionId& VersionId, bool bShouldTransact)
{
	const FString Error = NiagaraEditApiScriptsPrivate::ValidateScript(Script);
	if (!Error.IsEmpty())
	{
		return RaiseError<void>(Error);
	}
	const FScopedTransaction Transaction(LOCTEXT("ExposeVersion", "Expose version"), bShouldTransact);
	FText Reason;
	if (!UE::Niagara::AssetOperations::ExposeScriptVersion(*Script, VersionId.GetGuid(), &Reason, bShouldTransact))
	{
		return RaiseError<void>(Reason.ToString());
	}
	NiagaraEditApiScriptsPrivate::RefreshCallers(*Script);
}

void UNiagaraEditApiScripts::DeleteVersion(UNiagaraScript* Script, const FNiagaraApiScriptVersionId& VersionId, bool bShouldTransact)
{
	const FString Error = NiagaraEditApiScriptsPrivate::ValidateScript(Script);
	if (!Error.IsEmpty())
	{
		return RaiseError<void>(Error);
	}
	const FScopedTransaction Transaction(LOCTEXT("DeleteVersion", "Delete version"), bShouldTransact);
	FText Reason;
	if (!UE::Niagara::AssetOperations::DeleteScriptVersion(*Script, VersionId.GetGuid(), &Reason, bShouldTransact))
	{
		return RaiseError<void>(Reason.ToString());
	}
	NiagaraEditApiScriptsPrivate::RefreshCallers(*Script);
}

#undef LOCTEXT_NAMESPACE
