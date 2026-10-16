// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraLightweightConverter.h"
#include "NiagaraLightweightConversionModule.h"
#include "NiagaraStandardConversionGraph.h"
#include "NiagaraStandardConversionMappings.h"

#include "EdGraph/EdGraph.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "NiagaraCommon.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterFactoryNew.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraOverviewNode.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraScriptSourceBase.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemEditorData.h"
#include "ScopedTransaction.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraSystemSelectionViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "NiagaraStandardConverter"

namespace NiagaraStandardConversion::Converter
{
	static void Notify(const FString& Message, bool bFailed)
	{
		if (!FSlateApplication::IsInitialized())
		{
			return;
		}
		FNotificationInfo Info(FText::FromString(Message));
		Info.ExpireDuration = 8.0f;
		Info.bUseSuccessFailIcons = bFailed;
		if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
		{
			// A constructed graph is not evidence of a successful compile or visual parity.
			Item->SetCompletionState(bFailed ? SNotificationItem::CS_Fail : SNotificationItem::CS_None);
		}
	}

	static void ReportFailure(const TArray<FString>& Errors)
	{
		for (const FString& Error : Errors)
		{
			UE_LOGF(LogNiagaraLightweightConversion, Error, "ConvertToStandard: %ls", *Error);
		}
		Notify(FString::Printf(TEXT("Cannot convert lightweight emitter to standard; source and system unchanged.\n%s\nSee Output Log for details."),
			Errors.IsEmpty() ? TEXT("Invalid source selection.") : *Errors[0]), true);
	}

	static bool IsSourceSelected(FNiagaraSystemViewModel& ViewModel, const FGuid& Id)
	{
		UNiagaraSystemSelectionViewModel* Selection = ViewModel.GetSelectionViewModel();
		return ViewModel.GetEditMode() == ENiagaraSystemViewModelEditMode::SystemAsset && Selection &&
			!Selection->GetSystemIsSelected() && Selection->GetSelectedEmitterHandleIds().Num() == 1 &&
			Selection->GetSelectedEmitterHandleIds()[0] == Id;
	}

	static FNiagaraEmitterHandle* FindHandle(UNiagaraSystem& System, const FGuid& Id)
	{
		for (int32 Index = 0; Index < System.GetNumEmitters(); ++Index)
		{
			if (System.GetEmitterHandle(Index).GetId() == Id)
			{
				return &System.GetEmitterHandle(Index);
			}
		}
		return nullptr;
	}

	static bool CopyEmitterSettings(UNiagaraStatelessEmitter& Source, FVersionedNiagaraEmitterData& Target, TArray<FString>& Errors)
	{
		const FBoolProperty* Deterministic = FindFProperty<FBoolProperty>(Source.GetClass(), TEXT("bDeterministic"));
		const FIntProperty* Seed = FindFProperty<FIntProperty>(Source.GetClass(), TEXT("RandomSeed"));
		const FStructProperty* Bounds = FindFProperty<FStructProperty>(Source.GetClass(), TEXT("FixedBounds"));
		const FStructProperty* TargetBounds = FindFProperty<FStructProperty>(FVersionedNiagaraEmitterData::StaticStruct(), TEXT("FixedBounds"));
		if (!Deterministic || !Seed || !Bounds || !TargetBounds || Bounds->Struct != TargetBounds->Struct)
		{
			Errors.Add(TEXT("Stateless emitter settings schema mismatch: bDeterministic, RandomSeed or FixedBounds cannot be copied."));
			return false;
		}
		// Stateless simulation is always local, irrespective of the dormant standard handle instance.
		Target.bLocalSpace = true;
		Target.bDeterminism = Deterministic->GetPropertyValue_InContainer(&Source);
		Target.RandomSeed = Seed->GetPropertyValue_InContainer(&Source);
		Target.FixedBounds = *Bounds->ContainerPtrToValuePtr<FBox>(&Source);
		Target.CalculateBoundsMode = ENiagaraEmitterCalculateBoundMode::Fixed;
		Target.Platforms = Source.GetPlatformSet();
		Target.ScalabilityOverrides = Source.GetScalabilityOverrides();
		return true;
	}
}

void FNiagaraLightweightConverter::ConvertToStandard(FNiagaraSystemViewModel& SystemViewModel, FGuid EmitterHandleId)
{
	using namespace NiagaraStandardConversion;
	using namespace NiagaraStandardConversion::Converter;
	TArray<FString> Errors;
	TArray<FString> Warnings;
	if (!IsSourceSelected(SystemViewModel, EmitterHandleId))
	{
		Errors.Add(TEXT("Convert to Standard requires exactly one selected lightweight emitter in a system asset editor."));
		ReportFailure(Errors);
		return;
	}
	UNiagaraSystem& System = SystemViewModel.GetSystem();
	FNiagaraEmitterHandle* SourceHandle = FindHandle(System, EmitterHandleId);
	if (!SourceHandle || SourceHandle->GetEmitterMode() != ENiagaraEmitterMode::Stateless || !SourceHandle->GetStatelessEmitter())
	{
		Errors.Add(TEXT("The selected source is no longer a lightweight emitter."));
		ReportFailure(Errors);
		return;
	}
	TStrongObjectPtr<UNiagaraStatelessEmitter> Source(SourceHandle->GetStatelessEmitter());
	const FName SourceName = SourceHandle->GetName();
	const bool bSourceEnabled = SourceHandle->GetIsEnabled();
	SourceHandle = nullptr;

	TSet<FName> Names;
	for (const FNiagaraEmitterHandle& Handle : System.GetEmitterHandles())
	{
		Names.Add(Handle.GetName());
	}
	const FName NewName = FNiagaraUtilities::GetUniqueName(FName(*(SourceName.ToString() + TEXT("_Standard"))), Names);
	TStrongObjectPtr<UNiagaraEmitter> Candidate(NewObject<UNiagaraEmitter>(GetTransientPackage(), NAME_None, RF_Transactional));
	UNiagaraEmitterFactoryNew::InitializeEmitter(Candidate.Get(), false);
	Candidate->bIsInheritable = false;
	Candidate->SetUniqueEmitterName(NewName.ToString());
	FVersionedNiagaraEmitterData* Data = Candidate->GetLatestEmitterData();
	if (!Data)
	{
		Errors.Add(TEXT("Detached emitter factory did not create version data."));
		ReportFailure(Errors);
		return;
	}
	CopyEmitterSettings(*Source, *Data, Errors);
	FGraphBuilder Graph(*Candidate, Errors, Warnings, &System);
	const int32 Converted = BuildStandardModules(Graph, *Source, Errors, Warnings);

	int32 RendererCount = 0;
	for (UNiagaraRendererProperties* Renderer : Source->GetRenderers())
	{
		if (!Renderer)
		{
			Errors.Add(TEXT("Source contains a null renderer; refusing to replace it with a synthetic fallback."));
			continue;
		}
		if (Renderer->GetIsEnabled() && !Renderer->IsSimTargetSupported(Data->SimTarget))
		{
			Errors.Add(FString::Printf(TEXT("Renderer '%s' does not support the standard CPU simulation target; it cannot be silently omitted."), *Renderer->GetName()));
			continue;
		}
		UNiagaraRendererProperties* Copy = DuplicateObject<UNiagaraRendererProperties>(Renderer, Candidate.Get());
		if (!Copy)
		{
			Errors.Add(FString::Printf(TEXT("Could not duplicate renderer '%s'."), *Renderer->GetName()));
			continue;
		}
		Copy->SetFlags(RF_Transactional);
		Candidate->AddRenderer(Copy, Data->Version.VersionGuid);
		++RendererCount;
	}
	if (Data->GraphSource)
	{
		// Invalidate through the public source API; the graph-specific helpers are not DLL-exported.
		Data->GraphSource->MarkNotSynchronized(TEXT("Standard module conversion graph authored"));
	}
	if (!Errors.IsEmpty())
	{
		ReportFailure(Errors);
		return;
	}

	// Revalidate immediately before publication; no fallible module/renderer construction follows.
	FNiagaraEmitterHandle* Revalidated = FindHandle(System, EmitterHandleId);
	if (!IsSourceSelected(SystemViewModel, EmitterHandleId) || !Revalidated ||
		Revalidated->GetEmitterMode() != ENiagaraEmitterMode::Stateless || Revalidated->GetStatelessEmitter() != Source.Get())
	{
		Errors.Add(TEXT("Source selection changed during preflight; detached result was discarded."));
		ReportFailure(Errors);
		return;
	}
	Revalidated = nullptr;
	{
		// AddEmitter's nested engine transaction participates in this one outer undo record.
		const FScopedTransaction Transaction(LOCTEXT("ConvertToStandardEmitter", "Convert Lightweight Emitter to Standard"));
		System.Modify();
		SystemViewModel.GetEditorData().Modify();
		if (UEdGraph* Overview = SystemViewModel.GetEditorData().GetSystemOverviewGraph())
		{
			Overview->Modify();
		}
		TSharedPtr<FNiagaraEmitterHandleViewModel> NewViewModel = SystemViewModel.AddEmitter(*Candidate, Data->Version.VersionGuid);
		if (!NewViewModel.IsValid())
		{
			UE_LOGF(LogNiagaraLightweightConversion, Error, "ConvertToStandard: insertion did not return a view model; inspect system and undo the operation.");
			Notify(TEXT("Convert to Standard insertion failed. Inspect the system and undo the operation."), true);
			return;
		}
		const FGuid NewId = NewViewModel->GetId();
		NewViewModel->SetName(NewName);
		NewViewModel->SetIsEnabled(bSourceEnabled, false);
		SystemViewModel.GetEditorData().SynchronizeOverviewGraphWithSystem(System);
		if (UEdGraph* Overview = SystemViewModel.GetEditorData().GetSystemOverviewGraph())
		{
			TArray<UNiagaraOverviewNode*> Nodes;
			Overview->GetNodesOfClass(Nodes);
			UNiagaraOverviewNode* SourceNode = nullptr;
			UNiagaraOverviewNode* NewNode = nullptr;
			for (UNiagaraOverviewNode* Node : Nodes)
			{
				if (Node->GetEmitterHandleGuid() == EmitterHandleId)
				{
					SourceNode = Node;
				}
				if (Node->GetEmitterHandleGuid() == NewId)
				{
					NewNode = Node;
				}
			}
			if (SourceNode && NewNode)
			{
				NewNode->Modify();
				NewNode->NodePosX = SourceNode->NodePosX + 300;
				NewNode->NodePosY = SourceNode->NodePosY;
			}
		}
		SystemViewModel.RefreshAll();
		System.RequestCompile(false);
	}
	Warnings.Add(TEXT("Converted using existing Niagara modules. Standard simulation and random sampling can differ from Lightweight; review the reported limitations. Compilation was requested, not verified."));
	for (const FString& Warning : Warnings)
	{
		UE_LOGF(LogNiagaraLightweightConversion, Warning, "ConvertToStandard: %ls", *Warning);
	}
	Notify(FString::Printf(TEXT("Created '%s' with conversion limitations.\n%d renderer(s), %d source module(s) mapped; %d warning(s).\nCompile requested, not verified. See Output Log."),
		*NewName.ToString(), RendererCount, Converted, Warnings.Num()), false);
}

#undef LOCTEXT_NAMESPACE
