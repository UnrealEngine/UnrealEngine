// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NiagaraCommon.h"
#include "NiagaraParameterBindingInterface.h"

#include "NiagaraParameterComponentBinding.generated.h"

USTRUCT()
struct NIAGARANANITE_API FNiagaraParameterComponentBinding : public FNiagaraParameterBindingInterface
{
	GENERATED_BODY()

	UPROPERTY()
	FNiagaraVariableBase ResolvedParameter;

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	FNiagaraVariableBase AliasedParameter;

	UPROPERTY()
	FNiagaraVariableBase DisplayParameter;
#endif

	UPROPERTY()
	int Component = 0;

	UPROPERTY()
	float DefaultValue = 0.0f;

#if WITH_EDITORONLY_DATA
	virtual ~FNiagaraParameterComponentBinding() = default;
	virtual FNiagaraTypeDefinition GetTypeDef() const { checkNoEntry(); return FNiagaraTypeDefinition(); }
	void OnRenameEmitter(FStringView EmitterName);
	void OnRenameVariable(const FNiagaraVariableBase& OldVariable, const FNiagaraVariableBase& NewVariable, FStringView EmitterName);
	void OnRemoveVariable(const FNiagaraVariableBase& OldVariable, FStringView EmitterName);

	virtual void GatherConstraints(const FNiagaraParameterBindingContext& Context, FNiagaraParameterBindingConstraints& OutConstraints) const override;

	/** One candidate per float component, named as the panel shows them: Particles.Color.R, with the vector's type. */
	virtual void ExpandCandidate(const FNiagaraVariableBase& InAliasedParameter, TArray<FNiagaraVariableBase>& OutCandidates) const override;

	virtual FNiagaraVariableBase GetAliasedParameter() const override { return DisplayParameter; }
	virtual FNiagaraVariableBase GetResolvedParameter() const override { return ResolvedParameter; }
	virtual FNiagaraVariableBase GetReferencedAliasedParameter() const override { return AliasedParameter; }

	/** Takes a candidate from ExpandCandidate and splits it back into the vector parameter and the component index. */
	virtual bool SetBoundParameter(const FNiagaraVariableBase& InAliasedParameter, const FNiagaraVariableBase& InResolvedParameter, const FNiagaraParameterBindingContext& Context) override;
	virtual bool CanClearBoundParameter() const override { return true; }
	virtual bool ClearBoundParameter(const FNiagaraParameterBindingContext& Context) override;

	// Compares with a default constructed binding.
	virtual bool IsBindingAtDefault(const FNiagaraParameterBindingInterface* Default, const FNiagaraParameterBindingContext& Context) const override;
	virtual bool ResetBindingToDefault(const FNiagaraParameterBindingInterface* Default, const FNiagaraParameterBindingContext& Context) override;

	virtual bool AllowConstantValue() const override { return true; }
	virtual FNiagaraTypeDefinition GetConstantTypeDef() const override { return GetTypeDef(); }
	virtual FConstStructView GetConstantValue() const override;
	virtual bool SetConstantValue(FConstStructView Value) override;

	virtual void RenameEmitter(const FNiagaraParameterBindingContext& Context) override;
	virtual bool RenameParameter(const FNiagaraVariableBase& OldParameter, const FNiagaraVariableBase& NewParameter, const FNiagaraParameterBindingContext& Context) override;
	virtual bool RemoveParameter(const FNiagaraVariableBase& Parameter, const FNiagaraParameterBindingInterface* Default, const FNiagaraParameterBindingContext& Context) override;
#endif
};

USTRUCT(meta = (PythonType))
struct FNiagaraFloatParameterComponentBinding : public FNiagaraParameterComponentBinding
{
	GENERATED_BODY()

#if WITH_EDITORONLY_DATA
	virtual ~FNiagaraFloatParameterComponentBinding() = default;
	virtual FNiagaraTypeDefinition GetTypeDef() const override { return FNiagaraTypeDefinition::GetFloatDef(); }
#endif
};
