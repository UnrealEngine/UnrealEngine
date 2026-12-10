// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditApi/NiagaraEditApiEventHandlers.h"

#include "AssetOperations/NiagaraEventHandlerAssetOperations.h"
#include "EditApi/NiagaraEditApiUtilities.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraEditApiEventHandlers)

namespace NiagaraEditApiEventHandlersPrivate
{
	using UE::Niagara::EditApi::RaiseError;

	const FNiagaraEventScriptProperties* FindHandler(const FNiagaraEventHandlerHandle& EventHandler)
	{
		const FNiagaraEventScriptProperties* Properties = EventHandler.GetProperties().GetPtr();
		if (Properties == nullptr)
		{
			return RaiseError<const FNiagaraEventScriptProperties*>(TEXT("The event handler handle is invalid or its handler is no longer in the emitter."));
		}

		return Properties;
	}
}

TArray<FNiagaraEventHandlerHandle> UNiagaraEditApiEventHandlers::GetEventHandlers(const FNiagaraEmitterHandle& EmitterHandle) const
{
	const FVersionedNiagaraEmitterData* Data = EmitterHandle.GetEmitterData();
	if (Data == nullptr)
	{
		return UE::Niagara::EditApi::RaiseError<TArray<FNiagaraEventHandlerHandle>>(TEXT("The handle must reference a standard emitter with a valid version."));
	}

	return EmitterHandle.GetEventHandlers();
}

FNiagaraEventHandlerHandle UNiagaraEditApiEventHandlers::CreateEventHandler(const FNiagaraEmitterHandle& EmitterHandle, const FNiagaraEventScriptProperties& Properties, bool bShouldTransact)
{
	const FNiagaraEventHandlerHandle EventHandler = UE::Niagara::AssetOperations::CreateEventHandler(EmitterHandle, Properties, bShouldTransact);
	if (!EventHandler.IsValid())
	{
		return UE::Niagara::EditApi::RaiseError<FNiagaraEventHandlerHandle>(TEXT("Could not create an event handler. Use a handle for an active standard emitter version with a script graph and a valid execution mode."));
	}

	return EventHandler;
}

void UNiagaraEditApiEventHandlers::RemoveEventHandler(const FNiagaraEventHandlerHandle& EventHandler, bool bShouldTransact)
{
	if (NiagaraEditApiEventHandlersPrivate::FindHandler(EventHandler) == nullptr)
	{
		return;
	}

	if (UE::Niagara::AssetOperations::IsEventHandlerInherited(EventHandler))
	{
		UE::Niagara::EditApi::RaiseError<void>(TEXT("Inherited event handlers can only be removed from their parent emitter."));
		return;
	}

	if (!UE::Niagara::AssetOperations::RemoveEventHandler(EventHandler, bShouldTransact))
	{
		UE::Niagara::EditApi::RaiseError<void>(TEXT("Could not remove the event handler; its emitter has no script graph."));
	}
}

FNiagaraEventScriptProperties UNiagaraEditApiEventHandlers::GetEventHandlerProperties(const FNiagaraEventHandlerHandle& EventHandler) const
{
	const FNiagaraEventScriptProperties* Properties = NiagaraEditApiEventHandlersPrivate::FindHandler(EventHandler);
	return Properties ? *Properties : FNiagaraEventScriptProperties();
}

void UNiagaraEditApiEventHandlers::SetEventHandlerProperties(const FNiagaraEventHandlerHandle& EventHandler, const FNiagaraEventScriptProperties& Properties, bool bShouldTransact)
{
	if (NiagaraEditApiEventHandlersPrivate::FindHandler(EventHandler) == nullptr)
	{
		return;
	}

	if (!UE::Niagara::AssetOperations::SetEventHandlerProperties(EventHandler, Properties, bShouldTransact))
	{
		UE::Niagara::EditApi::RaiseError<void>(TEXT("Could not configure the event handler; use a valid execution mode."));
	}
}

bool UNiagaraEditApiEventHandlers::IsEventHandlerInherited(const FNiagaraEventHandlerHandle& EventHandler) const
{
	return NiagaraEditApiEventHandlersPrivate::FindHandler(EventHandler) != nullptr && UE::Niagara::AssetOperations::IsEventHandlerInherited(EventHandler);
}

void UNiagaraEditApiEventHandlers::ResetEventHandlerToBase(const FNiagaraEventHandlerHandle& EventHandler, bool bShouldTransact)
{
	if (NiagaraEditApiEventHandlersPrivate::FindHandler(EventHandler) == nullptr)
	{
		return;
	}

	if (!UE::Niagara::AssetOperations::ResetEventHandlerToBase(EventHandler, bShouldTransact))
	{
		UE::Niagara::EditApi::RaiseError<void>(TEXT("The event handler has no parent handler to reset to."));
	}
}
