// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeEditorModule.h"

#include "Editor.h"
#include "EngineUtils.h"
#include "EngineAnalytics.h"
#include "Framework/Notifications/NotificationManager.h"
#include "LevelEditor.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Notifications/SNotificationList.h"

#include "CompositeActor.h"

#define LOCTEXT_NAMESPACE "CompositeEditorModule"

DEFINE_LOG_CATEGORY(LogCompositeEditor);

void FCompositeEditorModule::StartupModule()
{
	FCoreDelegates::OnPostEngineInit.AddRaw(this, &FCompositeEditorModule::OnPostEngineInit);
}

void FCompositeEditorModule::ShutdownModule()
{
	if (GEditor != nullptr)
	{
		GEditor->OnLevelActorAdded().RemoveAll(this);
	}
}

void FCompositeEditorModule::OnPostEngineInit()
{
	if (GEditor)
	{
		GEditor->OnLevelActorAdded().AddRaw(this, &FCompositeEditorModule::OnLevelActorAdded);
	}
}

void FCompositeEditorModule::OnLevelActorAdded(AActor* InActor)
{
	if (!InActor || InActor->HasAnyFlags(RF_Transient) || !InActor->IsA<ACompositeActor>())
	{
		return;
	}

	UWorld* World = InActor->GetWorld();
	if (!IsValid(World))
	{
		return;
	}

	int32 CompositeActorCount = 0;
	for (TActorIterator<ACompositeActor> It(World); It; ++It)
	{
		CompositeActorCount++;

		if (CompositeActorCount > 1)
		{
			UE_LOG(LogCompositeEditor, Error, TEXT("No more than one composite actor is currently allowed."));

			FNotificationInfo NotifyInfo(LOCTEXT("CompositeActorLimitMessage", "No more than one composite actor is currently allowed."));
			NotifyInfo.ExpireDuration = 4.0f;
			FSlateNotificationManager::Get().AddNotification(NotifyInfo)->SetCompletionState(SNotificationItem::CS_Fail);

			InActor->Destroy();
			break;
		}
	}

	if (FEngineAnalytics::IsAvailable())
	{
		FEngineAnalytics::GetProvider().RecordEvent(TEXT("Editor.Usage.Composite.AddCompositeActorToLevel"));
	}
}

IMPLEMENT_MODULE(FCompositeEditorModule, CompositeEditor)

#undef LOCTEXT_NAMESPACE
