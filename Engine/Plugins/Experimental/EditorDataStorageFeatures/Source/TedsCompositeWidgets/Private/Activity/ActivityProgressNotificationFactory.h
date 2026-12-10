// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "DataStorage/Handles.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Framework/Notifications/ProgressNotificationHandle.h"

#include "ActivityProgressNotificationFactory.generated.h"

/**
 * The progress notification shown for a row in the activity table. Keeps the total so the notification can be completed once the row
 * is gone.
 */
USTRUCT(meta = (DisplayName = "Activity progress notification"))
struct FActivityProgressNotificationColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	FProgressNotificationHandle Handle;
	int32 Total = 0;
};

/**
 * Shows every row in the activity table as a progress notification until its work is done or the row is removed. A row that gets more
 * work after its notification completed gets a new one. The label becomes the text of the notification when it starts and isn't
 * expected to change after that. The progress column provides its progress. Rows in tables derived from the activity table are left to
 * the tools that read those tables.
 */
UCLASS()
class UActivityProgressNotificationFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UActivityProgressNotificationFactory() override = default;

	virtual void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	virtual void PreShutdown(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;

private:
	static void CompleteNotification(const FActivityProgressNotificationColumn& Notification);

	UE::Editor::DataStorage::QueryHandle NotificationsQuery = UE::Editor::DataStorage::InvalidQueryHandle;
};
