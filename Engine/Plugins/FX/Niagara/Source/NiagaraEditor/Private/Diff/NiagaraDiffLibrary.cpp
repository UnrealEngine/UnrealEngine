// Copyright Epic Games, Inc. All Rights Reserved.

#include "Diff/NiagaraDiffLibrary.h"

#include "Diff/NiagaraDiffAssetLoading.h"
#include "Diff/NiagaraDiffTypes.h"
#include "Diff/NiagaraSystemDiffer.h"
#include "Diff/SNiagaraSystemDiff.h"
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
	return UE::Niagara::Diff::BuildTextReport(*Root, OldSystem->GetPathName(), NewSystem->GetPathName(), bIncludeCosmetic);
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
	return UE::Niagara::Diff::BuildTextReport(*Root, OldFilePath, System->GetPathName(), bIncludeCosmetic);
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
	return UE::Niagara::Diff::BuildTextReport(*Root, FString::Printf(TEXT("%s (saved)"), *System->GetPathName()), System->GetPathName(), bIncludeCosmetic);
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
