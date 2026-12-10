// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WidgetBlueprintLiveEditSubsystem.h"

#include "Blueprint/UserWidget.h"
#include "Editor/EditorEngineDelegates.h"
#include "Engine/World.h"
#include "UMGLiveEditSettings.h"
#include "UObject/UObjectHash.h"
#include "WidgetBlueprint.h"
#include "WidgetBlueprintLiveEditReinstancer.h"
#include "WidgetBlueprintLiveEditSync.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WidgetBlueprintLiveEditSubsystem)

UWidgetBlueprintLiveEditSubsystem::UWidgetBlueprintLiveEditSubsystem() = default;

UWidgetBlueprintLiveEditSubsystem::~UWidgetBlueprintLiveEditSubsystem() = default;

void UWidgetBlueprintLiveEditSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	Sync = MakeUnique<FWidgetBlueprintLiveEditSync>(*this);
	Reinstancer = MakeUnique<FWidgetBlueprintLiveEditReinstancer>(*this);

	// Not OnStart: it is also sent for sessions in a new process and for requests canceled before they begin, and neither sends OnEnd.
	UE::Editor::PIE::OnBegin.AddUObject(this, &UWidgetBlueprintLiveEditSubsystem::HandlePIEStarted);
	UE::Editor::PIE::OnEnd.AddUObject(this, &UWidgetBlueprintLiveEditSubsystem::HandlePIEEnded);
}

void UWidgetBlueprintLiveEditSubsystem::Deinitialize()
{
	UE::Editor::PIE::OnBegin.RemoveAll(this);
	UE::Editor::PIE::OnEnd.RemoveAll(this);

	Sync.Reset();
	Reinstancer.Reset();

	Super::Deinitialize();
}

bool UWidgetBlueprintLiveEditSubsystem::IsLiveEditActive(const UWidgetBlueprint* WidgetBlueprint) const
{
	return UE::UMGLiveEdit::bLiveEditInPIE && bIsPIERunning && WidgetBlueprint && WidgetBlueprint->GeneratedClass;
}

TArray<UUserWidget*> UWidgetBlueprintLiveEditSubsystem::GetLiveInstances(const UWidgetBlueprint* WidgetBlueprint) const
{
	TArray<UUserWidget*> LiveInstances;
	if (!WidgetBlueprint || !WidgetBlueprint->GeneratedClass)
	{
		return LiveInstances;
	}

	TArray<UObject*> Objects;
	GetObjectsOfClass(WidgetBlueprint->GeneratedClass, Objects, true, RF_ClassDefaultObject | RF_ArchetypeObject, EInternalObjectFlags::Garbage);
	for (UObject* Object : Objects)
	{
		UUserWidget* UserWidget = CastChecked<UUserWidget>(Object);
		if (IsLiveInstance(*UserWidget))
		{
			LiveInstances.Add(UserWidget);
		}
	}
	return LiveInstances;
}

bool UWidgetBlueprintLiveEditSubsystem::IsLiveInstance(const UUserWidget& UserWidget)
{
	const UWorld* World = UserWidget.GetWorld();
	return World && World->WorldType == EWorldType::PIE && !UserWidget.IsTemplate() && !UserWidget.IsDesignTime();
}

bool UWidgetBlueprintLiveEditSubsystem::IsListening() const
{
	return Sync && Sync->IsStarted() && Reinstancer && Reinstancer->IsStarted();
}

void UWidgetBlueprintLiveEditSubsystem::UpdateListening()
{
	if (!Sync || !Reinstancer)
	{
		return;
	}

	if (UE::UMGLiveEdit::bLiveEditInPIE && bIsPIERunning)
	{
		Sync->Start();
		Reinstancer->Start();
	}
	else
	{
		Sync->Stop();
		Reinstancer->Stop();
	}
}

void UWidgetBlueprintLiveEditSubsystem::HandlePIEStarted(bool bIsSimulating)
{
	bIsPIERunning = true;
	UpdateListening();
}

void UWidgetBlueprintLiveEditSubsystem::HandlePIEEnded(bool bIsSimulating)
{
	bIsPIERunning = false;
	UpdateListening();
}
