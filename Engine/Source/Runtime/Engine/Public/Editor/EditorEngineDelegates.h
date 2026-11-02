// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR

#include "Delegates/Delegate.h"

/**
 * Editor-triggered events that the Engine module itself needs to observe or broadcast.
 *
 * UE59 AIX-13: the part of //UE5/Release-5.8-MTF CL 58841716's header that the Modular Test Framework uses. 5.9 keeps
 * FEditorDelegates as the API (58841716 moves every PIE caller to these; 5.9 does not take that migration): UnrealEd's
 * PlayLevel.cpp broadcasts these two next to FEditorDelegates::PostPIEStarted and FEditorDelegates::CancelPIE.
 */
namespace UE::Editor::PIE
{
	/** PIE event delegate (Params: bool bIsSimulating). */
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnPIEEvent, const bool);

	/** Sent when a PIE session has fully started and after BeginPlay() has been called. */
	extern ENGINE_API FOnPIEEvent OnPostStarted;

	/** Sent when a PIE session was cancelled. */
	extern ENGINE_API FSimpleMulticastDelegate OnCancel;
}

#endif // WITH_EDITOR
