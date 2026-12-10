// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#if WITH_EDITOR

class UObject;

/**
 * Backend for FScopedTransaction's undo/redo transaction system. The editor (UnrealEd, over GEditor /
 * UTransBuffer) registers an implementation at startup, so FScopedTransaction can live in CoreUObject
 * beside ITransaction/GUndo without depending on the editor. Unbound (e.g. cooker / non-editor) =>
 * transactions are no-ops.
 */
class IScopedTransactionProvider
{
public:
	virtual ~IScopedTransactionProvider() = default;

	/** Opens a transaction (applying any editor-side guards). @return the transaction index, or INDEX_NONE if none was opened. */
	virtual int32 BeginTransaction(const TCHAR* TransactionContext, const FText& Description, UObject* PrimaryObject) = 0;
	virtual void EndTransaction() = 0;
	virtual void CancelTransaction(int32 Index) = 0;
};

/** Registers (or clears, with nullptr) the active transaction backend. Called by UnrealEd at startup. */
COREUOBJECT_API void SetScopedTransactionProvider(IScopedTransactionProvider* InProvider);

/** Returns the registered transaction backend, or nullptr if none has been registered. */
COREUOBJECT_API IScopedTransactionProvider* GetScopedTransactionProvider();

#endif // WITH_EDITOR
