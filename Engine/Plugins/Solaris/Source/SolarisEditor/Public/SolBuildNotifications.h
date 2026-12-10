// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h" // for TArray<>
#include "Templates/SharedPointer.h"
#include "Logging/TokenizedMessage.h" // for EMessageSeverity

class IMessageLogListing;
struct FSolBuildResults;
class SNotificationItem;

namespace Verse
{
struct FDiagnostic;
}
using FSolDiagnostic = Verse::FDiagnostic;

namespace SolBuildNotifications
{
	DECLARE_DELEGATE_RetVal(TSharedPtr<FSolBuildResults>, FRebuildDelegate);
	DECLARE_DELEGATE_RetVal(TArray<FSolDiagnostic>, FForceLinkDelegate);

	/** Centralized method for logging diagnostics to the editor message log (provides richer logging for the user). */
	void LogDiagnosticMessage(const FSolDiagnostic& Diagnostic);
	/** Centralized method for logging build errors to the editor message log (provides richer logging for the user). */
	void LogBuildMessage(const FText& Message, EMessageSeverity::Type Severity);

	/** Gets the message log listing for build diagnostics (can be used to query for the number of errors, etc.) */
	TSharedRef<IMessageLogListing> GetDiagnosticMessageLog();

	/**
	 * Pops up a banner toast-style notification, notifying the user of build
	 * errors, and prompting them to fix the issues.
	 */
	TSharedPtr<SNotificationItem> ShowBuildErrorNotification(const FRebuildDelegate& RebuildRequest);

	/**
	 * Pops up a modal dialog, prompting the user if they wish to continue, 
	 * granted the specified build errors.
	 *
	 * @return True if the user opted to continue, otherwise false.
	 */
	bool ShowBuildErrorModalDialog(
		const TArray<FSolDiagnostic>& BuildDiagnostics, 
		bool                          bIsLinkErrors, 
		const FRebuildDelegate&       RebuildRequest = FRebuildDelegate(),
		const FForceLinkDelegate&     OnForceLink = FForceLinkDelegate());
}