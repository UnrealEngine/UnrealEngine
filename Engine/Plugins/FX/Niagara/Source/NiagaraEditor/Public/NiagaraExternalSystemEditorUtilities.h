// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NiagaraVariant.h"
#include "NiagaraEditorUtilities.h"

#define UE_API NIAGARAEDITOR_API

//Tools for external code to modify Niagara Systems.
//Provides minimal public API required for views into and modification of Niagara internals.
class FNiagaraExternalSystemEditorUtilities
{
public:

	struct FUserVariableInfo
	{
		FNiagaraVariableBase Variable;
		FNiagaraVariant Value;
		FString Description;
	};
	
	//User Variables
	NIAGARAEDITOR_API static void AddUserVariable(UNiagaraSystem& System, const FNiagaraVariableBase& Variable, const FNiagaraVariant& Variant, FString VariableDesc, FText TransactionDescription);
	NIAGARAEDITOR_API static void RemoveUserVariable(UNiagaraSystem& System, const FNiagaraVariableBase& Variable, FText TransactionDescription);
	NIAGARAEDITOR_API static void GetUserVariableInfo(UNiagaraSystem& System, TArray<FUserVariableInfo>& OutVariableInfo);

	//System

	struct FEmitterInfo
	{
		FGuid Id;
		FName Name;
		bool bLocalSpace = false;
		bool bDeterministic = false;
		ENiagaraSimTarget SimTarget = ENiagaraSimTarget::CPUSim;		
		ENiagaraEmitterMode EmitterMode = ENiagaraEmitterMode::Standard;
	};

	struct FSystemInfo
	{
		TArray<FEmitterInfo> Emitters;
	};
	NIAGARAEDITOR_API static void GetSystemInfo(UNiagaraSystem& System, FSystemInfo& OutSystemInfo);

	//Emitters
	NIAGARAEDITOR_API static FName AddEmitterToSystem(UNiagaraSystem& System, UNiagaraEmitter& EmitterToAdd, FText TransactionDescription);
	NIAGARAEDITOR_API static bool RemoveEmitterFromSystem(UNiagaraSystem& System, FName EmitterUniqueName, FText TransactionDescription);

	NIAGARAEDITOR_API static bool GetEmitterInfo(UNiagaraSystem& System, FName EmitterUniqueName, FEmitterInfo& OutEmitterInfo, FText& OutErrorMessage);
	NIAGARAEDITOR_API static bool SetEmitterName(UNiagaraSystem& System, FName EmitterUniqueName, FName Name, FText TransactionDescription, FText& OutErrorMessage);
	NIAGARAEDITOR_API static bool SetEmitterLocalSpace(UNiagaraSystem& System, FName EmitterUniqueName, bool bLocalSpace, FText TransactionDescription, FText& OutErrorMessage);
	NIAGARAEDITOR_API static bool SetEmitterDeterministic(UNiagaraSystem& System, FName EmitterUniqueName, bool bDeterministic, FText TransactionDescription, FText& OutErrorMessage);
	NIAGARAEDITOR_API static bool SetEmitterSimTarget(UNiagaraSystem& System, FName EmitterUniqueName, ENiagaraSimTarget SimTarget, FText TransactionDescription, FText& OutErrorMessage);

	private:
		
	static void GetEmitterInfo(const FNiagaraEmitterHandle& EmitterHandle, FEmitterInfo& OutEmitterInfo);
	static FNiagaraEmitterHandle* GetEmitterHandle(UNiagaraSystem& System, FName EmitterUniqueName);
	static FNiagaraEmitterHandle* GetEmitterHandle(UNiagaraSystem& System, const FGuid& EmitterId);
};

#undef UE_API
