// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraDataInterfaceEmitterBinding.h"
#include "NiagaraConstants.h"
#include "NiagaraEmitterInstance.h"
#include "NiagaraScriptRuntimeData.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemImpl.h"
#include "NiagaraSystemInstance.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraDataInterfaceEmitterBinding)

FNiagaraEmitterInstance* FNiagaraDataInterfaceEmitterBinding::Resolve(const FNiagaraSystemInstance* SystemInstance, const UNiagaraDataInterface* DataInterface) const
{
	if (BindingMode == ENiagaraDataInterfaceEmitterBindingMode::Self)
	{
		// If we came from a particle script our outer will be a UNiagaraEmitter
		if (UNiagaraEmitter* OwnerEmitter = DataInterface->GetTypedOuter<UNiagaraEmitter>())
		{
			for (const FNiagaraEmitterInstanceRef& EmitterInstance : SystemInstance->GetEmitters())
			{
				if (EmitterInstance->GetEmitter() == OwnerEmitter)
				{
					return &EmitterInstance.Get();
				}
			}
		}
		// If we came from an emitter script we need to look over the default data interfaces to find ourself
		else
		{
			FGuid SourceEmitterHandleId;
			UNiagaraSystem* NiagaraSystem = SystemInstance->GetSystem();
			for (UNiagaraScript* NiagaraScript : { NiagaraSystem->GetSystemUpdateScript(), NiagaraSystem->GetSystemSpawnScript() })
			{
				if (NiagaraScript != nullptr)
				{
					const FNiagaraScriptRuntimeData* ScriptRuntimeData = NiagaraSystem->GetScriptRuntimeData(nullptr, *NiagaraScript).Get();
					if (ScriptRuntimeData == nullptr)
					{
						continue;
					}
					const FNiagaraScriptResolvedDataInterfaceInfo* MatchingResolvedDataInterfaceInfo = ScriptRuntimeData->GetResolvedDataInterfaces().FindByPredicate([&DataInterface]
						(const FNiagaraScriptResolvedDataInterfaceInfo& ResolvedDataInterfaceInfo) { return ResolvedDataInterfaceInfo.ResolvedDataInterface == DataInterface; });
					if (MatchingResolvedDataInterfaceInfo != nullptr)
					{
						SourceEmitterHandleId = MatchingResolvedDataInterfaceInfo->OwningEmitterHandleId;
						break;
					}
				}
			}

			if (SourceEmitterHandleId.IsValid())
			{
				for (const FNiagaraEmitterInstanceRef& EmitterInstance : SystemInstance->GetEmitters())
				{
					if (EmitterInstance->GetEmitterHandle().GetId() == SourceEmitterHandleId)
					{
						return &EmitterInstance.Get();
					}
				}
			}
		}
		if ( FNiagaraUtilities::LogVerboseWarnings() )
		{
			UE_LOG(LogNiagara, Warning, TEXT("EmitterBinding failed to find self emitter"));
		}
	}
	else
	{
		if ( EmitterName.IsNone() )
		{
			if ( FNiagaraUtilities::LogVerboseWarnings() )
			{
				UE_LOG(LogNiagara, Warning, TEXT("EmitterName has not been set but we are in Other mode"));
			}
			return nullptr;
		}

		FNameBuilder EmitterNameString;
		EmitterName.ToString(EmitterNameString);
		FStringView EmitterNameStringView = EmitterNameString.ToView();

		for (const FNiagaraEmitterInstanceRef& EmitterInstance : SystemInstance->GetEmitters())
		{
			if (const UNiagaraEmitter* CachedEmitter = EmitterInstance->GetEmitter())
			{
				//-TODO: UniqueEmitterName should probably be a FName?
				if (EmitterNameStringView.Equals(CachedEmitter->GetUniqueEmitterName(), ESearchCase::IgnoreCase) )
				{
					return &EmitterInstance.Get();
				}
			}
		}

		if (FNiagaraUtilities::LogVerboseWarnings())
		{
			UE_LOG(LogNiagara, Warning, TEXT("EmitterBinding failed to find emitter '%s' it might not exist or has been cooked out"), *EmitterNameString);
		}
	}
	return nullptr;
}

const FNiagaraEmitterHandle* FNiagaraDataInterfaceEmitterBinding::ResolveHandle(const UNiagaraDataInterface* DataInterface) const
{
	UNiagaraSystem* OwnerSystem = DataInterface->GetTypedOuter<UNiagaraSystem>();
	if (OwnerSystem == nullptr)
	{
		return nullptr;
	}

	if (BindingMode == ENiagaraDataInterfaceEmitterBindingMode::Self)
	{
		// First check if this data interface is owned directly by an emitter.
		if (UNiagaraEmitter* OwnerEmitter = DataInterface->GetTypedOuter<UNiagaraEmitter>())
		{
			for (const FNiagaraEmitterHandle& EmitterHandle : OwnerSystem->GetEmitterHandles())
			{
				if (OwnerEmitter == EmitterHandle.GetInstance().Emitter)
				{
					return &EmitterHandle;
				}
			}
		}
		else
		{
			// Try to find this data interface in one of the scripts resolved data interfaces.
			const FNiagaraEmitterHandle* FoundEmitterHandle = nullptr;
			OwnerSystem->ForEachScriptWithOwningContext([DataInterface, &FoundEmitterHandle](const UNiagaraSystem* OwningSystem, const FNiagaraEmitterHandle* OwningEmitterHandle, UNiagaraScript* Script)
			{
				if (FoundEmitterHandle != nullptr)
				{
					return;
				}

				FGuid EmitterHandleId = OwningEmitterHandle != nullptr ? OwningEmitterHandle->GetId() : FGuid();
				const FNiagaraScriptRuntimeData* ScriptRuntimeData = OwningSystem->GetScriptRuntimeData(EmitterHandleId, Script->GetUsage(), Script->GetUsageId()).Get();
				if (ScriptRuntimeData == nullptr)
				{
					return;
				}

				for (const FNiagaraScriptResolvedDataInterfaceInfo& ResolvedDI : ScriptRuntimeData->GetResolvedDataInterfaces())
				{
					if (ResolvedDI.ResolvedDataInterface == DataInterface)
					{
						if (OwningEmitterHandle != nullptr)
						{
							FoundEmitterHandle = OwningEmitterHandle;
						}
						else if (ResolvedDI.OwningEmitterHandleId.IsValid())
						{
							FoundEmitterHandle = OwningSystem->GetEmitterHandles().FindByPredicate([&ResolvedDI](const FNiagaraEmitterHandle& EmitterHandle)
								{ return EmitterHandle.GetId() == ResolvedDI.OwningEmitterHandleId; });
						}
						if (FoundEmitterHandle != nullptr)
						{
							break;
						}
					}
				}
			});
			if (FoundEmitterHandle != nullptr)
			{
				return FoundEmitterHandle;
			}
		}
	}
	else if (BindingMode == ENiagaraDataInterfaceEmitterBindingMode::Other)
	{
		return ResolveHandleOtherBinding(OwnerSystem);
	}
	return nullptr;
}

const FNiagaraEmitterHandle* FNiagaraDataInterfaceEmitterBinding::ResolveHandle(const UNiagaraSystem* OwnerSystem, const FNiagaraEmitterHandle* OwnerEmitter) const
{
	check(OwnerSystem);

	if (BindingMode == ENiagaraDataInterfaceEmitterBindingMode::Self)
	{
		return OwnerEmitter;
	}
	else if (BindingMode == ENiagaraDataInterfaceEmitterBindingMode::Other)
	{
		return ResolveHandleOtherBinding(OwnerSystem);
	}
	return nullptr;
}

UNiagaraEmitter* FNiagaraDataInterfaceEmitterBinding::Resolve(const UNiagaraDataInterface* DataInterface) const
{
	const FNiagaraEmitterHandle* EmitterHandle = ResolveHandle(DataInterface);
	return EmitterHandle ? EmitterHandle->GetInstance().Emitter : nullptr;
}

const FNiagaraEmitterHandle* FNiagaraDataInterfaceEmitterBinding::ResolveHandleOtherBinding(const UNiagaraSystem* OwnerSystem) const
{
	if (!EmitterName.IsNone())
	{
		FNameBuilder EmitterNameString;
		EmitterName.ToString(EmitterNameString);
		FStringView EmitterNameStringView = EmitterNameString.ToView();

		for (const FNiagaraEmitterHandle& EmitterHandle : OwnerSystem->GetEmitterHandles())
		{
			if (UNiagaraEmitter* NiagaraEmitter = EmitterHandle.GetInstance().Emitter)
			{
				//-TODO: UniqueEmitterName should probably be a FName?
				if (EmitterNameStringView.Equals(NiagaraEmitter->GetUniqueEmitterName(), ESearchCase::IgnoreCase))
				{
					return &EmitterHandle;
				}
			}
		}
	}
	return nullptr;
}


FString FNiagaraDataInterfaceEmitterBinding::ResolveUniqueName(const UNiagaraDataInterface* DataInterface) const
{
	if (UNiagaraEmitter* ResolvedEmitter = Resolve(DataInterface))
	{
		return ResolvedEmitter->GetUniqueEmitterName();
	}
	else
	{
		if (BindingMode == ENiagaraDataInterfaceEmitterBindingMode::Self)
		{
			return FString(TEXT("Self"));
		}
		else if (BindingMode == ENiagaraDataInterfaceEmitterBindingMode::Other)
		{
			return EmitterName.ToString();
		}
	}
	return FString();
}
