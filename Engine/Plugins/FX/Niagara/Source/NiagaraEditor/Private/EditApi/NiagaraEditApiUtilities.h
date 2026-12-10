// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/Guid.h"
#include "NiagaraEmitterBase.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraSystem.h"

namespace UE::Niagara::EditApi
{
	/** A script exception, which Python raises and a tool call reports as its error. Returns a default value to return with it. */
	template<typename TValue>
	TValue RaiseError(const FString& Error)
	{
		UKismetSystemLibrary::RaiseScriptError(Error);
		return TValue();
	}

	/** Hyphenated, as tool schemas require, so an id copied from a message can be passed straight back. */
	inline FString FormatId(const FGuid& Id)
	{
		return Id.ToString(EGuidFormats::DigitsWithHyphens);
	}

	/**
	 * The system's own handle for EmitterHandle, since the caller's handle is a copy, or null with OutError set. The emitter must match as well as the id,
	 * as a duplicated system keeps its handles' ids.
	 */
	inline const FNiagaraEmitterHandle* FindEmitterHandle(const UNiagaraSystem& System, const FNiagaraEmitterHandle& EmitterHandle, FString& OutError)
	{
		const FNiagaraEmitterHandle* Found = EmitterHandle.GetId().IsValid() ? System.GetEmitterHandles().FindByPredicate([&EmitterHandle](const FNiagaraEmitterHandle& Candidate) { return Candidate.GetId() == EmitterHandle.GetId() && Candidate.GetEmitterBase() == EmitterHandle.GetEmitterBase(); }) : nullptr;
		if (Found == nullptr)
		{
			const FString Names = FString::JoinBy(System.GetEmitterHandles(), TEXT(", "), [](const FNiagaraEmitterHandle& Handle) { return FString::Printf(TEXT("'%s'"), *Handle.GetName().ToString()); });
			const UNiagaraEmitterBase* RequestedEmitter = EmitterHandle.GetEmitterBase();
			const UNiagaraSystem* OwnerSystem = RequestedEmitter != nullptr ? RequestedEmitter->GetTypedOuter<UNiagaraSystem>() : nullptr;
			FString Requested;
			if (!EmitterHandle.GetId().IsValid())
			{
				Requested = TEXT("was given an empty emitter handle");
			}
			else if (OwnerSystem != nullptr && OwnerSystem != &System)
			{
				Requested = FString::Printf(TEXT("was given emitter '%s' of '%s', another system"), *EmitterHandle.GetName().ToString(), *OwnerSystem->GetPathName());
			}
			else
			{
				Requested = FString::Printf(TEXT("has no emitter '%s' with id %s"), *EmitterHandle.GetName().ToString(), *FormatId(EmitterHandle.GetId()));
			}
			OutError = FString::Printf(TEXT("'%s' %s; it has %s. Pass a handle from system.get_editor_property(\"emitter_handles\"), read again after emitters are added or removed."), *System.GetPathName(), *Requested, Names.IsEmpty() ? TEXT("none") : *Names);
		}
		return Found;
	}
}
