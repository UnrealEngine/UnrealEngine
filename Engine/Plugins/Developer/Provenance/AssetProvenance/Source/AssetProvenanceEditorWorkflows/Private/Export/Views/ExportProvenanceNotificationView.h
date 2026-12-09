// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

namespace UE::AssetProvenanceEditorWorkflows
{
class FExportProvenanceViewModel;

/** Tells the user which exports were rolled back, or kept without provenance. */
class FExportProvenanceNotificationView : public FNoncopyable
{
public:

	explicit FExportProvenanceNotificationView(const TSharedRef<FExportProvenanceViewModel>& InViewModel);
	~FExportProvenanceNotificationView();

private:

	const TSharedRef<FExportProvenanceViewModel> ViewModel;

	void ShowRolledBackNotification(int32 InNumFiles);
	void ShowRollbackFailedNotification(int32 InNumFiles);
	void ShowNotSupportedNotification(int32 InNumFiles);
};
}
