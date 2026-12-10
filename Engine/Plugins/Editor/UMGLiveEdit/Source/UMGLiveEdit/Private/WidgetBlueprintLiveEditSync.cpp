// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WidgetBlueprintLiveEditSync.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Blueprint/WidgetTree.h"
#include "Components/NamedSlot.h"
#include "Components/NamedSlotInterface.h"
#include "Components/PanelSlot.h"
#include "Components/PanelWidget.h"
#include "Editor.h"
#include "HAL/PlatformTime.h"
#include "Misc/ITransaction.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/UObjectGlobals.h"
#include "WidgetBlueprint.h"
#include "WidgetBlueprintEditorUtils.h"
#include "WidgetBlueprintLiveEditSubsystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogUMGLiveEditSync, Log, All);

FWidgetBlueprintLiveEditSync::FWidgetBlueprintLiveEditSync(UWidgetBlueprintLiveEditSubsystem& InSubsystem)
	: Subsystem(InSubsystem)
{
}

FWidgetBlueprintLiveEditSync::~FWidgetBlueprintLiveEditSync()
{
	Stop();
}

void FWidgetBlueprintLiveEditSync::Start()
{
	if (IsStarted())
	{
		return;
	}

	ObjectPropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddRaw(this, &FWidgetBlueprintLiveEditSync::HandleObjectPropertyChanged);
	UserWidgetConstructedHandle = UE::UMG::FDebugging::OnUserWidgetConstructed.AddRaw(this, &FWidgetBlueprintLiveEditSync::HandleUserWidgetConstructed);
	if (GEditor)
	{
		BlueprintCompiledHandle = GEditor->OnBlueprintCompiled().AddRaw(this, &FWidgetBlueprintLiveEditSync::HandleBlueprintCompiled);
	}
}

void FWidgetBlueprintLiveEditSync::Stop()
{
	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(ObjectPropertyChangedHandle);
	ObjectPropertyChangedHandle.Reset();
	UE::UMG::FDebugging::OnUserWidgetConstructed.Remove(UserWidgetConstructedHandle);
	UserWidgetConstructedHandle.Reset();
	if (GEditor)
	{
		GEditor->OnBlueprintCompiled().Remove(BlueprintCompiledHandle);
	}
	BlueprintCompiledHandle.Reset();
	FTSTicker::RemoveTicker(FlushTickerHandle);
	FlushTickerHandle.Reset();

	PendingBlueprints.Reset();
	DivergedBlueprints.Reset();
}

bool FWidgetBlueprintLiveEditSync::IsStarted() const
{
	return ObjectPropertyChangedHandle.IsValid();
}

void FWidgetBlueprintLiveEditSync::HandleObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& PropertyChangedEvent)
{
	// Drags and class default edits never change a tree's structure.
	if (!Object || bWritingLiveInstances || PropertyChangedEvent.ChangeType == EPropertyChangeType::Interactive
		|| Object->HasAnyFlags(RF_ClassDefaultObject))
	{
		return;
	}

	// A structural edit lands on the blueprint itself or on a template widget or slot inside it.
	UWidgetBlueprint* WidgetBlueprint = Cast<UWidgetBlueprint>(Object);
	if (!WidgetBlueprint)
	{
		WidgetBlueprint = Object->GetTypedOuter<UWidgetBlueprint>();
	}

	if (Subsystem.IsLiveEditActive(WidgetBlueprint))
	{
		MarkDirty(WidgetBlueprint);
	}
}

void FWidgetBlueprintLiveEditSync::HandleUserWidgetConstructed(const UE::UMG::FDebugging::FUserWidgetLifetimeArgs& Args)
{
	const UUserWidget* UserWidget = Args.UserWidget;
	if (DivergedBlueprints.IsEmpty() || !UserWidget || UserWidget->IsDesignTime())
	{
		return;
	}

	// An instance created from the compiled class after an uncompiled structural edit of its blueprint or of a parent blueprint is rebuilt by the next flush.
	TArray<UBlueprint*> BlueprintHierarchy;
	UBlueprint::GetBlueprintHierarchyFromClass(UserWidget->GetClass(), BlueprintHierarchy);
	for (UBlueprint* Blueprint : BlueprintHierarchy)
	{
		UWidgetBlueprint* WidgetBlueprint = Cast<UWidgetBlueprint>(Blueprint);
		if (const FDivergedBlueprint* Diverged = WidgetBlueprint ? DivergedBlueprints.Find(WidgetBlueprint) : nullptr)
		{
			if (!Diverged->RebuiltInstances.Contains(TObjectKey<UUserWidget>(UserWidget)))
			{
				MarkDirty(WidgetBlueprint);
			}
			return;
		}
	}
}

void FWidgetBlueprintLiveEditSync::HandleBlueprintCompiled()
{
	TArray<UBlueprint*> BlueprintHierarchy;
	for (TMap<TWeakObjectPtr<UWidgetBlueprint>, FDivergedBlueprint>::TIterator It = DivergedBlueprints.CreateIterator(); It; ++It)
	{
		// A record stays while its blueprint or a parent blueprint still has edits that are not compiled.
		const UWidgetBlueprint* WidgetBlueprint = It->Key.Get();
		UBlueprint::GetBlueprintHierarchyFromClass(WidgetBlueprint ? WidgetBlueprint->GeneratedClass.Get() : nullptr, BlueprintHierarchy);
		if (!BlueprintHierarchy.ContainsByPredicate([](const UBlueprint* Blueprint) { return !Blueprint->IsUpToDate(); }))
		{
			It.RemoveCurrent();
		}
	}
}

void FWidgetBlueprintLiveEditSync::MarkDirty(UWidgetBlueprint* WidgetBlueprint)
{
	PendingBlueprints.Add(WidgetBlueprint);
	if (!FlushTickerHandle.IsValid())
	{
		// Before Slate ticks on the next frame, so PIE draws the rebuilt widgets in that frame; no ticker runs while nothing is pending.
		FlushTickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float)
		{
			FlushTickerHandle.Reset();
			Flush();
			return false;
		}));
	}
}

void FWidgetBlueprintLiveEditSync::Flush()
{
	if (PendingBlueprints.IsEmpty())
	{
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(FWidgetBlueprintLiveEditSync::Flush);
	const double StartSeconds = FPlatformTime::Seconds();

	// Live instances belong to PIE: nothing written to them may enter the undo buffer.
	TGuardValue<ITransaction*> SuppressTransaction(GUndo, nullptr);
	TGuardValue<bool> WritingLiveInstances(bWritingLiveInstances, true);

	const TSet<TWeakObjectPtr<UWidgetBlueprint>> Blueprints = MoveTemp(PendingBlueprints);
	PendingBlueprints.Reset();
	for (const TWeakObjectPtr<UWidgetBlueprint>& WeakBlueprint : Blueprints)
	{
		UWidgetBlueprint* WidgetBlueprint = WeakBlueprint.Get();
		if (!Subsystem.IsLiveEditActive(WidgetBlueprint))
		{
			continue;
		}

		if (WidgetBlueprint->bBeingCompiled)
		{
			MarkDirty(WidgetBlueprint);
			continue;
		}

		// Instances created later from the compiled class of this blueprint or of a derived one find the edit here, even when none runs now.
		DivergedBlueprints.FindOrAdd(WidgetBlueprint);

		// Instances of derived blueprints are built from their own blueprint's latest tree.
		TMap<UWidgetBlueprint*, TArray<UUserWidget*>> InstancesByBlueprint;
		for (UUserWidget* Instance : Subsystem.GetLiveInstances(WidgetBlueprint))
		{
			if (UWidgetBlueprint* InstanceBlueprint = Cast<UWidgetBlueprint>(UBlueprint::GetBlueprintFromClass(Instance->GetClass())))
			{
				InstancesByBlueprint.FindOrAdd(InstanceBlueprint).Add(Instance);
			}
		}

		for (const TPair<UWidgetBlueprint*, TArray<UUserWidget*>>& Group : InstancesByBlueprint)
		{
			SyncInstances(*Group.Key, Group.Value);
		}
	}

	UE_LOGF(LogUMGLiveEditSync, Verbose, "Checked the tree structure of %d edited widget blueprints in %.3f ms.", Blueprints.Num(),
		(FPlatformTime::Seconds() - StartSeconds) * 1000.0);
}

void FWidgetBlueprintLiveEditSync::SyncInstances(UWidgetBlueprint& InstanceBlueprint, const TArray<UUserWidget*>& Instances)
{
	if (Instances.IsEmpty())
	{
		return;
	}

	UWidgetTree* SourceTree = FWidgetBlueprintEditorUtils::FindLatestWidgetTree(&InstanceBlueprint, Instances[0]);
	// A tree inherited from a compiled parent class gives way to that parent blueprint's source tree, so its uncompiled edits show too.
	if (const UWidgetBlueprintGeneratedClass* OwningClass = SourceTree ? SourceTree->GetTypedOuter<UWidgetBlueprintGeneratedClass>() : nullptr)
	{
		if (UWidgetBlueprint* OwningBlueprint = Cast<UWidgetBlueprint>(UBlueprint::GetBlueprintFromClass(OwningClass)))
		{
			SourceTree = OwningBlueprint->WidgetTree;
		}
	}
	if (!SourceTree)
	{
		return;
	}

	// Each instance compares the structure it was built from (its compiled class, or the last rebuild) with the source tree.
	const TMap<FName, UWidget*> NamedSlotContentToMerge = FWidgetBlueprintEditorUtils::GetNamedSlotContentToMerge(&InstanceBlueprint);
	FTreeSignature Current = TakeSignature(SourceTree, NamedSlotContentToMerge);
	const FDivergedBlueprint* Diverged = DivergedBlueprints.Find(&InstanceBlueprint);
	TMap<const UWidgetBlueprintGeneratedClass*, FTreeSignature> CompiledSignatures;
	TArray<UUserWidget*, TInlineAllocator<4>> InstancesToRebuild;
	for (UUserWidget* Instance : Instances)
	{
		const FTreeSignature* Built = Diverged && Diverged->RebuiltInstances.Contains(TObjectKey<UUserWidget>(Instance)) ? &Diverged->Applied : nullptr;
		if (!Built)
		{
			const UWidgetBlueprintGeneratedClass* InstanceClass =
				UWidgetBlueprintGeneratedClass::FindNearestWidgetBlueprintGeneratedClass(Instance->GetClass());
			Built = CompiledSignatures.Find(InstanceClass);
			if (!Built)
			{
				TMap<FName, UWidget*> CompiledNamedSlotContent;
				if (InstanceClass)
				{
					InstanceClass->GetNamedSlotArchetypeContent([&CompiledNamedSlotContent](FName SlotName, UWidget* Content)
					{
						CompiledNamedSlotContent.Add(SlotName, Content);
					});
				}
				const UWidgetBlueprintGeneratedClass* OwningClass = Instance->GetWidgetTreeOwningClass();
				Built = &CompiledSignatures.Add(InstanceClass,
					TakeSignature(OwningClass ? OwningClass->GetWidgetTreeArchetype() : nullptr, CompiledNamedSlotContent));
			}
		}

		if (!Built->OrderIndependentCompareEqual(Current))
		{
			InstancesToRebuild.Add(Instance);
		}
	}

	if (InstancesToRebuild.IsEmpty())
	{
		return;
	}

	DivergedBlueprints.FindOrAdd(&InstanceBlueprint).Applied = MoveTemp(Current);
	for (UUserWidget* Instance : InstancesToRebuild)
	{
		const TObjectKey<UUserWidget> InstanceKey(Instance);
		// Marked before the rebuild, so the Construct it runs does not queue the instance again.
		DivergedBlueprints.FindOrAdd(&InstanceBlueprint).RebuiltInstances.Add(InstanceKey);
		const bool bRebuilt = Instance->ReinitializeFromWidgetTree(SourceTree, NamedSlotContentToMerge);

		// Widget code that the rebuild runs can stop the sync or compile the blueprint, and either one drops this record.
		FDivergedBlueprint* Rebuilt = DivergedBlueprints.Find(&InstanceBlueprint);
		if (!Rebuilt)
		{
			return;
		}

		if (bRebuilt)
		{
			Rebuilt->RefusedInstances.Remove(InstanceKey);
			continue;
		}

		// One retry next frame covers ticking animations or a tree initialization in progress; a lasting refusal waits for the next edit.
		Rebuilt->RebuiltInstances.Remove(InstanceKey);
		bool bRefusedBefore = false;
		Rebuilt->RefusedInstances.Add(InstanceKey, &bRefusedBefore);
		if (bRefusedBefore)
		{
			Rebuilt->RefusedInstances.Remove(InstanceKey);
			UE_LOGF(LogUMGLiveEditSync, Verbose, "%ls refused its rebuild twice in a row, so it waits for the next edit.", *Instance->GetPathName());
		}
		else
		{
			MarkDirty(&InstanceBlueprint);
		}
	}

	UE_LOGF(LogUMGLiveEditSync, Verbose, "Rebuilt %d live instances of %ls in place after a structural edit.", InstancesToRebuild.Num(),
		*InstanceBlueprint.GetName());
}

FWidgetBlueprintLiveEditSync::FTreeSignature FWidgetBlueprintLiveEditSync::TakeSignature(const UWidgetTree* WidgetTree,
	const TMap<FName, UWidget*>& NamedSlotContent)
{
	FTreeSignature Signature;
	if (!WidgetTree)
	{
		return Signature;
	}

	struct FPlacedWidget
	{
		UWidget* Widget = nullptr;
		FName Parent;
		FName NamedSlot;
		int32 ChildIndex = INDEX_NONE;
	};

	TArray<FPlacedWidget, TInlineAllocator<32>> Stack;
	Stack.Add({ WidgetTree->RootWidget });
	for (const TPair<FName, TObjectPtr<UWidget>>& Binding : WidgetTree->NamedSlotBindings)
	{
		Stack.Add({ Binding.Value, NAME_None, Binding.Key });
	}

	while (!Stack.IsEmpty())
	{
		const FPlacedWidget Placed = Stack.Pop(EAllowShrinking::No);
		UWidget* Widget = Placed.Widget;
		if (!Widget)
		{
			continue;
		}

		const UClass* SlotClass = Widget->Slot ? Widget->Slot->GetClass() : nullptr;
		Signature.Add(Widget->GetFName(), { Widget->GetClass(), Placed.Parent, Placed.NamedSlot, Placed.ChildIndex, SlotClass });

		if (const INamedSlotInterface* NamedSlotHost = Cast<INamedSlotInterface>(Widget))
		{
			TArray<FName> SlotNames;
			NamedSlotHost->GetSlotNames(SlotNames);
			for (const FName SlotName : SlotNames)
			{
				Stack.Add({ NamedSlotHost->GetContentForSlot(SlotName), Widget->GetFName(), SlotName });
			}
		}

		// Content that a derived blueprint puts in a named slot of the tree it inherits is part of that tree on the instance.
		if (UWidget* const* Content = Widget->IsA<UNamedSlot>() ? NamedSlotContent.Find(Widget->GetFName()) : nullptr)
		{
			Stack.Add({ *Content, Widget->GetFName(), Widget->GetFName() });
		}

		if (const UPanelWidget* Panel = Cast<UPanelWidget>(Widget))
		{
			for (int32 ChildIndex = 0; ChildIndex < Panel->GetChildrenCount(); ++ChildIndex)
			{
				Stack.Add({ Panel->GetChildAt(ChildIndex), Widget->GetFName(), NAME_None, ChildIndex });
			}
		}
	}
	return Signature;
}
