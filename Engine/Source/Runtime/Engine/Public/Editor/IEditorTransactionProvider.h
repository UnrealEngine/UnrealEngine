// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#if WITH_EDITOR

class UObject;

/**
 * Editor-side transaction (undo/redo) operations callable from the runtime Engine module.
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

	/**
	 * GEditor->Trans->IsObjectTransacting(Object) - whether the object is part of the transaction
	 * currently being recorded or applied (true during undo/redo Apply, unlike GUndo).
	 */
	virtual bool IsObjectTransacting(const UObject* Object) const = 0;
};

ENGINE_API void SetEditorTransactionProvider(IEditorTransactionProvider* InProvider);
ENGINE_API IEditorTransactionProvider* GetEditorTransactionProvider();

#endif // WITH_EDITOR
