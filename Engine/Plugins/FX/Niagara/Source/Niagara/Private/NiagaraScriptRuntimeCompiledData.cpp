// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraScriptRuntimeCompiledData.h"

#include "NiagaraDataInterface.h"
#include "NiagaraScript.h"

#if WITH_EDITORONLY_DATA

bool FNiagaraScriptRuntimeCompiledData::ValidateWithScript(UNiagaraScript& InScript) const
{
	const FNiagaraVMExecutableData& CachedScriptVM = InScript.GetVMExecutableData();
	if (CachedScriptVM.DataInterfaceInfo.Num() != ResolvedDataInterfaces.Num())
	{
		UE_LOG(LogNiagara, Warning, TEXT("Data interface count mismatch during script presave. Invaliding compile results (see full log for details).  Script: %s"), *InScript.GetPathName());
		UE_LOG(LogNiagara, Log, TEXT("Compiled DataInterfaceInfos:"));
		for (const FNiagaraScriptDataInterfaceCompileInfo& DataInterfaceCompileInfo : CachedScriptVM.DataInterfaceInfo)
		{
			UE_LOG(LogNiagara, Log, TEXT("Name:%s, Type: %s"), *DataInterfaceCompileInfo.Name.ToString(), *DataInterfaceCompileInfo.Type.GetName());
		}
		UE_LOG(LogNiagara, Log, TEXT("Resolved DataInterfaceInfos:"));
		for (const FNiagaraScriptResolvedDataInterfaceInfo& ResolvedDataInterfaceData : ResolvedDataInterfaces)
		{
			UE_LOG(LogNiagara, Log, TEXT("Name:%s, Type: %s, Path:%s"),
				*ResolvedDataInterfaceData.CompileName.ToString(), *ResolvedDataInterfaceData.ParameterStoreVariable.GetType().GetName(),
				ResolvedDataInterfaceData.ResolvedDataInterface != nullptr
				? *ResolvedDataInterfaceData.ResolvedDataInterface->GetPathName()
				: TEXT("None"));
		}
		return false;
	}

	if (CachedScriptVM.UObjectInfos.Num() > ResolvedUObjects.Num())
	{
		// Resolved UObjects can be written to more than one parameter so there's only an issue if there are more object infos than there are resolved objects.
		UE_LOG(LogNiagara, Warning, TEXT("UObject count mismatch during script presave. Invaliding compile results (see full log for details).  Script: %s"), *InScript.GetPathName());
		UE_LOG(LogNiagara, Log, TEXT("Compiled UObjects:"));
		for (const FNiagaraScriptUObjectCompileInfo& Info : CachedScriptVM.UObjectInfos)
		{
			UE_LOG(LogNiagara, Log, TEXT("Name:%s, Type: %s"), *Info.Variable.GetName().ToString(), *Info.Variable.GetType().GetName());
		}
		UE_LOG(LogNiagara, Log, TEXT("Cached UObjects:"));
		for (const FNiagaraResolvedUObjectInfo& ResolvedUObject : ResolvedUObjects)
		{
			UE_LOG(LogNiagara, Log, TEXT("Name:%s, Type: %s"), *ResolvedUObject.ResolvedVariable.GetName().ToString(), *ResolvedUObject.ResolvedVariable.GetType().GetName());
		}
		return false;
	}
	return true;
}

#endif // WITH_EDITORONLY_DATA