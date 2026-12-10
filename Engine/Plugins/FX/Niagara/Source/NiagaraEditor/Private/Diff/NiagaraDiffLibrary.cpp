// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Diff/NiagaraDiffLibrary.h"

#include "Diff/NiagaraDiffAssetLoading.h"
#include "Diff/NiagaraDiffTypes.h"
#include "Diff/NiagaraDiffUtilities.h"
#include "Diff/NiagaraEmitterDiffer.h"
#include "Diff/NiagaraScriptDiffer.h"
#include "Diff/NiagaraSystemDiffer.h"
#include "Diff/SNiagaraEmitterDiff.h"
#include "Diff/SNiagaraScriptDiff.h"
#include "Diff/SNiagaraSystemDiff.h"
#include "NiagaraEmitter.h"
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
	const TOptional<FNiagaraAssetVersion> OldVersionData = UE::Niagara::Diff::FindAssetVersion(*Script, OldVersion);
	const TOptional<FNiagaraAssetVersion> NewVersionData = UE::Niagara::Diff::FindAssetVersion(*Script, NewVersion);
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
	const TOptional<FNiagaraAssetVersion> OldVersionData = UE::Niagara::Diff::FindAssetVersion(*Script, OldVersion);
	const TOptional<FNiagaraAssetVersion> NewVersionData = UE::Niagara::Diff::FindAssetVersion(*Script, NewVersion);
	if (!OldVersionData.IsSet() || !NewVersionData.IsSet())
	{
		return false;
	}
	SNiagaraScriptDiff::OpenVersionDiff(*Script, OldVersionData->VersionGuid, NewVersionData->VersionGuid);
	return true;
}

FString UNiagaraDiffLibrary::DiffEmitters(UNiagaraEmitter* OldEmitter, UNiagaraEmitter* NewEmitter, bool bIncludeCosmetic)
{
	if (OldEmitter == nullptr || NewEmitter == nullptr)
	{
		return FString();
	}
	const TSharedRef<FNiagaraDiffEntry> Root = UE::Niagara::Diff::DiffEmitters(*OldEmitter, *NewEmitter);
	return UE::Niagara::Diff::BuildTextReport(*Root, TEXT("emitter"), OldEmitter->GetPathName(), NewEmitter->GetPathName(), bIncludeCosmetic);
}

FString UNiagaraDiffLibrary::DiffEmitterAgainstFile(const FString& OldFilePath, UNiagaraEmitter* Emitter, bool bIncludeCosmetic)
{
	if (Emitter == nullptr)
	{
		return FString();
	}
	UNiagaraEmitter* OldEmitter = UE::Niagara::Diff::LoadEmitterFromFile(OldFilePath);
	if (OldEmitter == nullptr)
	{
		return FString();
	}
	const TSharedRef<FNiagaraDiffEntry> Root = UE::Niagara::Diff::DiffEmitters(*OldEmitter, *Emitter);
	return UE::Niagara::Diff::BuildTextReport(*Root, TEXT("emitter"), OldFilePath, Emitter->GetPathName(), bIncludeCosmetic);
}

FString UNiagaraDiffLibrary::DiffEmitterAgainstSaved(UNiagaraEmitter* Emitter, bool bIncludeCosmetic)
{
	if (Emitter == nullptr)
	{
		return FString();
	}
	UNiagaraEmitter* SavedEmitter = UE::Niagara::Diff::LoadEmitterCopy(FSoftObjectPath(Emitter));
	if (SavedEmitter == nullptr)
	{
		return FString();
	}
	const TSharedRef<FNiagaraDiffEntry> Root = UE::Niagara::Diff::DiffEmitters(*SavedEmitter, *Emitter);
	return UE::Niagara::Diff::BuildTextReport(*Root, TEXT("emitter"), FString::Printf(TEXT("%s (saved)"), *Emitter->GetPathName()), Emitter->GetPathName(), bIncludeCosmetic);
}

FString UNiagaraDiffLibrary::DiffEmitterVersions(UNiagaraEmitter* Emitter, const FString& OldVersion, const FString& NewVersion, bool bIncludeCosmetic)
{
	if (Emitter == nullptr)
	{
		return FString();
	}
	const TOptional<FNiagaraAssetVersion> OldVersionData = UE::Niagara::Diff::FindAssetVersion(*Emitter, OldVersion);
	const TOptional<FNiagaraAssetVersion> NewVersionData = UE::Niagara::Diff::FindAssetVersion(*Emitter, NewVersion);
	if (!OldVersionData.IsSet() || !NewVersionData.IsSet())
	{
		return FString();
	}
	const TSharedRef<FNiagaraDiffEntry> Root = UE::Niagara::Diff::DiffEmitterVersions(*Emitter, OldVersionData->VersionGuid, *Emitter, NewVersionData->VersionGuid);
	return UE::Niagara::Diff::BuildTextReport(*Root, TEXT("emitter"), FString::Printf(TEXT("%s (version %s)"), *Emitter->GetPathName(), *OldVersion), FString::Printf(TEXT("%s (version %s)"), *Emitter->GetPathName(), *NewVersion), bIncludeCosmetic);
}

bool UNiagaraDiffLibrary::OpenEmitterDiffWindow(UNiagaraEmitter* OldEmitter, UNiagaraEmitter* NewEmitter)
{
	if (OldEmitter == nullptr || NewEmitter == nullptr)
	{
		return false;
	}
	SNiagaraEmitterDiff::OpenDiffWindow(*OldEmitter, *NewEmitter, FRevisionInfo::InvalidRevision(), FRevisionInfo::InvalidRevision());
	return true;
}

bool UNiagaraDiffLibrary::OpenEmitterVersionDiffWindow(UNiagaraEmitter* Emitter, const FString& OldVersion, const FString& NewVersion)
{
	if (Emitter == nullptr)
	{
		return false;
	}
	const TOptional<FNiagaraAssetVersion> OldVersionData = UE::Niagara::Diff::FindAssetVersion(*Emitter, OldVersion);
	const TOptional<FNiagaraAssetVersion> NewVersionData = UE::Niagara::Diff::FindAssetVersion(*Emitter, NewVersion);
	if (!OldVersionData.IsSet() || !NewVersionData.IsSet())
	{
		return false;
	}
	SNiagaraEmitterDiff::OpenVersionDiff(*Emitter, OldVersionData->VersionGuid, NewVersionData->VersionGuid);
	return true;
}
