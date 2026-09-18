// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/ObjectPtr.h"
#include "UObject/StrongObjectPtr.h"

#define UE_API ASYNCFUNCTIONRESULT_API

class UTransactor;

// The editor's undo buffer and UTransactor itself live in UnrealEd, which this module only
// depends on when building the editor.
#if WITH_EDITOR

namespace UE::AsyncFunctionResult
{

/**
 * Redirects the editor's undo buffer at GEditor->Trans for as long as this object lives.
 *
 * Game thread only.
 */
class FTransactionBufferOverride
{
public:
	/**
	 * Point GEditor->Trans at InOverrideBuffer, saving what was there.
	 *
	 * @param InOverrideBuffer Buffer to install. Null leaves the editor's buffer alone.
	 */
	UE_API explicit FTransactionBufferOverride(UTransactor* InOverrideBuffer);

	/**
	 * Puts the saved buffer back, if this instance installed one and still owns the redirect.
	 * Destroy nested overrides in reverse order of construction; one destroyed while an
	 * override installed after it is still live logs and leaves the editor's buffer alone.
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
	 * Held strongly because the redirect leaves the editor with no reference to it. The
	 * reference is per-instance and released with this object, so nested overrides each keep
	 * their own saved buffer alive and no destruction order can strand or double-release it.
	 */
	TStrongObjectPtr<UTransactor> SavedGlobalBuffer;

	/** What this instance installed. Null when the install did not take. */
	TObjectPtr<UTransactor> InstalledBuffer;
};

} // namespace UE::AsyncFunctionResult

#endif // WITH_EDITOR

#undef UE_API
