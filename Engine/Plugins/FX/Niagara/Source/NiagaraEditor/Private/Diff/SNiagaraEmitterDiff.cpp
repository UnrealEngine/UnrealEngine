// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Diff/SNiagaraEmitterDiff.h"

#include "Diff/NiagaraDiffAssetLoading.h"
#include "Diff/NiagaraDiffUtilities.h"
#include "Diff/NiagaraDiffWindowUtilities.h"
#include "Diff/NiagaraEmitterDiffer.h"
#include "Diff/SNiagaraDiffVersionPicker.h"
#include "Diff/SNiagaraSystemDiff.h"
#include "NiagaraEmitter.h"
#include "NiagaraSystem.h"
#include "UObject/SoftObjectPath.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SNiagaraEmitterDiff"

void SNiagaraEmitterDiff::Construct(const FArguments& InArgs)
{
	OldEmitter = InArgs._OldEmitter;
	NewEmitter = InArgs._NewEmitter;
	check(OldEmitter && NewEmitter);
	OldLabel = InArgs._OldLabel;
	NewLabel = InArgs._NewLabel;

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(4.0f)
		[
			SNew(SHorizontalBox).Visibility(this, &SNiagaraEmitterDiff::GetVersionPickersVisibility)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 6.0f, 0.0f)
			[
				SNew(STextBlock).Text(LOCTEXT("OldVersion", "Old version"))
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SAssignNew(OldVersionPicker, SNiagaraDiffVersionPicker)
				.Versions(OldEmitter->GetAllAvailableVersions())
				.ExposedVersion(OldEmitter->GetExposedVersion().VersionGuid)
				.InitialVersion(InArgs._OldVersion)
				.OnVersionPicked(this, &SNiagaraEmitterDiff::OnVersionPicked)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(16.0f, 0.0f, 6.0f, 0.0f)
			[
				SNew(STextBlock).Text(LOCTEXT("NewVersion", "New version"))
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SAssignNew(NewVersionPicker, SNiagaraDiffVersionPicker)
				.Versions(NewEmitter->GetAllAvailableVersions())
				.ExposedVersion(NewEmitter->GetExposedVersion().VersionGuid)
				.InitialVersion(InArgs._NewVersion)
				.OnVersionPicked(this, &SNiagaraEmitterDiff::OnVersionPicked)
			]
		]
		+ SVerticalBox::Slot().FillHeight(1.0f)
		[
			SAssignNew(SystemDiffContainer, SBox)
		]
	];

	Rebuild();
}

void SNiagaraEmitterDiff::Rebuild()
{
	using namespace UE::Niagara::Diff;

	// Both handles get the new emitter's name so the system differ pairs them.
	const FName HandleName(*NewEmitter->GetUniqueEmitterName());
	OldDiffSystem = MakeEmitterDiffSystem(*OldEmitter, OldVersionPicker->GetVersion(), HandleName);
	NewDiffSystem = MakeEmitterDiffSystem(*NewEmitter, NewVersionPicker->GetVersion(), HandleName);
	const TSharedRef<FNiagaraDiffEntry> Root = DiffEmitterDiffSystems(*OldDiffSystem, *OldEmitter, *NewDiffSystem, *NewEmitter);

	SystemDiffContainer->SetContent(
		SAssignNew(SystemDiff, SNiagaraSystemDiff)
		.OldSystem(OldDiffSystem)
		.NewSystem(NewDiffSystem)
		.Root(Root.ToSharedPtr())
		.OldLabel(GetSideLabel(true))
		.NewLabel(GetSideLabel(false))
		.AssetKind(TEXT("emitter")));
}

void SNiagaraEmitterDiff::OnVersionPicked(const FGuid& Version)
{
	Rebuild();
}

EVisibility SNiagaraEmitterDiff::GetVersionPickersVisibility() const
{
	return OldEmitter->GetAllAvailableVersions().Num() > 1 || NewEmitter->GetAllAvailableVersions().Num() > 1 ? EVisibility::Visible : EVisibility::Collapsed;
}

FText SNiagaraEmitterDiff::GetSideLabel(bool bIsOldSide) const
{
	const UNiagaraEmitter& Emitter = bIsOldSide ? *OldEmitter : *NewEmitter;
	const FText& Label = bIsOldSide ? OldLabel : NewLabel;
	if (Emitter.GetAllAvailableVersions().Num() < 2)
	{
		return Label;
	}
	const FNiagaraAssetVersion* Version = Emitter.FindVersionData((bIsOldSide ? OldVersionPicker : NewVersionPicker)->GetVersion());
	return Version ? FText::Format(LOCTEXT("VersionedLabelFormat", "{0}, version {1}"), Label, FText::FromString(UE::Niagara::Diff::GetAssetVersionText(*Version))) : Label;
}

void SNiagaraEmitterDiff::OpenWindow(UNiagaraEmitter& InOldEmitter, UNiagaraEmitter& InNewEmitter, const FText& InOldLabel, const FText& InNewLabel, const FGuid& OldVersion, const FGuid& NewVersion)
{
	const FText WindowTitle = FText::Format(LOCTEXT("WindowTitle", "{0} - Niagara Emitter Diff"), InNewLabel);
	const TSharedRef<SWindow> Window = SNew(SWindow).Title(WindowTitle).ClientSize(FVector2f(1600.0f, 900.0f));
	Window->SetContent(SNew(SNiagaraEmitterDiff).OldEmitter(&InOldEmitter).NewEmitter(&InNewEmitter).OldLabel(InOldLabel).NewLabel(InNewLabel).OldVersion(OldVersion).NewVersion(NewVersion));
	UE::Niagara::Diff::ShowDiffWindow(Window);
}

void SNiagaraEmitterDiff::OpenDiffWindow(UNiagaraEmitter& InOldEmitter, UNiagaraEmitter& InNewEmitter, const FRevisionInfo& OldRevision, const FRevisionInfo& NewRevision)
{
	using namespace UE::Niagara::Diff;
	const FText RevisionFormat = LOCTEXT("RevisionLabelFormat", "{0} ({1})");
	OpenWindow(InOldEmitter, InNewEmitter, FText::Format(RevisionFormat, GetAssetDisplayText(InOldEmitter), GetRevisionText(OldRevision)), FText::Format(RevisionFormat, GetAssetDisplayText(InNewEmitter), GetRevisionText(NewRevision)), FGuid(), FGuid());
}

bool SNiagaraEmitterDiff::CanDiffAgainstSaved(const UNiagaraEmitter& Emitter)
{
	return UE::Niagara::Diff::CanDiffAgainstSaved(Emitter);
}

void SNiagaraEmitterDiff::OpenDiffAgainstSaved(UNiagaraEmitter& Emitter, UNiagaraEmitter& WorkingEmitter, const FGuid& Version)
{
	UNiagaraEmitter* SavedEmitter = CanDiffAgainstSaved(Emitter) ? UE::Niagara::Diff::LoadEmitterCopy(FSoftObjectPath(&Emitter)) : nullptr;
	if (SavedEmitter == nullptr)
	{
		return;
	}
	const FText EmitterName = FText::FromString(Emitter.GetName());
	OpenWindow(*SavedEmitter, WorkingEmitter, FText::Format(LOCTEXT("SavedLabelFormat", "{0} (saved)"), EmitterName), FText::Format(LOCTEXT("UnsavedLabelFormat", "{0} (unsaved changes)"), EmitterName), Version, Version);
}

void SNiagaraEmitterDiff::OpenVersionDiff(UNiagaraEmitter& Emitter, const FGuid& OldVersion, const FGuid& NewVersion)
{
	const FText EmitterName = FText::FromString(Emitter.GetName());
	OpenWindow(Emitter, Emitter, EmitterName, EmitterName, OldVersion, NewVersion);
}

void SNiagaraEmitterDiff::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(OldEmitter);
	Collector.AddReferencedObject(NewEmitter);
	Collector.AddReferencedObject(OldDiffSystem);
	Collector.AddReferencedObject(NewDiffSystem);
}

FString SNiagaraEmitterDiff::GetReferencerName() const
{
	return TEXT("SNiagaraEmitterDiff");
}

#undef LOCTEXT_NAMESPACE
