// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraStatelessModule_KillBox.h"

#include "Stateless/NiagaraStatelessDrawDebugContext.h"
#include "Stateless/NiagaraStatelessModuleShaderParameters.h"
#include "Stateless/NiagaraStatelessParticleSimContext.h"

namespace NSMKillBoxPrivate
{
	struct FModuleBuiltData
	{
		int32							PositionVariableOffset = INDEX_NONE;
		FNiagaraStatelessRangeVector3	OriginRange;
		FNiagaraStatelessRangeVector3	ExtentsRange;
		int32							EnabledParameterOffset = INDEX_NONE;
		uint32							EnabledDefault = 1;
	};

	static void ParticleSimulate(const NiagaraStateless::FParticleSimulationContext& ParticleSimulationContext)
	{
		using namespace NiagaraStateless;

		const UNiagaraStatelessModule_KillBox::FParameters* ShaderParameters = ParticleSimulationContext.ReadParameterNestedStruct<UNiagaraStatelessModule_KillBox::FParameters>();
		if (ShaderParameters->KillBox_Enabled == 0)
		{
			return;
		}

		const FModuleBuiltData* ModuleBuiltData = ParticleSimulationContext.ReadBuiltData<FModuleBuiltData>();
		int32* ParticleAlive = ParticleSimulationContext.GetParticleAlive();

		bool bAnyKilled = false;
		for (uint32 i = 0; i < ParticleSimulationContext.GetNumInstances(); ++i)
		{
			const FVector3f Position = ParticleSimulationContext.ReadParticleVariable(ModuleBuiltData->PositionVariableOffset, i, FVector3f::ZeroVector);
			const FVector3f RelativePosition = Position - ShaderParameters->KillBox_Origin;
			const FVector3f AbsRelativePosition = RelativePosition.GetAbs();

			bool bInKillBox = true;
			bInKillBox &= (AbsRelativePosition.X < ShaderParameters->KillBox_Extents.X);
			bInKillBox &= (AbsRelativePosition.Y < ShaderParameters->KillBox_Extents.Y);
			bInKillBox &= (AbsRelativePosition.Z < ShaderParameters->KillBox_Extents.Z);

			bAnyKilled |= bInKillBox;
			ParticleAlive[i] &= bInKillBox ? 0 : 0xffffffff;
		}
		ParticleSimulationContext.SetNeedsParticleKillCompaction(bAnyKilled);
	}
}

void UNiagaraStatelessModule_KillBox::PostInitProperties()
{
	Super::PostInitProperties();

#if WITH_EDITORONLY_DATA
	if (HasAnyFlags(RF_ClassDefaultObject) == false)
	{
		IsEnabled.SetUsage(ENiagaraParameterBindingUsage::NotParticle);
		IsEnabled.SetAllowedTypeDefinitions({ FNiagaraTypeDefinition::GetBoolDef() });
		IsEnabled.SetDefaultParameter(FNiagaraTypeDefinition::GetBoolDef(), FNiagaraBool(true));
	}
#endif
}

void UNiagaraStatelessModule_KillBox::BuildEmitterData(const FNiagaraStatelessEmitterDataBuildContext& BuildContext) const
{
	using namespace NSMKillBoxPrivate;

	FModuleBuiltData* BuiltData = BuildContext.AllocateBuiltData<FModuleBuiltData>();
	if (!IsModuleEnabled())
	{
		return;
	}

	const FNiagaraStatelessGlobals& StatelessGlobals = FNiagaraStatelessGlobals::Get();
	BuiltData->PositionVariableOffset	= BuildContext.FindParticleVariableIndex(StatelessGlobals.PositionVariable);
	BuiltData->OriginRange				= BuildContext.ConvertDistributionToRange(BoxOrigin, FVector3f::ZeroVector);
	BuiltData->ExtentsRange				= BuildContext.ConvertDistributionToRange(BoxExtents, FVector3f::ZeroVector);
	BuiltData->EnabledParameterOffset	= BuildContext.AddRendererBinding(IsEnabled);
	BuiltData->EnabledDefault			= IsEnabled.GetDefaultValue<FNiagaraBool>().GetValue() ? 1u : 0u;

	BuildContext.AddParticleSimulationExecSimulate(&ParticleSimulate);
}

void UNiagaraStatelessModule_KillBox::BuildShaderParameters(FNiagaraStatelessShaderParametersBuilder& ShaderParametersBuilder) const
{
	ShaderParametersBuilder.AddParameterNestedStruct<FParameters>();
}

void UNiagaraStatelessModule_KillBox::SetShaderParameters(const FNiagaraStatelessSetShaderParameterContext& SetShaderParameterContext) const
{
	using namespace NSMKillBoxPrivate;

	const FModuleBuiltData* ModuleBuiltData = SetShaderParameterContext.ReadBuiltData<FModuleBuiltData>();

	FParameters* Parameters = SetShaderParameterContext.GetParameterNestedStruct<FParameters>();
	Parameters->KillBox_Origin	= SetShaderParameterContext.ConvertRangeToValue(ModuleBuiltData->OriginRange);
	Parameters->KillBox_Extents	= SetShaderParameterContext.ConvertRangeToValue(ModuleBuiltData->ExtentsRange);
	Parameters->KillBox_Enabled	= SetShaderParameterContext.GetRendererParameterValue<uint32>(ModuleBuiltData->EnabledParameterOffset, ModuleBuiltData->EnabledDefault);
}

#if WITH_EDITOR
void UNiagaraStatelessModule_KillBox::DrawDebug(const FNiagaraStatelessDrawDebugContext& DrawDebugContext) const
{
	const FVector3f Origin = BoxOrigin.CalculateRange(FVector3f::ZeroVector).Min;
	const FVector3f Extents = BoxExtents.CalculateRange(FVector3f::ZeroVector).Min;
	DrawDebugContext.DrawBox(DrawDebugContext.TransformPosition(Origin), FQuat::Identity, FVector(Extents));
}
#endif

#if WITH_EDITORONLY_DATA
const TCHAR* UNiagaraStatelessModule_KillBox::GetShaderTemplatePath() const
{
	return TEXT("/Plugin/NiagaraLightweight/Private/Modules/NiagaraStatelessModule_KillBox.ush");
}
#endif
