// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Templates/Function.h"

class FText;
struct FArtifactInstallOptions;
struct FArtifactInstallWindowOptions;

/** Runs an installation and shows the install window only when files need to be downloaded. */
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
	 * Start returns. It reports the install outcome without waiting for the window to finish closing.
	 * Returns a cancellation function while the flow is pending. Invoke it on the game thread to stop
	 * the flow, dismiss the window, and suppress completion. User dismissal while pending reports Cancelled.
	 */
	static ARTIFACTINSTALLERUI_API FCancel Start(FArtifactInstallOptions InstallOptions,
		const FArtifactInstallWindowOptions& WindowOptions, FOnComplete OnComplete);
};
