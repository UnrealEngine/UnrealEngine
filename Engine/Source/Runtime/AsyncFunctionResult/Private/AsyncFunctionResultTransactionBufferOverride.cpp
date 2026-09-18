// Copyright Epic Games, Inc. All Rights Reserved.

#include "AsyncFunctionResult/AsyncFunctionResultTransactionBufferOverride.h"

#include "CoreGlobals.h"
#include "Logging/LogMacros.h"

#if WITH_EDITOR
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Editor/Transactor.h"
#endif

#if WITH_EDITOR

DEFINE_LOG_CATEGORY_STATIC(LogAsyncFunctionResult, Log, All);

namespace UE::AsyncFunctionResult
{

FTransactionBufferOverride::FTransactionBufferOverride(UTransactor* InOverrideBuffer)
{
	check(IsInGameThread());

	if (!InOverrideBuffer)
	{
		return;
	}
	if (!GEditor)
	{
		UE_LOGF(LogAsyncFunctionResult, Warning,
			"Transaction buffer override: a buffer was supplied but there is no editor to "
			"redirect; nothing was installed");
		return;
	}

	SavedGlobalBuffer = TStrongObjectPtr<UTransactor>(GEditor->Trans);
	InstalledBuffer = InOverrideBuffer;
	GEditor->Trans = InOverrideBuffer;
}

FTransactionBufferOverride::~FTransactionBufferOverride()
{
	check(IsInGameThread());

	if (!InstalledBuffer)
	{
		return;
	}

	UTransactor* const SavedBuffer = SavedGlobalBuffer.Get();
	if (!GEditor || GEditor->Trans != InstalledBuffer)
	{
		// Something swapped GEditor->Trans while this redirect was in place, so whatever is
		// there now belongs to someone else. Writing the saved buffer back would discard their
		// redirect; leave it and let them restore it.
		UE_LOGF(LogAsyncFunctionResult, Error,
			"Transaction buffer override: the editor's buffer is no longer the one this "
			"override installed, so it was left alone. Overrides must be destroyed in reverse "
			"order of construction.");
	}
	else if (SavedBuffer && !IsValid(SavedBuffer))
	{
		// The editor keeps the override as its transaction buffer; if that is a host's capture
		// buffer, user undo/redo stays refused rather than being pointed at a dead object.
		UE_LOGF(LogAsyncFunctionResult, Error,
			"Transaction buffer override: the saved buffer was invalid, keeping the current one");
	}
	else
	{
		GEditor->Trans = SavedBuffer;
	}
}

bool FTransactionBufferOverride::IsActive() const
{
	return InstalledBuffer != nullptr;
}

} // namespace UE::AsyncFunctionResult

#endif // WITH_EDITOR
