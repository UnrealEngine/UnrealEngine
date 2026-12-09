// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class FArtifactInstallRequest;
class SWindow;

struct FArtifactInstallWindowOptions
{
	FText WindowTitle;
	FText DownloadReasonText;
	FText DownloadInProgressText;
	FText CompletionNotification;
};

class FArtifactInstallWindow
{
public:
	/** Show after the request reports missing files. */
	static ARTIFACTINSTALLERUI_API TSharedPtr<SWindow> Show(TSharedRef<FArtifactInstallRequest> Request, const FArtifactInstallWindowOptions& Options = {});
	static ARTIFACTINSTALLERUI_API void Close(TSharedPtr<SWindow>& Window);
};
