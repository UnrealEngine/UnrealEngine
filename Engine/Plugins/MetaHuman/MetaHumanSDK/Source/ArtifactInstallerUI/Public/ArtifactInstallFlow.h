// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Internationalization/Text.h"
#include "Templates/Function.h"

struct FArtifactInstallOptions;

/** Optional UI text overrides for FArtifactInstallFlow. */
struct FArtifactInstallFlowOptions
{
	FText WindowTitle;
	FText DownloadReasonText;
};

/**
 * Runs an interactive artifact installation flow: checks in the background, shows a consent window only
 * when user confirmation or license acceptance is required, then closes the consent window and downloads
 * in the background with editor toast progress.
 */
class FArtifactInstallFlow
{
public:
	enum class EResult : uint8
	{
		Ready,
		Cancelled,
		Failed
	};

	/** Error text is supplied only for Failed. */
	using FOnComplete = TUniqueFunction<void(EResult, const FText&)>;
	using FCancel = TUniqueFunction<void()>;

	/**
	 * Starts the flow on the game thread. Completion also runs on the game thread and can run before
	 * Start returns. Returns a cancellation function while the flow is pending. Invoke it on the game
	 * thread to stop the flow, close any consent window, and suppress completion. User cancellation
	 * (via the consent window or the progress toast) reports Cancelled.
	 */
	static ARTIFACTINSTALLERUI_API FCancel Start(FArtifactInstallOptions InInstallOptions,
		const FArtifactInstallFlowOptions& InFlowOptions, FOnComplete InOnComplete);
};
