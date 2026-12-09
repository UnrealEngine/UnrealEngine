// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Stateless/NiagaraStatelessModule.h"
#include "Stateless/NiagaraStatelessEmitterDataBuildContext.h"
#include "Stateless/NiagaraStatelessModuleShaderParameters.h"

#include "NiagaraStatelessModule_MeshIndex.generated.h"

UENUM(meta = (PythonType))
enum class ENSMMeshIndexSelectionMode
{
	// The mesh index comes from the distribution, ranges and arrays select each index with equal probability
	Standard,
	// The mesh index is selected from a list of mesh indices where each entry has a relative weight
	Weighted,
};

USTRUCT()
struct FNiagaraStatelessMeshIndexWeight
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (ClampMin = "0"))
	int32 MeshIndex = 0;

	/* Relative weight, the probability of this entry is its weight divided by the sum of all weights. */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (ClampMin = "0.0"))
	float Weight = 1.0f;
};

// Sets the mesh index to use with mesh renderers
UCLASS(MinimalAPI, EditInlineNew, meta = (DisplayName = "Mesh Index", NiagaraStatelessCategory = "Renderer"))
class UNiagaraStatelessModule_MeshIndex : public UNiagaraStatelessModule
{
	GENERATED_BODY()

public:
	using FParameters = NiagaraStateless::FMeshIndexModule_ShaderParameters;

	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (SegmentedDisplay))
	ENSMMeshIndexSelectionMode SelectionMode = ENSMMeshIndexSelectionMode::Standard;

	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (EditConditionHides, EditCondition = "SelectionMode == ENSMMeshIndexSelectionMode::Standard", DistributionLookupValueEnumPath = "/Script/Niagara.ENiagaraDistributionIndexLookupValueMode"))
	FNiagaraDistributionRangeInt MeshIndex = FNiagaraDistributionRangeInt(0);

	/* Mesh indices to select from, the probability of each entry is its weight divided by the sum of all weights. */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (EditConditionHides, EditCondition = "SelectionMode == ENSMMeshIndexSelectionMode::Weighted"))
	TArray<FNiagaraStatelessMeshIndexWeight> MeshIndexWeights;

	virtual void BuildEmitterData(const FNiagaraStatelessEmitterDataBuildContext& BuildContext) const override;
	virtual void BuildShaderParameters(FNiagaraStatelessShaderParametersBuilder& ShaderParametersBuilder) const override;
	virtual void SetShaderParameters(const FNiagaraStatelessSetShaderParameterContext& SetShaderParameterContext) const override;

	virtual void Serialize(FArchive& Ar) override;

#if WITH_EDITOR
	virtual bool CanDisableModule() const override { return true; }
#endif
#if WITH_EDITORONLY_DATA
	virtual const TCHAR* GetShaderTemplatePath() const override;
	virtual void GetOutputVariables(TArray<FNiagaraVariableBase>& OutVariables, EVariableFilter Filter) const override;
	virtual void PostLoad() override;

private:
	UPROPERTY()
	TArray<float> MeshIndexWeight_DEPRECATED;
#endif
};
