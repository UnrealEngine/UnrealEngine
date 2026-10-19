// Copyright Epic Games, Inc. All Rights Reserved.

#include "Diff/NiagaraDiffCommandlet.h"

#include "Diff/NiagaraDiffAssetLoading.h"
#include "Diff/NiagaraDiffTests.h"
#include "Diff/NiagaraSystemDiffer.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "NiagaraEditorModule.h"
#include "NiagaraSystem.h"
#include "UObject/SoftObjectPath.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraDiffCommandlet)

namespace NiagaraDiffCommandletPrivate
{
	UNiagaraSystem* LoadSystem(const FString& PathOrFile)
	{
		if (PathOrFile.EndsWith(FPackageName::GetAssetPackageExtension()))
		{
			return UE::Niagara::Diff::LoadSystemFromFile(PathOrFile);
		}
		return LoadObject<UNiagaraSystem>(nullptr, *PathOrFile);
	}
}

int32 UNiagaraDiffCommandlet::Main(const FString& Params)
{
	using namespace UE::Niagara::Diff;

	ON_SCOPE_EXIT
	{
		Tests::ShutdownHeadlessSlate();
	};

	const bool bIncludeCosmetic = FParse::Param(*Params, TEXT("Cosmetic"));

	if (FParse::Param(*Params, TEXT("SelfTest")))
	{
		FString PackagePath = TEXT("/Game");
		FParse::Value(*Params, TEXT("Path="), PackagePath);
		int32 MaxSystems = INDEX_NONE;
		FParse::Value(*Params, TEXT("Max="), MaxSystems);
		return Tests::RunSelfTests(PackagePath, MaxSystems, FParse::Param(*Params, TEXT("WithViewModel"))) == 0 ? 0 : 1;
	}

	if (FParse::Param(*Params, TEXT("CreateTestContent")))
	{
		FString PackagePath = TEXT("/Game/_AIGen/Diff");
		FParse::Value(*Params, TEXT("Path="), PackagePath);
		return Tests::CreateTestContent(PackagePath) ? 0 : 1;
	}

	if (FParse::Param(*Params, TEXT("ReadOnlyTest")))
	{
		int32 NumFailed = 0;
		NumFailed += Tests::RunReadOnlyTests(FSoftObjectPath(TEXT("/Niagara/DefaultAssets/Templates/Systems/SimpleExplosion.SimpleExplosion")));
		NumFailed += Tests::RunReadOnlyTests(FSoftObjectPath(TEXT("/Niagara/DefaultAssets/Templates/Systems/FountainLightweight.FountainLightweight")));
		return NumFailed == 0 ? 0 : 1;
	}

	if (FParse::Param(*Params, TEXT("MutationTest")))
	{
		FString SystemPath;
		if (FParse::Value(*Params, TEXT("System="), SystemPath))
		{
			return Tests::RunMutationTests(FSoftObjectPath(SystemPath)) == 0 ? 0 : 1;
		}

		int32 NumFailed = Tests::RunUnitTests();
		NumFailed += Tests::RunMutationTests(FSoftObjectPath(TEXT("/Niagara/DefaultAssets/Templates/Systems/SimpleExplosion.SimpleExplosion")));
		NumFailed += Tests::RunMutationTests(FSoftObjectPath(TEXT("/Niagara/DefaultAssets/Templates/Systems/FountainLightweight.FountainLightweight")));
		return NumFailed == 0 ? 0 : 1;
	}

	FString OldPath;
	FString NewPath;
	if (!FParse::Value(*Params, TEXT("Old="), OldPath) || !FParse::Value(*Params, TEXT("New="), NewPath))
	{
		UE_LOGF(LogNiagaraEditor, Error, "Usage: -run=NiagaraDiff -Old=<ObjectPath|File> -New=<ObjectPath|File> [-Cosmetic] [-Out=<File>] | -SelfTest [-Path=] [-Max=] [-WithViewModel] | -MutationTest [-System=] | -CreateTestContent [-Path=]");
		return 1;
	}

	UNiagaraSystem* OldSystem = NiagaraDiffCommandletPrivate::LoadSystem(OldPath);
	UNiagaraSystem* NewSystem = NiagaraDiffCommandletPrivate::LoadSystem(NewPath);
	if (OldSystem == nullptr || NewSystem == nullptr)
	{
		UE_LOGF(LogNiagaraEditor, Error, "Failed to load '%ls' or '%ls'", *OldPath, *NewPath);
		return 1;
	}

	const TSharedRef<FNiagaraDiffEntry> Root = DiffSystems(*OldSystem, *NewSystem);
	UE_LOGF(LogNiagaraEditor, Display, "%d difference(s), %d including cosmetic", Root->CountDifferences(false), Root->CountDifferences(true));
	Root->DumpToLog(bIncludeCosmetic);

	FString OutFile;
	if (FParse::Value(*Params, TEXT("Out="), OutFile))
	{
		if (!FFileHelper::SaveStringToFile(BuildTextReport(*Root, OldPath, NewPath, bIncludeCosmetic), *OutFile))
		{
			UE_LOGF(LogNiagaraEditor, Error, "Failed to write '%ls'", *OutFile);
			return 1;
		}
		UE_LOGF(LogNiagaraEditor, Display, "Wrote text report to '%ls'", *OutFile);
	}
	return 0;
}
