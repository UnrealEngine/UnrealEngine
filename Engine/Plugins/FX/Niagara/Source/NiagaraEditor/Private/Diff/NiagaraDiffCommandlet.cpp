// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Diff/NiagaraDiffCommandlet.h"

#include "Diff/NiagaraDiffAssetLoading.h"
#include "Diff/NiagaraDiffTests.h"
#include "Diff/NiagaraDiffUtilities.h"
#include "Diff/NiagaraEmitterDiffer.h"
#include "Diff/NiagaraScriptDiffer.h"
#include "Diff/NiagaraSystemDiffer.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "NiagaraEditorModule.h"
#include "NiagaraEmitter.h"
#include "NiagaraScript.h"
#include "NiagaraSystem.h"
#include "UObject/SoftObjectPath.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraDiffCommandlet)

namespace NiagaraDiffCommandletPrivate
{
	UObject* LoadAsset(const FString& PathOrFile)
	{
		if (PathOrFile.EndsWith(FPackageName::GetAssetPackageExtension()))
		{
			return UE::Niagara::Diff::LoadAssetFromFile(PathOrFile, *UObject::StaticClass());
		}
		return LoadObject<UObject>(nullptr, *PathOrFile);
	}

	/** A version left out means the exposed one; when one can't be found the available versions are logged. */
	bool ResolveVersions(const FNiagaraVersionedObject& OldAsset, const FString& OldVersionText, const FNiagaraVersionedObject& NewAsset, const FString& NewVersionText, FNiagaraAssetVersion& OutOldVersion, FNiagaraAssetVersion& OutNewVersion)
	{
		using namespace UE::Niagara::Diff;

		const TOptional<FNiagaraAssetVersion> OldVersion = OldVersionText.IsEmpty() ? OldAsset.GetExposedVersion() : FindAssetVersion(OldAsset, OldVersionText);
		const TOptional<FNiagaraAssetVersion> NewVersion = NewVersionText.IsEmpty() ? NewAsset.GetExposedVersion() : FindAssetVersion(NewAsset, NewVersionText);
		if (!OldVersion.IsSet() || !NewVersion.IsSet())
		{
			TArray<FString> AvailableVersions;
			for (const FNiagaraAssetVersion& Version : (OldVersion.IsSet() ? NewAsset : OldAsset).GetAllAvailableVersions())
			{
				AvailableVersions.Add(GetAssetVersionText(Version));
			}
			UE_LOGF(LogNiagaraEditor, Error, "Version '%ls' or '%ls' not found; available: %ls", *OldVersionText, *NewVersionText, *FString::Join(AvailableVersions, TEXT(", ")));
			return false;
		}
		OutOldVersion = OldVersion.GetValue();
		OutNewVersion = NewVersion.GetValue();
		return true;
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

	if (FParse::Param(*Params, TEXT("ScriptSelfTest")))
	{
		FString PackagePath = TEXT("/Niagara");
		FParse::Value(*Params, TEXT("Path="), PackagePath);
		int32 MaxScripts = INDEX_NONE;
		FParse::Value(*Params, TEXT("Max="), MaxScripts);
		return Tests::RunScriptSelfTests(PackagePath, MaxScripts) == 0 ? 0 : 1;
	}

	if (FParse::Param(*Params, TEXT("EmitterSelfTest")))
	{
		FString PackagePath = TEXT("/Niagara");
		FParse::Value(*Params, TEXT("Path="), PackagePath);
		int32 MaxEmitters = INDEX_NONE;
		FParse::Value(*Params, TEXT("Max="), MaxEmitters);
		return Tests::RunEmitterSelfTests(PackagePath, MaxEmitters) == 0 ? 0 : 1;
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

	if (FParse::Param(*Params, TEXT("MergeTest")))
	{
		FString SystemPath;
		if (FParse::Value(*Params, TEXT("System="), SystemPath))
		{
			return Tests::RunMergeTests(FSoftObjectPath(SystemPath)) == 0 ? 0 : 1;
		}
		int32 NumFailed = Tests::RunMergeTests(FSoftObjectPath(TEXT("/Niagara/DefaultAssets/Templates/Systems/SimpleExplosion.SimpleExplosion")));
		NumFailed += Tests::RunMergeTests(FSoftObjectPath(TEXT("/Niagara/DefaultAssets/Templates/Systems/FountainLightweight.FountainLightweight")));
		return NumFailed == 0 ? 0 : 1;
	}

	if (FParse::Param(*Params, TEXT("TakeAllTest")))
	{
		FString OldPath;
		FString NewPath;
		if (!FParse::Value(*Params, TEXT("Old="), OldPath) || !FParse::Value(*Params, TEXT("New="), NewPath))
		{
			UE_LOGF(LogNiagaraEditor, Error, "Usage: -run=NiagaraDiff -TakeAllTest -Old=<ObjectPath> -New=<ObjectPath>");
			return 1;
		}
		return Tests::RunTakeAllTests(FSoftObjectPath(OldPath), FSoftObjectPath(NewPath)) == 0 ? 0 : 1;
	}

	if (FParse::Param(*Params, TEXT("MutationTest")))
	{
		FString SystemPath;
		if (FParse::Value(*Params, TEXT("System="), SystemPath))
		{
			return Tests::RunMutationTests(FSoftObjectPath(SystemPath)) == 0 ? 0 : 1;
		}
		FString ScriptPath;
		if (FParse::Value(*Params, TEXT("Script="), ScriptPath))
		{
			return Tests::RunScriptMutationTests(FSoftObjectPath(ScriptPath)) == 0 ? 0 : 1;
		}
		FString EmitterPath;
		if (FParse::Value(*Params, TEXT("Emitter="), EmitterPath))
		{
			return Tests::RunEmitterMutationTests(FSoftObjectPath(EmitterPath)) == 0 ? 0 : 1;
		}

		int32 NumFailed = Tests::RunUnitTests();
		NumFailed += Tests::RunMutationTests(FSoftObjectPath(TEXT("/Niagara/DefaultAssets/Templates/Systems/SimpleExplosion.SimpleExplosion")));
		NumFailed += Tests::RunMutationTests(FSoftObjectPath(TEXT("/Niagara/DefaultAssets/Templates/Systems/FountainLightweight.FountainLightweight")));
		NumFailed += Tests::RunScriptMutationTests(FSoftObjectPath(TEXT("/Niagara/Modules/Update/Color/ScaleColor.ScaleColor")));
		NumFailed += Tests::RunEmitterMutationTests(FSoftObjectPath(TEXT("/Niagara/DefaultAssets/Templates/Emitters/Fountain.Fountain")));
		return NumFailed == 0 ? 0 : 1;
	}

	FString OldPath;
	FString NewPath;
	FString OldVersionText;
	FString NewVersionText;
	const bool bHasOldVersion = FParse::Value(*Params, TEXT("OldVersion="), OldVersionText);
	const bool bHasNewVersion = FParse::Value(*Params, TEXT("NewVersion="), NewVersionText);
	const bool bHasVersions = bHasOldVersion || bHasNewVersion;
	const bool bHasNewPath = FParse::Value(*Params, TEXT("New="), NewPath);
	if (!FParse::Value(*Params, TEXT("Old="), OldPath) || (!bHasNewPath && !bHasVersions))
	{
		UE_LOGF(LogNiagaraEditor, Error, "Usage: -run=NiagaraDiff -Old=<ObjectPath|File> [-New=<ObjectPath|File>] [-OldVersion=1.0] [-NewVersion=1.1] [-Cosmetic] [-Out=<File>] | -SelfTest [-Path=] [-Max=] [-WithViewModel] | -ScriptSelfTest [-Path=] [-Max=] | -EmitterSelfTest [-Path=] [-Max=] | -MutationTest [-System=] [-Script=] [-Emitter=] | -MergeTest [-System=] | -TakeAllTest -Old=<ObjectPath> -New=<ObjectPath> | -CreateTestContent [-Path=]");
		return 1;
	}

	UObject* OldAsset = NiagaraDiffCommandletPrivate::LoadAsset(OldPath);
	// Comparing versions of one script or emitter needs no second copy.
	UObject* NewAsset = bHasNewPath ? NiagaraDiffCommandletPrivate::LoadAsset(NewPath) : OldAsset;
	if (!bHasNewPath)
	{
		NewPath = OldPath;
	}
	TSharedPtr<FNiagaraDiffEntry> Root;
	const TCHAR* AssetKind = nullptr;
	if (Cast<UNiagaraSystem>(OldAsset) && Cast<UNiagaraSystem>(NewAsset))
	{
		if (bHasVersions)
		{
			UE_LOGF(LogNiagaraEditor, Error, "-OldVersion and -NewVersion only apply to scripts and emitters; '%ls' is a system", *OldPath);
			return 1;
		}
		Root = DiffSystems(*CastChecked<UNiagaraSystem>(OldAsset), *CastChecked<UNiagaraSystem>(NewAsset));
		AssetKind = TEXT("system");
	}
	else if (Cast<UNiagaraScript>(OldAsset) && Cast<UNiagaraScript>(NewAsset))
	{
		UNiagaraScript& OldScript = *CastChecked<UNiagaraScript>(OldAsset);
		UNiagaraScript& NewScript = *CastChecked<UNiagaraScript>(NewAsset);
		AssetKind = TEXT("script");
		if (!bHasVersions)
		{
			Root = DiffScripts(OldScript, NewScript);
		}
		else
		{
			FNiagaraAssetVersion OldVersion;
			FNiagaraAssetVersion NewVersion;
			if (!NiagaraDiffCommandletPrivate::ResolveVersions(OldScript, OldVersionText, NewScript, NewVersionText, OldVersion, NewVersion))
			{
				return 1;
			}
			Root = DiffScriptVersions(OldScript, OldVersion.VersionGuid, NewScript, NewVersion.VersionGuid);
			OldPath += FString::Printf(TEXT(" (version %s)"), *GetAssetVersionText(OldVersion));
			NewPath += FString::Printf(TEXT(" (version %s)"), *GetAssetVersionText(NewVersion));
		}
	}
	else if (Cast<UNiagaraEmitter>(OldAsset) && Cast<UNiagaraEmitter>(NewAsset))
	{
		UNiagaraEmitter& OldEmitter = *CastChecked<UNiagaraEmitter>(OldAsset);
		UNiagaraEmitter& NewEmitter = *CastChecked<UNiagaraEmitter>(NewAsset);
		AssetKind = TEXT("emitter");
		if (!bHasVersions)
		{
			Root = DiffEmitters(OldEmitter, NewEmitter);
		}
		else
		{
			FNiagaraAssetVersion OldVersion;
			FNiagaraAssetVersion NewVersion;
			if (!NiagaraDiffCommandletPrivate::ResolveVersions(OldEmitter, OldVersionText, NewEmitter, NewVersionText, OldVersion, NewVersion))
			{
				return 1;
			}
			Root = DiffEmitterVersions(OldEmitter, OldVersion.VersionGuid, NewEmitter, NewVersion.VersionGuid);
			OldPath += FString::Printf(TEXT(" (version %s)"), *GetAssetVersionText(OldVersion));
			NewPath += FString::Printf(TEXT(" (version %s)"), *GetAssetVersionText(NewVersion));
		}
	}
	else
	{
		UE_LOGF(LogNiagaraEditor, Error, "'%ls' and '%ls' must both load as Niagara systems, emitters or scripts", *OldPath, *NewPath);
		return 1;
	}

	UE_LOGF(LogNiagaraEditor, Display, "%d difference(s), %d including cosmetic", Root->CountDifferences(false), Root->CountDifferences(true));
	Root->DumpToLog(bIncludeCosmetic);

	FString OutFile;
	if (FParse::Value(*Params, TEXT("Out="), OutFile))
	{
		if (!FFileHelper::SaveStringToFile(BuildTextReport(*Root, AssetKind, OldPath, NewPath, bIncludeCosmetic), *OutFile))
		{
			UE_LOGF(LogNiagaraEditor, Error, "Failed to write '%ls'", *OutFile);
			return 1;
		}
		UE_LOGF(LogNiagaraEditor, Display, "Wrote text report to '%ls'", *OutFile);
	}
	return 0;
}
