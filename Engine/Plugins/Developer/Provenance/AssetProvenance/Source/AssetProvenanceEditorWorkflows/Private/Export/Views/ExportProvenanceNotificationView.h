// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

namespace UE::AssetProvenanceEditorWorkflows
{
class FExportProvenanceViewModel;

/** Tells the user that provenance was not exported for some of the exported files. */
class FExportProvenanceNotificationView : public FNoncopyable
{
public:

	explicit FExportProvenanceNotificationView(const TSharedRef<FExportProvenanceViewModel>& InViewModel);
	~FExportProvenanceNotificationView();

private:

	const TSharedRef<FExportProvenanceViewModel> ViewModel;

	void ShowFailureNotification(int32 InNumFiles);
	void ShowNotSupportedNotification(int32 InNumFiles);
};
}
