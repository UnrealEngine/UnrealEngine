// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#if WITH_EDITOR

/**
 * Editor-side transaction (undo/redo) operations callable from the runtime Engine module.
 *
 * NOTE: GEditor->Trans->IsObjectTransacting(obj) is NOT exposed here; use GUndo / ITransaction
 * (CoreUObject) directly instead. GEditor->Trans->Reset(...) maps to ResetTransaction.
 */
class IEditorTransactionProvider
{
public:
	virtual ~IEditorTransactionProvider() = default;

	/** GEditor->BeginTransaction(const FText&). Returns transaction index. */
	virtual int32 BeginTransaction(const FText& Description) = 0;

	/** GEditor->EndTransaction(). Returns active transaction index. */
	virtual int32 EndTransaction() = 0;

	/** GEditor->ResetTransaction(const FText&) / GEditor->Trans->Reset(const FText&). */
	virtual void ResetTransaction(const FText& Reason) = 0;
};

ENGINE_API void SetEditorTransactionProvider(IEditorTransactionProvider* InProvider);
ENGINE_API IEditorTransactionProvider* GetEditorTransactionProvider();

#endif // WITH_EDITOR
