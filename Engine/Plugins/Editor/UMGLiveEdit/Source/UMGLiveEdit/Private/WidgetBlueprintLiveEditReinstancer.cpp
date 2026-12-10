// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WidgetBlueprintLiveEditReinstancer.h"

#include "Blueprint/UserWidget.h"
#include "Misc/ITransaction.h"
#include "UObject/UObjectGlobals.h"
#include "WidgetBlueprintLiveEditSubsystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogUMGLiveEditReinstancer, Log, All);

FWidgetBlueprintLiveEditReinstancer::FWidgetBlueprintLiveEditReinstancer(UWidgetBlueprintLiveEditSubsystem& InSubsystem)
	: Subsystem(InSubsystem)
{
}

FWidgetBlueprintLiveEditReinstancer::~FWidgetBlueprintLiveEditReinstancer()
{
	Stop();
}

void FWidgetBlueprintLiveEditReinstancer::Start()
{
	if (!ObjectsReplacedHandle.IsValid())
	{
		ObjectsReplacedHandle = FCoreUObjectDelegates::OnObjectsReplaced.AddRaw(this, &FWidgetBlueprintLiveEditReinstancer::HandleObjectsReplaced);
		ObjectsReinstancedHandle = FCoreUObjectDelegates::OnObjectsReinstanced.AddRaw(this,
			&FWidgetBlueprintLiveEditReinstancer::HandleObjectsReinstanced);
	}
}

void FWidgetBlueprintLiveEditReinstancer::Stop()
{
	FCoreUObjectDelegates::OnObjectsReplaced.Remove(ObjectsReplacedHandle);
	FCoreUObjectDelegates::OnObjectsReinstanced.Remove(ObjectsReinstancedHandle);
	ObjectsReplacedHandle.Reset();
	ObjectsReinstancedHandle.Reset();
	PendingRebuilds.Reset();
}

bool FWidgetBlueprintLiveEditReinstancer::IsStarted() const
{
	return ObjectsReplacedHandle.IsValid();
}

void FWidgetBlueprintLiveEditReinstancer::HandleObjectsReplaced(const TMap<UObject*, UObject*>& OldToNewInstanceMap)
{
	for (const TPair<UObject*, UObject*>& OldToNew : OldToNewInstanceMap)
	{
		UUserWidget* OldWidget = Cast<UUserWidget>(OldToNew.Key);
		UUserWidget* NewWidget = Cast<UUserWidget>(OldToNew.Value);
		if (!OldWidget || !NewWidget || !UWidgetBlueprintLiveEditSubsystem::IsLiveInstance(*OldWidget))
		{
			continue;
		}

		UE_LOGF(LogUMGLiveEditReinstancer, Verbose, "Rebuild of %ls waits until its compile has replaced references.", *NewWidget->GetPathName());
		// A replacement that is replaced again before its rebuild still takes the host from the widget that owns it.
		FPendingRebuild* Pending = PendingRebuilds.FindByPredicate([OldWidget](const FPendingRebuild& Entry)
		{
			return Entry.Replacement.Get(true) == OldWidget;
		});
		if (Pending)
		{
			Pending->Replaced = OldWidget;
			Pending->Replacement = NewWidget;
		}
		else
		{
			PendingRebuilds.Add({ OldWidget, OldWidget, NewWidget });
		}
	}
}

void FWidgetBlueprintLiveEditReinstancer::HandleObjectsReinstanced(const TMap<UObject*, UObject*>& OldToNewInstanceMap)
{
	TArray<FPendingRebuild> ReadyRebuilds;
	PendingRebuilds.RemoveAll([&OldToNewInstanceMap, &ReadyRebuilds](const FPendingRebuild& Entry)
	{
		const UUserWidget* Replaced = Entry.Replaced.Get(true);
		if (Replaced && OldToNewInstanceMap.Contains(Replaced))
		{
			ReadyRebuilds.Add(Entry);
			return true;
		}
		return !Replaced;
	});

	TGuardValue<ITransaction*> SuppressTransaction(GUndo, nullptr);
	for (const FPendingRebuild& Rebuild : ReadyRebuilds)
	{
		// The reinstancer marks the replaced widget as garbage, but it stays readable until the next garbage collection.
		UUserWidget* HostOwner = Rebuild.HostOwner.Get(true);
		UUserWidget* Replacement = Rebuild.Replacement.Get();
		if (HostOwner && Replacement && !HostOwner->HasAnyFlags(RF_BeginDestroyed))
		{
			UE_LOGF(LogUMGLiveEditReinstancer, Verbose, "Rebuilding %ls after its compile replaced references.", *Replacement->GetPathName());
			if (!Replacement->ReinitializeFromReplacedWidget(*HostOwner))
			{
				UE_LOGF(LogUMGLiveEditReinstancer, Warning,
					"%ls was not rebuilt because the widget it replaces was ticking animations, so it is not drawn.", *Replacement->GetPathName());
			}
		}
	}
}
