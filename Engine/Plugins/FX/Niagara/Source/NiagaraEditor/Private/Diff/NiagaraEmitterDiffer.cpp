// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Diff/NiagaraEmitterDiffer.h"

#include "Diff/NiagaraDiffUtilities.h"
#include "Diff/NiagaraSystemDiffer.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemEditorData.h"
#include "NiagaraSystemFactoryNew.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "NiagaraEmitterDiffer"

namespace NiagaraEmitterDifferPrivate
{
	using namespace UE::Niagara::Diff;

	FNiagaraDiffEntry& AddAssetEntry(const UNiagaraEmitter& OldEmitter, const UNiagaraEmitter& NewEmitter, FNiagaraDiffEntry& Root)
	{
		const TSharedRef<FNiagaraDiffEntry> AssetEntry = MakeShared<FNiagaraDiffEntry>(ENiagaraDiffKind::Container, ENiagaraDiffCategory::Property, LOCTEXT("EmitterAssetProperties", "Emitter Asset Properties"));
		if (OldEmitter.IsVersioningEnabled() != NewEmitter.IsVersioningEnabled())
		{
			AssetEntry->AddChange(ENiagaraDiffCategory::Property, LOCTEXT("VersioningLabel", "Versioning Enabled"), BoolToText(OldEmitter.IsVersioningEnabled()), BoolToText(NewEmitter.IsVersioningEnabled()));
		}
		DiffObjects(&OldEmitter, &NewEmitter, {}, *AssetEntry);
		Root.Children.Insert(AssetEntry, 0);
		return *AssetEntry;
	}

	/** Both handles get the new emitter's name so the system differ pairs them. */
	FName GetHandleName(const UNiagaraEmitter& NewEmitter)
	{
		return FName(*NewEmitter.GetUniqueEmitterName());
	}

	/** The placeholder systems themselves aren't part of the emitter, so only the emitter entries are kept. */
	void RemoveSystemEntries(FNiagaraDiffEntry& Root)
	{
		Root.Children.RemoveAll([](const TSharedRef<FNiagaraDiffEntry>& Child) { return Child->Category != ENiagaraDiffCategory::Emitter; });
	}

	/** Appends the differences inside the emitter, without the emitter level, for reports that list several versions. */
	void AppendVersionDiff(UNiagaraEmitter& OldEmitter, const FNiagaraAssetVersion& OldVersion, UNiagaraEmitter& NewEmitter, const FNiagaraAssetVersion& NewVersion, FNiagaraDiffEntry& Parent)
	{
		const FName HandleName = GetHandleName(NewEmitter);
		UNiagaraSystem* OldSystem = MakeEmitterDiffSystem(OldEmitter, OldVersion.VersionGuid, HandleName);
		UNiagaraSystem* NewSystem = MakeEmitterDiffSystem(NewEmitter, NewVersion.VersionGuid, HandleName);
		const TSharedRef<FNiagaraDiffEntry> SystemRoot = DiffSystems(*OldSystem, *NewSystem);
		for (const TSharedRef<FNiagaraDiffEntry>& Child : SystemRoot->Children)
		{
			if (Child->Category == ENiagaraDiffCategory::Emitter)
			{
				for (const TSharedRef<FNiagaraDiffEntry>& EmitterChild : Child->Children)
				{
					Parent.AddChild(EmitterChild);
				}
			}
		}
	}

	FText GetVersionText(const FNiagaraAssetVersion& Version)
	{
		return FText::Format(LOCTEXT("VersionFormat", "Version {0}"), FText::FromString(GetAssetVersionText(Version)));
	}
}

namespace UE::Niagara::Diff
{
	UNiagaraSystem* MakeEmitterDiffSystem(UNiagaraEmitter& Emitter, const FGuid& VersionGuid, FName HandleName)
	{
		// A temp package, so diff windows show it as it is rather than copying it again.
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NiagaraDiff/%s_%s"), *Emitter.GetName(), *FGuid::NewGuid().ToString()));
		UNiagaraSystem* System = NewObject<UNiagaraSystem>(Package, Emitter.GetFName(), RF_Transient);
		// The stack view models expect every system script to have its output node, as the emitter editor's placeholder does.
		UNiagaraSystemFactoryNew::InitializeSystem(System, true);
		CastChecked<UNiagaraSystemEditorData>(System->GetEditorData())->SetOwningSystemIsPlaceholder(true, *System);
		System->DuplicateEmitterHandle(FNiagaraEmitterHandle(Emitter, VersionGuid), HandleName);
		return System;
	}

	TSharedRef<FNiagaraDiffEntry> DiffEmitterDiffSystems(UNiagaraSystem& OldSystem, const UNiagaraEmitter& OldEmitter, UNiagaraSystem& NewSystem, const UNiagaraEmitter& NewEmitter)
	{
		using namespace NiagaraEmitterDifferPrivate;

		TSharedRef<FNiagaraDiffEntry> Root = DiffSystems(OldSystem, NewSystem);
		RemoveSystemEntries(*Root);
		if (&OldEmitter != &NewEmitter)
		{
			AddAssetEntry(OldEmitter, NewEmitter, *Root);
		}
		Root->PruneEmptyContainers();
		return Root;
	}

	TSharedRef<FNiagaraDiffEntry> DiffEmitterVersions(UNiagaraEmitter& OldEmitter, const FGuid& OldVersionGuid, UNiagaraEmitter& NewEmitter, const FGuid& NewVersionGuid)
	{
		const FName HandleName = NiagaraEmitterDifferPrivate::GetHandleName(NewEmitter);
		UNiagaraSystem* OldSystem = MakeEmitterDiffSystem(OldEmitter, OldVersionGuid, HandleName);
		UNiagaraSystem* NewSystem = MakeEmitterDiffSystem(NewEmitter, NewVersionGuid, HandleName);
		return DiffEmitterDiffSystems(*OldSystem, OldEmitter, *NewSystem, NewEmitter);
	}

	TSharedRef<FNiagaraDiffEntry> DiffEmitters(UNiagaraEmitter& OldEmitter, UNiagaraEmitter& NewEmitter)
	{
		using namespace NiagaraEmitterDifferPrivate;

		TSharedRef<FNiagaraDiffEntry> Root = MakeShared<FNiagaraDiffEntry>();
		FNiagaraDiffEntry& AssetEntry = AddAssetEntry(OldEmitter, NewEmitter, *Root);

		const TArray<FNiagaraAssetVersion> OldVersions = OldEmitter.GetAllAvailableVersions();
		const TArray<FNiagaraAssetVersion> NewVersions = NewEmitter.GetAllAvailableVersions();

		// One version each is paired regardless of id and needs no version level.
		if (OldVersions.Num() == 1 && NewVersions.Num() == 1)
		{
			if (GetAssetVersionText(OldVersions[0]) != GetAssetVersionText(NewVersions[0]))
			{
				AssetEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("VersionNumberLabel", "Version Number"), FText::FromString(GetAssetVersionText(OldVersions[0])), FText::FromString(GetAssetVersionText(NewVersions[0])));
			}
			AppendVersionDiff(OldEmitter, OldVersions[0], NewEmitter, NewVersions[0], *Root);
			Root->PruneEmptyContainers();
			return Root;
		}

		const FString OldExposed = GetAssetVersionText(OldEmitter.GetExposedVersion());
		const FString NewExposed = GetAssetVersionText(NewEmitter.GetExposedVersion());
		if (OldExposed != NewExposed)
		{
			AssetEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("ExposedVersionLabel", "Exposed Version"), FText::FromString(OldExposed), FText::FromString(NewExposed));
		}

		const FMatchResult Match = MatchAssetVersions(OldVersions, NewVersions);
		for (const TPair<int32, int32>& Pair : Match.Matched)
		{
			const FNiagaraAssetVersion& OldVersion = OldVersions[Pair.Key];
			const FNiagaraAssetVersion& NewVersion = NewVersions[Pair.Value];
			FNiagaraDiffEntry& VersionEntry = Root->AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::ScriptVersion, GetVersionText(NewVersion));
			if (GetAssetVersionText(OldVersion) != GetAssetVersionText(NewVersion))
			{
				VersionEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("VersionNumberLabel", "Version Number"), FText::FromString(GetAssetVersionText(OldVersion)), FText::FromString(GetAssetVersionText(NewVersion)));
			}
			AppendVersionDiff(OldEmitter, OldVersion, NewEmitter, NewVersion, VersionEntry);
		}
		for (const int32 NewIndex : Match.Added)
		{
			Root->AddChild(ENiagaraDiffKind::Added, ENiagaraDiffCategory::ScriptVersion, GetVersionText(NewVersions[NewIndex]));
		}
		for (const int32 OldIndex : Match.Removed)
		{
			Root->AddChild(ENiagaraDiffKind::Removed, ENiagaraDiffCategory::ScriptVersion, GetVersionText(OldVersions[OldIndex]));
		}
		Root->PruneEmptyContainers();
		return Root;
	}
}

#undef LOCTEXT_NAMESPACE
