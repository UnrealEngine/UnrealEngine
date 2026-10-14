// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/UniquePtr.h"
#include "UObject/StrongObjectPtr.h"

#include "AsyncFunctionResult/AsyncFunctionResult.h"

#define UE_API TOOLSETREGISTRY_API

class UTransactor;

// The editor's undo buffer and UTransactor itself live in UnrealEd, which this module only
// depends on when building the editor.
#if WITH_EDITOR

namespace UE::ToolsetRegistry
{

/**
 * Redirects the editor's undo buffer at GEditor->Trans for as long as this object lives, and
 * opens a transaction on it, since a bare Modify() reaches a buffer only through GUndo.
 *
 * Nothing is installed over another override, or over a transaction open on the editor's own
 * buffer: GUndo names one transaction, so beginning a second would take it from the first and
 * never give it back.
 *
 * Game thread only.
 */
class FTransactionBufferOverride
{
public:
	/**
	 * Point GEditor->Trans at InOverrideBuffer, saving what was there, and begin a transaction
	 * on it. Installs nothing when an override is already installed or the editor's buffer has
	 * a transaction open; IsActive() reports whether it took.
	 *
	 * @param InOverrideBuffer Buffer to install. Null leaves the editor's buffer alone.
	 */
	UE_API explicit FTransactionBufferOverride(UTransactor* InOverrideBuffer);

	/**
	 * Ends the transaction and puts the saved buffer back, if this instance installed one and
	 * still owns the redirect. Levels the work left open are ended too, so the span's records
	 * are kept and GUndo never outlives the span. Logs and abandons both when something else
	 * has taken the redirect since, since End() would then finalize a transaction this
	 * instance does not own.
	 */
	UE_API ~FTransactionBufferOverride();

	FTransactionBufferOverride(const FTransactionBufferOverride&) = delete;
	FTransactionBufferOverride& operator=(const FTransactionBufferOverride&) = delete;

	/** @return true while this instance's redirect is installed. */
	UE_API bool IsActive() const;

private:
	/**
	 * What GEditor->Trans pointed at before this instance installed its redirect.
	 *
	 * Held strongly because the redirect leaves the editor with no reference to it.
	 */
	TStrongObjectPtr<UTransactor> SavedGlobalBuffer;

	/**
	 * What this instance installed.
	 *
	 * Held strongly for the same reason as the saved buffer: while the redirect is displaced
	 * the editor no longer references it, and this instance's transaction is still on it. The
	 * hold ends with this object, so on the displaced path - an error, since only code
	 * assigning GEditor->Trans directly can cause it - that transaction is abandoned with
	 * GUndo still naming it, and a collection of the buffer afterwards leaves GUndo
	 * dangling. Null when the install did not take.
	 */
	TStrongObjectPtr<UTransactor> InstalledBuffer;
};

namespace Internal
{
	/**
	 * Creates the factory that backs UAsyncFunctionResult capture steps with
	 * FTransactionBufferOverride. Destroying it closes every step still open.
	 */
	UE_API TUniquePtr<UE::AsyncFunctionResult::ICaptureStepFactory> MakeCaptureStepFactory();
}

} // namespace UE::ToolsetRegistry

#endif // WITH_EDITOR

#undef UE_API
