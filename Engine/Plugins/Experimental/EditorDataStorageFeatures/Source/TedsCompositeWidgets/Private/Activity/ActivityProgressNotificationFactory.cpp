// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Activity/ActivityProgressNotificationFactory.h"

#include "Elements/Columns/ActivityColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Math/UnrealMathUtility.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ActivityProgressNotificationFactory)

void UActivityProgressNotificationFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	// The observers watch the tag that only the activity table and its variants carry, so they don't run for the many other rows
	// with a label. All queries run on the game thread, as notifications go through Slate.
	const UScriptStruct* ActivityTag = DataStorage.GetTableInfo(ActivityTableName).IdTag;
	if (ActivityTag)
	{
		DataStorage.RegisterQuery(
			Select(
				TEXT("Start progress notifications for activities"),
				FObserver(FObserver::EEvent::Add, ActivityTag)
					.SetExecutionMode(EExecutionMode::GameThread),
				[](IQueryContext& Context, RowHandle Activity, const FTypedElementLabelColumn& Label)
				{
					FActivityProgressNotificationColumn Notification;
					// The status bar drops notifications without any work, so the work counts as a single step until the progress says
					// otherwise.
					Notification.Total = 1;
					Notification.Handle = FSlateNotificationManager::Get().StartProgressNotification(
						FText::FromString(Label.Label), Notification.Total);
					Context.ChangeColumns(Activity).AddData(MoveTemp(Notification)).Commit();
				})
			.Compile());

		DataStorage.RegisterQuery(
			Select(
				TEXT("Complete progress notifications for activities"),
				FObserver(FObserver::EEvent::Remove, ActivityTag)
					.SetExecutionMode(EExecutionMode::GameThread),
				[](IQueryContext& Context, RowHandle Activity, const FActivityProgressNotificationColumn& Notification)
				{
					CompleteNotification(Notification);
				})
			.Compile());
	}

	DataStorage.RegisterQuery(
		Select(
			TEXT("Update progress notifications for activities"),
			FProcessor(EQueryTickPhase::FrameEnd, DataStorage.GetQueryTickGroupName(EQueryTickGroups::Update))
				.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, const RowHandle* Rows, const FActivityProgressColumn* Progress,
				FActivityProgressNotificationColumn* Notifications)
			{
				const int32 RowCount = static_cast<int32>(Context.GetRowCount());
				for (int32 Index = 0; Index < RowCount; ++Index)
				{
					FActivityProgressNotificationColumn& Notification = Notifications[Index];
					// Progress that isn't filled in yet counts as a single step, as when the notification was started.
					Notification.Total = FMath::Max(Progress[Index].Total, 1);
					const int32 Completed = FMath::Clamp(Progress[Index].Completed, 0, Notification.Total);
					// Sent every frame even when nothing changed, as the status bar only checks whether a notification has been running
					// long enough to show when it gets an update.
					FSlateNotificationManager::Get().UpdateProgressNotification(Notification.Handle, Completed, Notification.Total);

					// The status bar drops a completed notification, so its handle can't be updated after this. Removing the column lets
					// a new notification start if the activity gets more work.
					if (Completed == Notification.Total)
					{
						FBuilderScope Scope = Context.CreateStagedBuilderScope(Rows[Index]);
						Context.ChangeColumns(Scope).Remove<FActivityProgressNotificationColumn>().Commit();
					}
				}
			})
		.From(ActivityTableName, FQueryDescription::ETableScope::SelfOnly)
		.Compile());

	DataStorage.RegisterQuery(
		Select(
			TEXT("Restart progress notifications for activities"),
			FProcessor(EQueryTickPhase::FrameEnd, DataStorage.GetQueryTickGroupName(EQueryTickGroups::Update))
				.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, const RowHandle* Rows, const FTypedElementLabelColumn* Labels,
				const FActivityProgressColumn* Progress)
			{
				const int32 RowCount = static_cast<int32>(Context.GetRowCount());
				for (int32 Index = 0; Index < RowCount; ++Index)
				{
					// Activities whose work is done wait for more work or for their row to be removed.
					const int32 Total = FMath::Max(Progress[Index].Total, 1);
					if (Progress[Index].Completed < Total)
					{
						FActivityProgressNotificationColumn Notification;
						Notification.Total = Total;
						Notification.Handle = FSlateNotificationManager::Get().StartProgressNotification(
							FText::FromString(Labels[Index].Label), Notification.Total);
						FBuilderScope Scope = Context.CreateStagedBuilderScope(Rows[Index]);
						Context.ChangeColumns(Scope).AddData(MoveTemp(Notification)).Commit();
					}
				}
			})
		.From(ActivityTableName, FQueryDescription::ETableScope::SelfOnly)
		.Where()
			.None<FActivityProgressNotificationColumn>()
		.Compile());

	DataStorage.RegisterQuery(
		Select(
			TEXT("Update progress notifications for activities without progress"),
			FProcessor(EQueryTickPhase::FrameEnd, DataStorage.GetQueryTickGroupName(EQueryTickGroups::Update))
				.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, const FActivityProgressNotificationColumn* Notifications)
			{
				// Sent every frame for the same reason as the update above, so these show as well. They stay at the start until their
				// row is removed.
				for (const FActivityProgressNotificationColumn& Notification :
					MakeArrayView(Notifications, static_cast<int32>(Context.GetRowCount())))
				{
					FSlateNotificationManager::Get().UpdateProgressNotification(Notification.Handle, 0, 1);
				}
			})
		.From(ActivityTableName, FQueryDescription::ETableScope::SelfOnly)
		.Where()
			.None<FActivityProgressColumn>()
		.Compile());

	NotificationsQuery = DataStorage.RegisterQuery(
		Select()
			.ReadOnly<FActivityProgressNotificationColumn>()
		.Compile());
}

void UActivityProgressNotificationFactory::PreShutdown(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	DataStorage.RunQuery(NotificationsQuery, CreateDirectQueryCallbackBinding(
		[](IDirectQueryContext& Context, const FActivityProgressNotificationColumn* Notifications)
		{
			for (const FActivityProgressNotificationColumn& Notification : MakeArrayView(Notifications, static_cast<int32>(Context.GetRowCount())))
			{
				CompleteNotification(Notification);
			}
		}));
	DataStorage.UnregisterQuery(NotificationsQuery);
	NotificationsQuery = InvalidQueryHandle;
}

void UActivityProgressNotificationFactory::CompleteNotification(const FActivityProgressNotificationColumn& Notification)
{
	// Completed rather than canceled, as the work behind a removed row is done. A row removed before its progress reaches the end is
	// completed as well, since the status bar has no canceled state. The status bar keeps the entry until all its work is.
	FSlateNotificationManager::Get().UpdateProgressNotification(Notification.Handle, Notification.Total, Notification.Total);
}
