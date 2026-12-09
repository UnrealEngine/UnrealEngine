// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Stateless/NiagaraStatelessModule.h"
#include "Stateless/NiagaraStatelessEmitterDataBuildContext.h"
#include "Stateless/NiagaraStatelessDrawDebugContext.h"
#include "Stateless/NiagaraStatelessModuleShaderParameters.h"
#include "Stateless/NiagaraStatelessParticleSimContext.h"
#include "NiagaraParameterBinding.h"

#include "NiagaraStatelessModule_KillBox.generated.h"

UCLASS(MinimalAPI, EditInlineNew, meta = (DisplayName = "Kill Box", NiagaraStatelessCategory = "Kill"))
class UNiagaraStatelessModule_KillBox : public UNiagaraStatelessModule
{
	GENERATED_BODY()

public:
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(FVector3f, KillBox_Origin)
		SHADER_PARAMETER(FVector3f, KillBox_Extents)
		SHADER_PARAMETER(uint32, KillBox_Enabled)
	END_SHADER_PARAMETER_STRUCT()

	// If the kill box is enabled or not
	UPROPERTY(EditAnywhere, Category = "Parameters")
	FNiagaraParameterBindingWithValue IsEnabled;

	// Box centre, either a constant or bound to a parameter.
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (DisableRangeDistribution))
	FNiagaraDistributionRangeVector3 BoxOrigin = FNiagaraDistributionRangeVector3(FVector3f::ZeroVector);

	// Box half-extents, either a constant or bound to a parameter.
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (DisableRangeDistribution))
	FNiagaraDistributionRangeVector3 BoxExtents = FNiagaraDistributionRangeVector3(FVector3f(100.0f));

	virtual void PostInitProperties() override;

	virtual void BuildEmitterData(const FNiagaraStatelessEmitterDataBuildContext& BuildContext) const override;
	virtual void BuildShaderParameters(FNiagaraStatelessShaderParametersBuilder& ShaderParametersBuilder) const override;
	virtual void SetShaderParameters(const FNiagaraStatelessSetShaderParameterContext& SetShaderParameterContext) const override;

#if WITH_EDITOR
	virtual bool CanDisableModule() const override { return true; }

	virtual bool CanDebugDraw() const override { return true; }
	virtual void DrawDebug(const FNiagaraStatelessDrawDebugContext& DrawDebugContext) const override;
#endif
#if WITH_EDITORONLY_DATA
	virtual const TCHAR* GetShaderTemplatePath() const override;
#endif
};
