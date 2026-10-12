// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Delegates/IDelegateInstance.h"
#include "Templates/Function.h"
#include "Templates/PimplPtr.h"

/**
 * Services the MCP server while a modal dialog stalls the core ticker: Slate modals from the modal-loop tick, native dialogs
 * from a platform timer between FCoreDelegates::PreModal and PostModal.
 * FPlatformMisc::MessageBoxExt does not broadcast PreModal, so it is not covered.
 */
class FModelContextProtocolModalDialogPump
{
public:

	/** Must be called on the game thread. */
	MODELCONTEXTPROTOCOLEDITOR_API explicit FModelContextProtocolModalDialogPump(TFunction<void(float)> InServiceServer);
	MODELCONTEXTPROTOCOLEDITOR_API ~FModelContextProtocolModalDialogPump();

	FModelContextProtocolModalDialogPump(const FModelContextProtocolModalDialogPump&) = delete;
	FModelContextProtocolModalDialogPump& operator=(const FModelContextProtocolModalDialogPump&) = delete;

	MODELCONTEXTPROTOCOLEDITOR_API bool IsNativeDialogTimerActive() const;

	/** Called by the platform timer. */
	UE_INTERNAL MODELCONTEXTPROTOCOLEDITOR_API void OnNativeDialogTimer();

private:

	/** The platform timer, defined in the .cpp so that platform headers stay out of this file. */
	struct FNativeDialogTimer;

	void HandleSlateModalLoopTick(float DeltaTime);
	void HandlePreModal();
	void HandlePostModal();

	void StartNativeDialogTimer();
	void StopNativeDialogTimer();

	/** Calls ServiceServer unless already inside it. */
	void Service(float DeltaTime);

	TFunction<void(float)> ServiceServer;

	FDelegateHandle SlateModalLoopTickHandle;
	FDelegateHandle PreModalHandle;
	FDelegateHandle PostModalHandle;

	/** PreModal/PostModal pairs can nest. */
	int32 NativeModalDepth = 0;

	/** Used to compute DeltaTime for the native dialog timer. */
	double LastNativeDialogServiceTime = 0.0;

	/** Blocks re-entry from a route handler that pumps events. */
	bool bIsServicing = false;

	TPimplPtr<FNativeDialogTimer> NativeDialogTimer;
};
