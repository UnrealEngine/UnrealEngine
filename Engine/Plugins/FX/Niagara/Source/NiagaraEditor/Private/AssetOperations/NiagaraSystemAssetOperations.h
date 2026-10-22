// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"
#include "Misc/Guid.h"
#include "UObject/NameTypes.h"

class UNiagaraSystem;

namespace UE::Niagara::AssetOperations
{
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnEmitterRenamed, UNiagaraSystem&, FGuid);

	/** Broadcasts after the native rename setter runs, before the operation's transaction scope ends. */
	FOnEmitterRenamed& OnEmitterRenamed();

	/**
	 * Renames an emitter handle in a transaction and broadcasts OnEmitterRenamed.
	 * Callers own UI name validation.
	 * Returns true when the native setter is invoked, even if name sanitization leaves the name unchanged.
	 * Returns false for a missing handle or a case-sensitive match to the requested name before sanitization.
	 */
	bool RenameEmitter(UNiagaraSystem& System, const FGuid& EmitterHandleId, FName NewName);
}
