// Copyright Epic Games, Inc. All Rights Reserved.

#include "Diff/NiagaraDiffLibrary.h"

#include "Diff/NiagaraDiffAssetLoading.h"
#include "Diff/NiagaraDiffTypes.h"
#include "Diff/NiagaraScriptDiffer.h"
#include "Diff/NiagaraSystemDiffer.h"
#include "Diff/SNiagaraScriptDiff.h"
#include "Diff/SNiagaraSystemDiff.h"
#include "NiagaraScript.h"
#include "NiagaraSystem.h"
#include "UObject/SoftObjectPath.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraDiffLibrary)

FString UNiagaraDiffLibrary::DiffSystems(UNiagaraSystem* OldSystem, UNiagaraSystem* NewSystem, bool bIncludeCosmetic)
{
	if (OldSystem == nullptr || NewSystem == nullptr)
	{
		return FString();
	}
	const TSharedRef<FNiagaraDiffEntry> Root = UE::Niagara::Diff::DiffSystems(*OldSystem, *NewSystem);
	return UE::Niagara::Diff::BuildTextReport(*Root, TEXT("system"), OldSystem->GetPathName(), NewSystem->GetPathName(), bIncludeCosmetic);
}

FString UNiagaraDiffLibrary::DiffSystemAgainstFile(const FString& OldFilePath, UNiagaraSystem* System, bool bIncludeCosmetic)
{
	if (System == nullptr)
	{
		return FString();
	}

	UNiagaraSystem* OldSystem = UE::Niagara::Diff::LoadSystemFromFile(OldFilePath);
	if (OldSystem == nullptr)
	{
		return FString();
	}

	const TSharedRef<FNiagaraDiffEntry> Root = UE::Niagara::Diff::DiffSystems(*OldSystem, *System);
	return UE::Niagara::Diff::BuildTextReport(*Root, TEXT("system"), OldFilePath, System->GetPathName(), bIncludeCosmetic);
}

FString UNiagaraDiffLibrary::DiffSystemAgainstSaved(UNiagaraSystem* System, bool bIncludeCosmetic)
{
	if (System == nullptr)
	{
		return FString();
	}

	UNiagaraSystem* SavedSystem = UE::Niagara::Diff::LoadSystemCopy(FSoftObjectPath(System));
	if (SavedSystem == nullptr)
	{
		return FString();
	}

	const TSharedRef<FNiagaraDiffEntry> Root = UE::Niagara::Diff::DiffSystems(*SavedSystem, *System);
	return UE::Niagara::Diff::BuildTextReport(*Root, TEXT("system"), FString::Printf(TEXT("%s (saved)"), *System->GetPathName()), System->GetPathName(), bIncludeCosmetic);
}

FString UNiagaraDiffLibrary::DiffScripts(UNiagaraScript* OldScript, UNiagaraScript* NewScript, bool bIncludeCosmetic)
{
	if (OldScript == nullptr || NewScript == nullptr)
	{
		return FString();
	}
	const TSharedRef<FNiagaraDiffEntry> Root = UE::Niagara::Diff::DiffScripts(*OldScript, *NewScript);
	return UE::Niagara::Diff::BuildTextReport(*Root, TEXT("script"), OldScript->GetPathName(), NewScript->GetPathName(), bIncludeCosmetic);
}

FString UNiagaraDiffLibrary::DiffScriptAgainstFile(const FString& OldFilePath, UNiagaraScript* Script, bool bIncludeCosmetic)
{
	if (Script == nullptr)
	{
		return FString();
	}
	UNiagaraScript* OldScript = UE::Niagara::Diff::LoadScriptFromFile(OldFilePath);
	if (OldScript == nullptr)
	{
		return FString();
	}
	const TSharedRef<FNiagaraDiffEntry> Root = UE::Niagara::Diff::DiffScripts(*OldScript, *Script);
	return UE::Niagara::Diff::BuildTextReport(*Root, TEXT("script"), OldFilePath, Script->GetPathName(), bIncludeCosmetic);
}

FString UNiagaraDiffLibrary::DiffScriptAgainstSaved(UNiagaraScript* Script, bool bIncludeCosmetic)
{
	if (Script == nullptr)
	{
		return FString();
	}
	UNiagaraScript* SavedScript = UE::Niagara::Diff::LoadScriptCopy(FSoftObjectPath(Script));
	if (SavedScript == nullptr)
	{
		return FString();
	}
	const TSharedRef<FNiagaraDiffEntry> Root = UE::Niagara::Diff::DiffScripts(*SavedScript, *Script);
	return UE::Niagara::Diff::BuildTextReport(*Root, TEXT("script"), FString::Printf(TEXT("%s (saved)"), *Script->GetPathName()), Script->GetPathName(), bIncludeCosmetic);
}

FString UNiagaraDiffLibrary::DiffScriptVersions(UNiagaraScript* Script, const FString& OldVersion, const FString& NewVersion, bool bIncludeCosmetic)
{
	if (Script == nullptr)
	{
		return FString();
	}
	const TOptional<FNiagaraAssetVersion> OldVersionData = UE::Niagara::Diff::FindScriptVersion(*Script, OldVersion);
	const TOptional<FNiagaraAssetVersion> NewVersionData = UE::Niagara::Diff::FindScriptVersion(*Script, NewVersion);
	if (!OldVersionData.IsSet() || !NewVersionData.IsSet())
	{
		return FString();
	}
	const TSharedRef<FNiagaraDiffEntry> Root = UE::Niagara::Diff::DiffScriptVersions(*Script, OldVersionData->VersionGuid, *Script, NewVersionData->VersionGuid);
	return UE::Niagara::Diff::BuildTextReport(*Root, TEXT("script"), FString::Printf(TEXT("%s (version %s)"), *Script->GetPathName(), *OldVersion), FString::Printf(TEXT("%s (version %s)"), *Script->GetPathName(), *NewVersion), bIncludeCosmetic);
}

bool UNiagaraDiffLibrary::OpenDiffWindow(UNiagaraSystem* OldSystem, UNiagaraSystem* NewSystem)
{
	if (OldSystem == nullptr || NewSystem == nullptr)
	{
		return false;
	}
	SNiagaraSystemDiff::OpenDiffWindow(*OldSystem, *NewSystem, FRevisionInfo::InvalidRevision(), FRevisionInfo::InvalidRevision());
	return true;
}

bool UNiagaraDiffLibrary::OpenScriptDiffWindow(UNiagaraScript* OldScript, UNiagaraScript* NewScript)
{
	if (OldScript == nullptr || NewScript == nullptr)
	{
		return false;
	}
	SNiagaraScriptDiff::OpenDiffWindow(*OldScript, *NewScript, FRevisionInfo::InvalidRevision(), FRevisionInfo::InvalidRevision());
	return true;
}

bool UNiagaraDiffLibrary::OpenScriptVersionDiffWindow(UNiagaraScript* Script, const FString& OldVersion, const FString& NewVersion)
{
	if (Script == nullptr)
	{
		return false;
	}
	const TOptional<FNiagaraAssetVersion> OldVersionData = UE::Niagara::Diff::FindScriptVersion(*Script, OldVersion);
	const TOptional<FNiagaraAssetVersion> NewVersionData = UE::Niagara::Diff::FindScriptVersion(*Script, NewVersion);
	if (!OldVersionData.IsSet() || !NewVersionData.IsSet())
	{
		return false;
	}
	SNiagaraScriptDiff::OpenVersionDiff(*Script, OldVersionData->VersionGuid, NewVersionData->VersionGuid);
	return true;
}
