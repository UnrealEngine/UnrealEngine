// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Guid.h"
#include "StructUtils/StructView.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "NiagaraEventHandlerHandle.generated.h"

class UNiagaraEmitter;
class UNiagaraScript;
struct FNiagaraEventScriptProperties;

/**
 * Identifies a handler by emitter, version and script usage ID without owning the emitter.
 * Resolves its current properties and script, including after script replacement or Undo.
 */
USTRUCT()
struct FNiagaraEventHandlerHandle
{
	GENERATED_BODY()

	FNiagaraEventHandlerHandle() = default;
	NIAGARA_API explicit FNiagaraEventHandlerHandle(UNiagaraScript& InScript);

	NIAGARA_API bool IsValid() const;
	NIAGARA_API UNiagaraScript* GetScript() const;

	/** Borrowed until the emitter's handlers change; empty for an invalid handle. */
	NIAGARA_API TConstStructView<FNiagaraEventScriptProperties> GetProperties() const;

	NIAGARA_API bool operator==(const FNiagaraEventHandlerHandle& Other) const;

private:
	UPROPERTY()
	TWeakObjectPtr<UNiagaraEmitter> Emitter;

	UPROPERTY()
	FGuid EmitterVersion;

	UPROPERTY()
	FGuid UsageId;
};

template<>
struct TStructOpsTypeTraits<FNiagaraEventHandlerHandle> : public TStructOpsTypeTraitsBase2<FNiagaraEventHandlerHandle>
{
	enum
	{
		WithIdenticalViaEquality = true
	};
};
