// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraResolveDIHelpers.h"

#include "Internationalization/Internationalization.h"
#include "NiagaraCommon.h"
#include "NiagaraConstants.h"
#include "NiagaraEmitter.h"
#include "NiagaraScript.h"
#include "NiagaraSimulationStageBase.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemImpl.h"

#if WITH_EDITORONLY_DATA

#define LOCTEXT_NAMESPACE "NiagaraResolveDIHelpers"

namespace FNiagaraResolveDIHelpers
{
	struct FScriptDefaultData
	{
		TMap<FNiagaraScriptDataInterfaceCompileId, UNiagaraDataInterface*> InternalDefaultMap;
		TMap<FNiagaraCompileParameterReference, UNiagaraDataInterface*> ParameterDefaultMap;
	};

	/** Collects all valid DI instances from a set of data interface compile infos and maps them by compile id or parameter reference,
		depending on the source. */
	void CollectScriptInternalDefaultDIs(
		const TArray<FNiagaraScriptDataInterfaceCompileInfo>& ScriptDataInterfaceCompileInfo,
		TConstArrayView<FNiagaraScriptDataInterfaceDefaultInfo> ScriptCachedDefaultDataInterfaces,
		FScriptDefaultData& OutScriptDefaultData)
	{
		for (const FNiagaraScriptDataInterfaceCompileInfo& DataInterfaceCompileInfo : ScriptDataInterfaceCompileInfo)
		{
			// First collect the default data interfaces defined in the graphs.
			const FNiagaraScriptDataInterfaceDefaultInfo* DataInterfaceDefaultInfo = ScriptCachedDefaultDataInterfaces.FindByPredicate(
				[&DataInterfaceCompileInfo](const FNiagaraScriptDataInterfaceDefaultInfo& CachedDefaultInfo)
				{ return CachedDefaultInfo.Id == DataInterfaceCompileInfo.Id && CachedDefaultInfo.DataInterface != nullptr; });
			if (DataInterfaceDefaultInfo != nullptr)
			{
				OutScriptDefaultData.InternalDefaultMap.Add(DataInterfaceCompileInfo.Id, DataInterfaceDefaultInfo->DataInterface);
				if (DataInterfaceCompileInfo.TargetParameter.IsValid())
				{
					// NOTE: We shouldn't need to collect these here since it should be handled in the resolve, but this is needed to handle legacy 
					// content where an update script defines a data interface that's used in spawn.  This should be handled by fail if not 
					// set for data interfaces if that's ever implemented.
					OutScriptDefaultData.ParameterDefaultMap.Add(DataInterfaceCompileInfo.TargetParameter, DataInterfaceDefaultInfo->DataInterface);
				}
			}
		}
	}

	/** Creates default instances of DIs for NPC data interfaces reads.  The NPC data interfaces are not available at compile time and will likely
		be replaced at runtime, but we need valid instances for safety and to avoid creating them at runtime if they're missing. */
	void CreateScriptNPCDefaults(UObject& OwnerForCreatedDIs, const TArray<FNiagaraScriptDataInterfaceCompileInfo>& ScriptDataInterfaceCompileInfo,
		TMap<FNiagaraCompileParameterReference, UNiagaraDataInterface*>& OutSystemExternalParameterDefaultMap)
	{
		for (const FNiagaraScriptDataInterfaceCompileInfo& DataInterfaceCompileInfo : ScriptDataInterfaceCompileInfo)
		{
			if (DataInterfaceCompileInfo.SourceExternalParameter.HasFlags(ENiagaraCompileParameterReferenceFlags::NPC) &&
				OutSystemExternalParameterDefaultMap.Contains(DataInterfaceCompileInfo.SourceExternalParameter) == false)
			{
				UNiagaraDataInterface* NPCDefault = NewObject<UNiagaraDataInterface>(&OwnerForCreatedDIs, DataInterfaceCompileInfo.Type.GetClass());
				OutSystemExternalParameterDefaultMap.Add(DataInterfaceCompileInfo.SourceExternalParameter, NPCDefault);
			}
		}
	}

	/** Collects default DI instances for all scripts in a system. */
	void CollectScriptDIResolveDataForSystem(
		const UNiagaraSystem& System,
		UObject& OwnerForCreatedDIs,
		TMap<FGuid, FScriptDefaultData>& OutScriptDefaultDataMap,
		TMap<FNiagaraCompileParameterReference, UNiagaraDataInterface*>& OutSystemExternalParameterDefaultMap,
		TArray<FText>& OutErrorMessages)
	{
		// First add the user parameters as external defaults.
		const FNiagaraParameterStore& InstanceParameters = System.GetSystemCompiledData().InstanceParamStore;
		for (const FNiagaraVariableWithOffset& UserParameterWithOffset : InstanceParameters.ReadParameterVariables())
		{
			if (UserParameterWithOffset.IsDataInterface())
			{
				FNiagaraCompileParameterReference UserParameterReference = FNiagaraCompileParameterReference(
					UserParameterWithOffset.GetName(), FGuid(), ENiagaraCompileParameterReferenceFlags::User);
				UNiagaraDataInterface* DataInterface = InstanceParameters.GetDataInterface(UserParameterWithOffset.Offset);
				if (DataInterface == nullptr)
				{
					DataInterface = NewObject<UNiagaraDataInterface>(&OwnerForCreatedDIs, UserParameterWithOffset.GetType().GetClass());
				}
				OutSystemExternalParameterDefaultMap.Add(UserParameterReference, DataInterface);
			}
		}

		auto HandleScript = [&OwnerForCreatedDIs,&OutScriptDefaultDataMap,&OutSystemExternalParameterDefaultMap]
			(const FNiagaraEmitterHandle* OwningEmitterHandle, const UNiagaraScript* Script, FScriptDefaultData& ScriptDefaultData)
		{
			CollectScriptInternalDefaultDIs(Script->GetVMExecutableData().DataInterfaceInfo, Script->GetCachedGraphDefaultDataInterfaces(), ScriptDefaultData);
			CreateScriptNPCDefaults(OwnerForCreatedDIs, Script->GetVMExecutableData().DataInterfaceInfo, OutSystemExternalParameterDefaultMap);
		};

		FScriptDefaultData& SystemScriptDefaultData = OutScriptDefaultDataMap.Add(FGuid());
		HandleScript(nullptr, System.GetSystemSpawnScript(), SystemScriptDefaultData);
		HandleScript(nullptr, System.GetSystemUpdateScript(), SystemScriptDefaultData);

		for (const FNiagaraEmitterHandle& EmitterHandle : System.GetEmitterHandles())
		{
			FVersionedNiagaraEmitterData* VersionedNiagaraEmitterData = EmitterHandle.GetIsEnabled() ? EmitterHandle.GetEmitterData() : nullptr;
			if (VersionedNiagaraEmitterData == nullptr)
			{
				continue;
			}

			FScriptDefaultData& EmitterScriptDefaultData = OutScriptDefaultDataMap.Add(EmitterHandle.GetId());
			HandleScript(&EmitterHandle, VersionedNiagaraEmitterData->SpawnScriptProps.Script, EmitterScriptDefaultData);
			HandleScript(&EmitterHandle, VersionedNiagaraEmitterData->UpdateScriptProps.Script, EmitterScriptDefaultData);
			for (const FNiagaraEventScriptProperties& EventHandler : VersionedNiagaraEmitterData->GetEventHandlers())
			{
				HandleScript(&EmitterHandle, EventHandler.Script, EmitterScriptDefaultData);
			}
			if (VersionedNiagaraEmitterData->SimTarget == ENiagaraSimTarget::GPUComputeSim)
			{
				HandleScript(&EmitterHandle, VersionedNiagaraEmitterData->GetGPUComputeScript(), EmitterScriptDefaultData);
			}
		}
	}

	/** Initializes the runtime compiled data map for all scrips in the system. */
	void ResetResolvedDIsForSystem(const UNiagaraSystem& System, TMap<FNiagaraScriptDataKey, FNiagaraScriptRuntimeCompiledData>& OutScriptRuntimeCompiledDataMap)
	{
		System.ForEachScriptWithOwningContext([&OutScriptRuntimeCompiledDataMap]
			(const UNiagaraSystem* OwningSystem, const FNiagaraEmitterHandle* OwningEmitterHandle, UNiagaraScript* Script)
		{
			FGuid EmitterHandleId = OwningEmitterHandle != nullptr ? OwningEmitterHandle->GetId() : FGuid();
			FNiagaraScriptDataKey ScriptDataKey = FNiagaraScriptDataKey(EmitterHandleId, Script->GetUsage(), Script->GetUsageId());
			FNiagaraScriptRuntimeCompiledData& ScriptRuntimeCompiledData = OutScriptRuntimeCompiledDataMap.FindOrAdd(ScriptDataKey);
			ScriptRuntimeCompiledData.ResolvedDataInterfaces.Empty(Script->GetVMExecutableData().DataInterfaceInfo.Num());
			ScriptRuntimeCompiledData.ResolvedDataInterfaces.AddDefaulted(Script->GetVMExecutableData().DataInterfaceInfo.Num());
			ScriptRuntimeCompiledData.ResolvedUserDataInterfaceBindings.Empty();
			ScriptRuntimeCompiledData.ResolvedNpcDataInterfaceBindings.Empty();
		});
	}

	/** Converts the system external parameter default map to an emitter specific parameter default map for use by particle scripts in that
		emitter. This step is necessary since emitter parameter data interfaces are collected from the system script and their parameter references
		include the emitter guid to disambiguate them.  Emitter parameter references in particle scripts do not include emitter specific information
		so the emitter guid must be stripped from them so that they can correctly resolve.  We also filter out emitter parameters DIs for other emitters
		here. */
	void CreateEmitterSpecificParameterDefaults(
		FGuid TargetEmitterHandleId,
		const TMap<FNiagaraCompileParameterReference, UNiagaraDataInterface*>& InExternalParameterDefaultMap,
		TMap<FNiagaraCompileParameterReference, UNiagaraDataInterface*>& OutEmitterExternalParameterDefaultMap)
	{
		for (const TPair<FNiagaraCompileParameterReference, UNiagaraDataInterface*>& ExternalParameterDefaultPair : InExternalParameterDefaultMap)
		{
			const FNiagaraCompileParameterReference& ExternalParameterReference = ExternalParameterDefaultPair.Key;
			UNiagaraDataInterface* ExternalDataInterface = ExternalParameterDefaultPair.Value;
			if (ExternalParameterReference.HasFlags(ENiagaraCompileParameterReferenceFlags::Emitter))
			{
				if (ExternalParameterReference.EmitterHandleId == TargetEmitterHandleId)
				{
					FNiagaraCompileParameterReference EmitterParameterReference(ExternalParameterReference.ParameterFullName, FGuid(), ExternalParameterReference.Flags);
					OutEmitterExternalParameterDefaultMap.Add(EmitterParameterReference, ExternalDataInterface);
				}
			}
			else
			{
				OutEmitterExternalParameterDefaultMap.Add(ExternalParameterDefaultPair);
			}
		}
	}

	/** Collects resolved data interfaces for parameters that can be referenced external to the script and maps them by parameter reference for use by
		dependent scripts. */
	void CollectExternalParameterDefaults(
		const TArray<FNiagaraScriptResolvedDataInterfaceInfo>& ResolvedDataInterfaces,
		TMap<FNiagaraCompileParameterReference, UNiagaraDataInterface*>& ExternalParameterDefaultMap)
	{
		for (const FNiagaraScriptResolvedDataInterfaceInfo& ResolvedDataInterfaceData : ResolvedDataInterfaces)
		{
			if (ResolvedDataInterfaceData.TargetParameterReference.IsValid() &&
				ResolvedDataInterfaceData.TargetParameterReference.IsScriptInternalReference() == false &&
				ResolvedDataInterfaceData.ResolvedDataInterface != nullptr &&
				ExternalParameterDefaultMap.Contains(ResolvedDataInterfaceData.TargetParameterReference) == false)
			{
				ExternalParameterDefaultMap.Add(ResolvedDataInterfaceData.TargetParameterReference, ResolvedDataInterfaceData.ResolvedDataInterface);
			}
		}
	}

	/** Collects default DI instances for unresolved system parameters which were created while resolving particle scripts within an emitter.  The instances are added to a map
		for the system so that they will be shared among particle scripts in different emitters referencing the same system parameter. */
	void CollectSystemUnresolvedExternalParameterDefaults(
		const TMap<FNiagaraCompileParameterReference, UNiagaraDataInterface*>& EmitterUnresolvedExternalParameterDefaultMap,
		TMap<FNiagaraCompileParameterReference, UNiagaraDataInterface*>& SystemUnresolvedExternalParameterDefaultMap)
	{
		for (const TPair<FNiagaraCompileParameterReference, UNiagaraDataInterface*>& EmitterUnresolvedExternalParameterDefaultPair : EmitterUnresolvedExternalParameterDefaultMap)
		{
			const FNiagaraCompileParameterReference& EmitterUnresolvedExternalParameterReference = EmitterUnresolvedExternalParameterDefaultPair.Key;
			if (EmitterUnresolvedExternalParameterReference.HasFlags(ENiagaraCompileParameterReferenceFlags::System) && 
				SystemUnresolvedExternalParameterDefaultMap.Contains(EmitterUnresolvedExternalParameterReference) == false)
			{
				UNiagaraDataInterface* UnresolvedExternalDataInterface = EmitterUnresolvedExternalParameterDefaultPair.Value;
				SystemUnresolvedExternalParameterDefaultMap.Add(EmitterUnresolvedExternalParameterReference, UnresolvedExternalDataInterface);
			}
		}
	}

	/** Resolves data interfaces for a set of data interface compile infos using previously discovered or created instances. */
	void ResolveDIParametersAndDefaults(
		const TArray<FNiagaraScriptDataInterfaceCompileInfo>& ScriptDataInterfaceCompileInfo,
		const TMap<FNiagaraScriptDataInterfaceCompileId, UNiagaraDataInterface*>& InternalDefaultMap,
		const TMap<FNiagaraCompileParameterReference, UNiagaraDataInterface*>& ParameterDefaultMap,
		const TMap<FNiagaraCompileParameterReference, UNiagaraDataInterface*>& ExternalParameterDefaultMap,
		const TMap<FNiagaraCompileParameterReference, UNiagaraDataInterface*>& UnresolvedExternalParameterDefaultMap,
		const TOptional<ENiagaraScriptUsage>& ScriptUsageFilter,
		TArray<FNiagaraScriptResolvedDataInterfaceInfo>& OutResolvedDataInterfaces)
	{
		for (int32 ScriptDIIndex = 0; ScriptDIIndex < ScriptDataInterfaceCompileInfo.Num(); ScriptDIIndex++)
		{
			const FNiagaraScriptDataInterfaceCompileInfo& DataInterfaceCompileInfo = ScriptDataInterfaceCompileInfo[ScriptDIIndex];
			if (ScriptUsageFilter.IsSet() && DataInterfaceCompileInfo.Id.GetScriptUsage() != ScriptUsageFilter.GetValue())
			{
				continue;
			}

			UNiagaraDataInterface* ResolvedDataInterfaceInstance = nullptr;
			FNiagaraCompileParameterReference ResolvedParameterReference;
			if (DataInterfaceCompileInfo.SourceExternalParameter.IsValid())
			{
				UNiagaraDataInterface*const* ExternalDefaultPtr = ExternalParameterDefaultMap.Find(DataInterfaceCompileInfo.SourceExternalParameter);
				if (ExternalDefaultPtr != nullptr && *ExternalDefaultPtr != nullptr)
				{
					ResolvedDataInterfaceInstance = *ExternalDefaultPtr;
					ResolvedParameterReference = DataInterfaceCompileInfo.SourceExternalParameter;
				}
				else
				{
					// NOTE: This case handles legacy content where an update script defines a data interface that's used in spawn.  This
					// should be handled by fail if not set for data interfaces if that's ever implemented.
					UNiagaraDataInterface*const* ParameterDefaultPtr = ParameterDefaultMap.Find(DataInterfaceCompileInfo.SourceExternalParameter);
					if (ParameterDefaultPtr != nullptr && *ParameterDefaultPtr != nullptr)
					{
						ResolvedDataInterfaceInstance = *ParameterDefaultPtr;
						ResolvedParameterReference = DataInterfaceCompileInfo.SourceExternalParameter;
					}
					else
					{
						// NOTE: This case handles legacy content where there are multiple reads for a data interface that was never defined.  This
						// should be handled by fail if not set for data interfaces if that's ever implemented.
						UNiagaraDataInterface*const* UnresolvedExternalDefault = UnresolvedExternalParameterDefaultMap.Find(DataInterfaceCompileInfo.SourceExternalParameter);
						if (UnresolvedExternalDefault != nullptr && *UnresolvedExternalDefault != nullptr)
						{
							// We don't set the resolved parameter here since it wasn't actually resolved, we only use the data interface so that
							// we don't create multiple independent data interfaces for the same unresolved read.
							ResolvedDataInterfaceInstance = *UnresolvedExternalDefault;
						}
					}
				}
			}
			if (ResolvedDataInterfaceInstance == nullptr && DataInterfaceCompileInfo.SourceScriptDIIndex != INDEX_NONE)
			{
				if (ensureMsgf(DataInterfaceCompileInfo.SourceScriptDIIndex < ScriptDIIndex, TEXT("Data interface ordering is incorrect.")))
				{
					ResolvedDataInterfaceInstance = OutResolvedDataInterfaces[DataInterfaceCompileInfo.SourceScriptDIIndex].ResolvedDataInterface;
					ResolvedParameterReference = OutResolvedDataInterfaces[DataInterfaceCompileInfo.SourceScriptDIIndex].ResolvedParameterReference;
				}	
			}
			if (ResolvedDataInterfaceInstance == nullptr && DataInterfaceCompileInfo.SourceGraphInputDataInterfaceKey.IsValid())
			{
				UNiagaraDataInterface*const* InternalSourceDataInterfacePtr = InternalDefaultMap.Find(DataInterfaceCompileInfo.Id);
				if (InternalSourceDataInterfacePtr != nullptr && *InternalSourceDataInterfacePtr != nullptr)
				{
					ResolvedDataInterfaceInstance = *InternalSourceDataInterfacePtr;
				}
			}

			FNiagaraScriptResolvedDataInterfaceInfo& ResolvedDataInterfaceData = OutResolvedDataInterfaces[ScriptDIIndex];
			ResolvedDataInterfaceData.OwningEmitterHandleId = DataInterfaceCompileInfo.Id.GetEmitterHandleId();
			ResolvedDataInterfaceData.CompileName = DataInterfaceCompileInfo.Name;
			ResolvedDataInterfaceData.Type = DataInterfaceCompileInfo.Type;
			ResolvedDataInterfaceData.ResolvedParameterReference = ResolvedParameterReference;
			ResolvedDataInterfaceData.TargetParameterReference = DataInterfaceCompileInfo.TargetParameter;
			ResolvedDataInterfaceData.ResolvedDataInterface = ResolvedDataInterfaceInstance;
			ResolvedDataInterfaceData.UserPtrIdx = DataInterfaceCompileInfo.UserPtrIdx;
		}
	}

	/** Creates default DI instances for any data interface compile infos which couldn't be resolved to a previously defined
		or created DI instance. */
	void GenerateUnresolvedDIs(
		const TArray<FNiagaraScriptDataInterfaceCompileInfo>& ScriptDataInterfaceCompileInfo,
		const TOptional<ENiagaraScriptUsage>& ScriptUsageFilter,
		UObject& OwnerForCreatedDIs,
		TArray<FNiagaraScriptResolvedDataInterfaceInfo>& ResolvedDataInterfaces,
		TMap<FNiagaraCompileParameterReference, UNiagaraDataInterface*>& UnresolvedExternalParameterDefaultMap)
	{
		for (int32 ScriptDIIndex = 0; ScriptDIIndex < ScriptDataInterfaceCompileInfo.Num(); ScriptDIIndex++)
		{
			const FNiagaraScriptDataInterfaceCompileInfo& DataInterfaceCompileInfo = ScriptDataInterfaceCompileInfo[ScriptDIIndex];
			FNiagaraScriptResolvedDataInterfaceInfo& ResolvedDataInterfaceData = ResolvedDataInterfaces[ScriptDIIndex];
			if (ScriptUsageFilter.IsSet() && DataInterfaceCompileInfo.Id.GetScriptUsage() != ScriptUsageFilter.GetValue())
			{
				continue;
			}

			if (ResolvedDataInterfaceData.ResolvedDataInterface == nullptr)
			{
				ResolvedDataInterfaceData.ResolvedDataInterface = NewObject<UNiagaraDataInterface>(&OwnerForCreatedDIs, DataInterfaceCompileInfo.Type.GetClass());
				if (DataInterfaceCompileInfo.SourceExternalParameter.IsValid())
				{
					// NOTE: This missing default is an unresolved external read and we don't want to create multiple duplicates for multiple
					// reads, so it needs to be collected here. This should be handled by fail if not set for data interfaces if that's implemented.
					UnresolvedExternalParameterDefaultMap.Add(DataInterfaceCompileInfo.SourceExternalParameter, ResolvedDataInterfaceData.ResolvedDataInterface);
				}
			}
		}
	}

	/** Generates resolved DI infos for a specific script using previously collected data from defaults or from higher level script resolves. */
	void GenerateResolvedDIsForScript(
		const FNiagaraEmitterHandle* EmitterHandle,
		const UNiagaraScript* Script,
		const FScriptDefaultData& ScriptDefaultData,
		const TOptional<ENiagaraScriptUsage>& ScriptUsageFilter,
		UObject& OwnerForCreatedDIs,
		TMap<FNiagaraScriptDataKey, FNiagaraScriptRuntimeCompiledData>& ScriptRuntimeCompiledDataMap,
		TMap<FNiagaraCompileParameterReference, UNiagaraDataInterface*>& ExternalParameterDefaultMap,
		TMap<FNiagaraCompileParameterReference, UNiagaraDataInterface*>& UnresolvedExternalParameterDefaultMap)
	{
		FGuid EmitterHandleId = EmitterHandle != nullptr ? EmitterHandle->GetId() : FGuid();
		FNiagaraScriptDataKey ScriptDataKey = FNiagaraScriptDataKey(EmitterHandleId, Script->GetUsage(), Script->GetUsageId());
		FNiagaraScriptRuntimeCompiledData& ScriptRuntimeCompiledData = ScriptRuntimeCompiledDataMap[ScriptDataKey];
		const TArray<FNiagaraScriptDataInterfaceCompileInfo>& ScriptDataInterfaceCompileInfo = Script->GetVMExecutableData().DataInterfaceInfo;
		
		ResolveDIParametersAndDefaults(ScriptDataInterfaceCompileInfo, ScriptDefaultData.InternalDefaultMap, ScriptDefaultData.ParameterDefaultMap,
			ExternalParameterDefaultMap, UnresolvedExternalParameterDefaultMap, ScriptUsageFilter, ScriptRuntimeCompiledData.ResolvedDataInterfaces);
		GenerateUnresolvedDIs(ScriptDataInterfaceCompileInfo, ScriptUsageFilter, OwnerForCreatedDIs, ScriptRuntimeCompiledData.ResolvedDataInterfaces,
			UnresolvedExternalParameterDefaultMap);
		CollectExternalParameterDefaults(ScriptRuntimeCompiledData.ResolvedDataInterfaces, ExternalParameterDefaultMap);
	};

	/** Generates resolved DI infos for all scripts in a given system. */
	void GenerateResolvedDIsForSystem(
		const UNiagaraSystem& System,
		UObject& OwnerForCreatedDIs,
		const TMap<FGuid, FScriptDefaultData>& ScriptDefaultDataMap,
		const TMap<FNiagaraCompileParameterReference, UNiagaraDataInterface*>& ExternalParameterDefaultMap,
		TMap<FNiagaraScriptDataKey, FNiagaraScriptRuntimeCompiledData>& OutScriptRuntimeCompiledDataMap,
		TArray<FText>& OutErrorMessages)
	{
		const FScriptDefaultData& SystemScriptDefaultData = ScriptDefaultDataMap[FGuid()];
		TMap<FNiagaraCompileParameterReference, UNiagaraDataInterface*> SystemExternalParameterDefaultMap = ExternalParameterDefaultMap;
		TMap<FNiagaraCompileParameterReference, UNiagaraDataInterface*> SystemUnresolvedExternalParameterDefaultMap;
		
		auto HandleSystemScript = [&OwnerForCreatedDIs,&OutScriptRuntimeCompiledDataMap,&SystemScriptDefaultData,
			&SystemExternalParameterDefaultMap,&SystemUnresolvedExternalParameterDefaultMap]
			(const UNiagaraScript* Script, ENiagaraScriptUsage TargetUsage)
		{
			GenerateResolvedDIsForScript(nullptr, Script, SystemScriptDefaultData, TargetUsage, OwnerForCreatedDIs, OutScriptRuntimeCompiledDataMap,
				SystemExternalParameterDefaultMap, SystemUnresolvedExternalParameterDefaultMap);
		};
		
		// Run the resolve for the system spawn and system update scripts, but with filters for only system scripts so that bindings
		// from system spawn to emitter update can be handled correctly.
		HandleSystemScript(System.GetSystemSpawnScript(), ENiagaraScriptUsage::SystemSpawnScript);
		HandleSystemScript(System.GetSystemUpdateScript(), ENiagaraScriptUsage::SystemUpdateScript);
		
		// Once all system data interfaces are resolved, we resolve the systems scripts again, but filtered to just emitter scripts data interfaces.
		HandleSystemScript(System.GetSystemSpawnScript(), ENiagaraScriptUsage::EmitterSpawnScript);
		HandleSystemScript(System.GetSystemUpdateScript(), ENiagaraScriptUsage::EmitterUpdateScript);

		for (const FNiagaraEmitterHandle& EmitterHandle : System.GetEmitterHandles())
		{
			FVersionedNiagaraEmitterData* VersionedNiagaraEmitterData = EmitterHandle.GetIsEnabled() ? EmitterHandle.GetEmitterData() : nullptr;
			if (VersionedNiagaraEmitterData == nullptr)
			{
				continue;
			}

			const FScriptDefaultData& EmitterScriptDefaultData = ScriptDefaultDataMap[EmitterHandle.GetId()];
			TMap<FNiagaraCompileParameterReference, UNiagaraDataInterface*> EmitterExternalParameterDefaultMap;
			TMap<FNiagaraCompileParameterReference, UNiagaraDataInterface*> EmitterUnresolvedExternalParameterDefaultMap;
			CreateEmitterSpecificParameterDefaults(EmitterHandle.GetId(), SystemExternalParameterDefaultMap, EmitterExternalParameterDefaultMap);
			CreateEmitterSpecificParameterDefaults(EmitterHandle.GetId(), SystemUnresolvedExternalParameterDefaultMap, EmitterUnresolvedExternalParameterDefaultMap);

			auto HandleParticleScript = [&OwnerForCreatedDIs,&OutScriptRuntimeCompiledDataMap,&EmitterHandle,&EmitterScriptDefaultData,
				&EmitterExternalParameterDefaultMap,&EmitterUnresolvedExternalParameterDefaultMap]
				(const UNiagaraScript* Script)
			{
				GenerateResolvedDIsForScript(&EmitterHandle, Script, EmitterScriptDefaultData, TOptional<ENiagaraScriptUsage>(), OwnerForCreatedDIs,
					OutScriptRuntimeCompiledDataMap, EmitterExternalParameterDefaultMap, EmitterUnresolvedExternalParameterDefaultMap);
			};

			HandleParticleScript(VersionedNiagaraEmitterData->SpawnScriptProps.Script);
			HandleParticleScript(VersionedNiagaraEmitterData->UpdateScriptProps.Script);
			for (const FNiagaraEventScriptProperties& EventHandler : VersionedNiagaraEmitterData->GetEventHandlers())
			{
				HandleParticleScript(EventHandler.Script);
			}
			if (VersionedNiagaraEmitterData->SimTarget == ENiagaraSimTarget::GPUComputeSim)
			{
				HandleParticleScript(VersionedNiagaraEmitterData->GetGPUComputeScript());
			}

			// Collect any unresolved data interfaces created for the system here so that they are shared across particle scripts.
			CollectSystemUnresolvedExternalParameterDefaults(EmitterUnresolvedExternalParameterDefaultMap, SystemUnresolvedExternalParameterDefaultMap);
		}
	}

	/** Generates the aliased parameter variables on the resolved DI infos using the source parameter references and the emitter id to name map. */
	void GenerateDIParameterVariablesForScript(TArray<FNiagaraScriptResolvedDataInterfaceInfo>& ResolvedDataInterfaces,
		const FNiagaraEmitterHandle* OwningEmitterHandle,
		const TMap<FGuid, FString>& EmitterHandleIdToNameMap)
	{
		for (FNiagaraScriptResolvedDataInterfaceInfo& ResolvedDataInterfaceData : ResolvedDataInterfaces)
		{
			// This is a bit inconsistent since emitter read variables are expected to be in the form Emitter.[VariableName], but emitter write variables are required to be in the
			// form [EmitterName].[VariableName] to disambiguate them in the system parameter store.
			if (ResolvedDataInterfaceData.ResolvedParameterReference.IsValid())
			{
				ResolvedDataInterfaceData.ResolvedVariable = FNiagaraVariableBase(ResolvedDataInterfaceData.Type, ResolvedDataInterfaceData.ResolvedParameterReference.ParameterFullName);
			}
			if (ResolvedDataInterfaceData.TargetParameterReference.IsValid())
			{ 
				if (ResolvedDataInterfaceData.TargetParameterReference.HasFlags(ENiagaraCompileParameterReferenceFlags::Emitter))
				{
					FString EmitterName;
					if (OwningEmitterHandle != nullptr)
					{
						EmitterName = OwningEmitterHandle->GetUniqueInstanceName();
					}
					else
					{
						const FString* FoundEmitterName = EmitterHandleIdToNameMap.Find(ResolvedDataInterfaceData.TargetParameterReference.EmitterHandleId);
						EmitterName = FoundEmitterName != nullptr ? *FoundEmitterName : FString();
					}
					if (EmitterName.IsEmpty() == false)
					{
						ResolvedDataInterfaceData.ParameterStoreVariable = FNiagaraUtilities::ResolveAliases(
							FNiagaraVariable(ResolvedDataInterfaceData.Type, ResolvedDataInterfaceData.TargetParameterReference.ParameterFullName),
							FNiagaraAliasContext().ChangeEmitterToEmitterName(EmitterName));
					}
				}
				else
				{
					ResolvedDataInterfaceData.ParameterStoreVariable = FNiagaraVariableBase(ResolvedDataInterfaceData.Type, ResolvedDataInterfaceData.TargetParameterReference.ParameterFullName);
				}
			}
			else
			{
				ResolvedDataInterfaceData.ParameterStoreVariable = FNiagaraVariableBase(ResolvedDataInterfaceData.Type, ResolvedDataInterfaceData.CompileName);
			}
		}
	}

	void GenerateUserDIBindingsForScript(const TArray<FNiagaraScriptResolvedDataInterfaceInfo>& ResolvedDataInterfaces,
		const FNiagaraParameterStore& SystemInstanceParameters,
		TArray<FNiagaraResolvedUserDataInterfaceBinding>& OutResolvedUserDataInterfaceBindings)
	{
		int32 ResolvedDataInterfaceIndex = 0;
		for (const FNiagaraScriptResolvedDataInterfaceInfo& ResolvedDataInterfaceData : ResolvedDataInterfaces)
		{
			if (ResolvedDataInterfaceData.ResolvedParameterReference.HasFlags(ENiagaraCompileParameterReferenceFlags::User))
			{
				const int32* UserParameterIndex = SystemInstanceParameters.FindParameterOffset(ResolvedDataInterfaceData.ResolvedVariable);
				if (UserParameterIndex != nullptr && *UserParameterIndex != INDEX_NONE)
				{
					OutResolvedUserDataInterfaceBindings.Add(FNiagaraResolvedUserDataInterfaceBinding(*UserParameterIndex, ResolvedDataInterfaceIndex));
				}
			}
			ResolvedDataInterfaceIndex++;
		}
	}

	void GenerateNPCDIBindingsForScript(const TArray<FNiagaraScriptResolvedDataInterfaceInfo>& ResolvedDataInterfaces,
		TArray<FNiagaraResolvedNpcDataInterfaceBinding>& OutResolvedNpcDataInterfaceBindings)
	{
		int32 ResolvedDataInterfaceIndex = 0;
		for (const FNiagaraScriptResolvedDataInterfaceInfo& ResolvedDataInterfaceData : ResolvedDataInterfaces)
		{
			if (ResolvedDataInterfaceData.ResolvedParameterReference.IsValid() &&
				ResolvedDataInterfaceData.ResolvedParameterReference.HasFlags(ENiagaraCompileParameterReferenceFlags::NPC))
			{
				FNiagaraResolvedNpcDataInterfaceBinding* NpcBinding = OutResolvedNpcDataInterfaceBindings.FindByPredicate([&ResolvedDataInterfaceData]
					(const FNiagaraResolvedNpcDataInterfaceBinding& NpcBinding)
				{
					return NpcBinding.SourceNpcParameter == ResolvedDataInterfaceData.ResolvedVariable;
				});
				if (NpcBinding == nullptr)
				{
					NpcBinding = &OutResolvedNpcDataInterfaceBindings.AddDefaulted_GetRef();
					NpcBinding->SourceNpcParameter = ResolvedDataInterfaceData.ResolvedVariable;
				}
				NpcBinding->TargetScriptParameterStoreDataInterfaceIndices.AddUnique(ResolvedDataInterfaceIndex);
			}
			ResolvedDataInterfaceIndex++;
		}
	}

	void UpdatePostResolveData(
		const UNiagaraSystem& System,
		TMap<FNiagaraScriptDataKey, FNiagaraScriptRuntimeCompiledData>& OutScriptRuntimeCompiledDataMap)
	{
		TMap<FGuid, FString> EmitterHandleIdToNameMap;
		for (const FNiagaraEmitterHandle& EmitterHandle : System.GetEmitterHandles())
		{
			EmitterHandleIdToNameMap.Add(EmitterHandle.GetId(), EmitterHandle.GetUniqueInstanceName());
		}

		const FNiagaraParameterStore& SystemInstanceParameters = System.GetSystemCompiledData().InstanceParamStore;

		System.ForEachScriptWithOwningContext([&EmitterHandleIdToNameMap,&SystemInstanceParameters,&OutScriptRuntimeCompiledDataMap]
			(const UNiagaraSystem* OwningSystem, const FNiagaraEmitterHandle* OwningEmitterHandle, UNiagaraScript* Script)
		{
			FGuid EmitterHandleId = OwningEmitterHandle != nullptr ? OwningEmitterHandle->GetId() : FGuid();
			FNiagaraScriptDataKey ScriptDataKey = FNiagaraScriptDataKey(EmitterHandleId, Script->GetUsage(), Script->GetUsageId());
			FNiagaraScriptRuntimeCompiledData& ScriptRuntimeCompiledData = OutScriptRuntimeCompiledDataMap[ScriptDataKey];

			GenerateDIParameterVariablesForScript(ScriptRuntimeCompiledData.ResolvedDataInterfaces, OwningEmitterHandle, EmitterHandleIdToNameMap);
			GenerateUserDIBindingsForScript(ScriptRuntimeCompiledData.ResolvedDataInterfaces, SystemInstanceParameters, ScriptRuntimeCompiledData.ResolvedUserDataInterfaceBindings);
			GenerateNPCDIBindingsForScript(ScriptRuntimeCompiledData.ResolvedDataInterfaces, ScriptRuntimeCompiledData.ResolvedNpcDataInterfaceBindings);
		});
	}

	void ResolveDIs(UNiagaraSystem& System, TMap<FNiagaraScriptDataKey, FNiagaraScriptRuntimeCompiledData>& OutScriptRuntimeCompiledDataMap, TArray<FText>& OutErrorMessages)
	{
		TMap<FGuid, FScriptDefaultData> ScriptDefaultDataMap;
		TMap<FNiagaraCompileParameterReference, UNiagaraDataInterface*> SystemExternalParameterDefaultMap;
		UObject& OwnerForCreateDIs = System;
		CollectScriptDIResolveDataForSystem(System, OwnerForCreateDIs, ScriptDefaultDataMap, SystemExternalParameterDefaultMap, OutErrorMessages);
		ResetResolvedDIsForSystem(System, OutScriptRuntimeCompiledDataMap);
		GenerateResolvedDIsForSystem(System, OwnerForCreateDIs, ScriptDefaultDataMap, SystemExternalParameterDefaultMap, OutScriptRuntimeCompiledDataMap, OutErrorMessages);
		UpdatePostResolveData(System, OutScriptRuntimeCompiledDataMap);
	}
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_EDITORONLY_DATA