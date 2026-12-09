// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Parameter/ParticleModuleParameterDynamic.h"

class FCascadeParameterDynamicConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleParameterDynamic::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeParameterDynamicConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleParameterDynamic* Module = CastChecked<UParticleModuleParameterDynamic>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		// Create spawn and/or update DynamicMaterialParameters scripts on demand (latest version — no pin).
		UCascadeConvScriptContext* SpawnScript = nullptr;
		UCascadeConvScriptContext* UpdateScript = nullptr;
		for (const FEmitterDynamicParameter& Param : Module->DynamicParams)
		{
			if (SpawnScript != nullptr && UpdateScript != nullptr) { break; }
			if (SpawnScript == nullptr && Param.bSpawnTimeOnly)
			{
				SpawnScript = Emitter->FindOrAddModuleScript(
					TEXT("DynamicParametersSpawn"),
					FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_DynamicMaterialParameters)),
					ECascadeConvScriptExecutionCategory::ParticleSpawn);
				SetFloatMode(SpawnScript);
			}
			else if (UpdateScript == nullptr && !Param.bSpawnTimeOnly)
			{
				UpdateScript = Emitter->FindOrAddModuleScript(
					TEXT("DynamicParametersUpdate"),
					FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_DynamicMaterialParameters)),
					ECascadeConvScriptExecutionCategory::ParticleUpdate);
				SetFloatMode(UpdateScript);
			}
		}

		int32 TargetIndex = 0;
		for (const FEmitterDynamicParameter& Param : Module->DynamicParams)
		{
			++TargetIndex;
			if (TargetIndex > 4)
			{
				Emitter->Log(TEXT("Cascade dynamic parameter script had more than 4 dynamic parameters!"), ENiagaraMessageSeverity::Error);
				return;
			}
			const FString ParamName = FString::Printf(TEXT("Index 0 Param %d"), TargetIndex);

			const bool bSpawn = Param.bSpawnTimeOnly;
			const bool bUpdate = !Param.bSpawnTimeOnly;

			FDistributionConversionOptions Options;
			// Per-entry: Cascade samples this dynamic parameter by emitter time when bUseEmitterTime, else particle age.
			Options.CurveIndex.Set<FName>(Param.bUseEmitterTime ? CascadeConvPaths::Attr_EmitterLoopedAge : CascadeConvPaths::Attr_ParticlesNormalizedAge);
			UDistribution* ParamDistribution = Param.ParamValue.Distribution;

			switch (Param.ValueMethod)
			{
			case EDPV_AutoSet:
				// Another module handles this entry; leave it disabled in both scripts.
				SetDynamicParam(SpawnScript, UpdateScript, false, false, ParamName, nullptr);
				break;

			case EDPV_UserSet:
				SetDynamicParam(SpawnScript, UpdateScript, bSpawn, bUpdate, ParamName, CreateScriptInputForDistribution(ParamDistribution, Options));
				break;

			case EDPV_VelocityX:
			case EDPV_VelocityY:
			case EDPV_VelocityZ:
			{
				const TCHAR* Channel = (Param.ValueMethod == EDPV_VelocityX) ? TEXT("X") : (Param.ValueMethod == EDPV_VelocityY) ? TEXT("Y") : TEXT("Z");
				UCascadeConvScriptInput* VelocityInput = MakeVelocityChannelInput(Channel);
				if (Param.bScaleVelocityByParamValue)
				{
					UCascadeConvScriptContext* MultiplyScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
					MultiplyScript->SetParameter(TEXT("A"), VelocityInput);
					MultiplyScript->SetParameter(TEXT("B"), CreateScriptInputForDistribution(ParamDistribution, Options));
					VelocityInput = CreateScriptInputDynamic(MultiplyScript, ECascadeConvScriptInputType::Float);
				}
				SetDynamicParam(SpawnScript, UpdateScript, bSpawn, bUpdate, ParamName, VelocityInput);
				break;
			}

			case EDPV_VelocityMag:
			{
				UCascadeConvScriptContext* MagScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_VectorLengthSafe)));
				MagScript->SetParameter(TEXT("Vector"), CreateScriptInputLinkedParameter(TEXT("Particles.Velocity"), ECascadeConvScriptInputType::Vec3));
				SetDynamicParam(SpawnScript, UpdateScript, bSpawn, bUpdate, ParamName, CreateScriptInputDynamic(MagScript, ECascadeConvScriptInputType::Float));
				break;
			}

			default:
				Emitter->Log(TEXT("Encountered unknown emitter dynamic parameter value type!"), ENiagaraMessageSeverity::Error);
				break;
			}
		}

		// Float mode enables all four channels by default; disable the slots Cascade doesn't drive so we don't
		// write stale values for them.
		for (int32 Slot = Module->DynamicParams.Num() + 1; Slot <= 4; ++Slot)
		{
			DisableSlot(SpawnScript, UpdateScript, FString::Printf(TEXT("Index 0 Param %d"), Slot));
		}
	}

private:
	static UCascadeConvScriptInput* MakeVelocityChannelInput(const TCHAR* ChannelName)
	{
		using namespace CascadeConv;
		UCascadeConvScriptContext* FloatFromVectorScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_FloatFromVector)));
		FloatFromVectorScript->SetParameter(TEXT("Vector"), CreateScriptInputLinkedParameter(TEXT("Particles.Velocity"), ECascadeConvScriptInputType::Vec3));
		FloatFromVectorScript->SetParameter(TEXT("Channel"), CreateScriptInputEnum(CascadeConvPaths::Enum_Vec3Channel, ChannelName));
		return CreateScriptInputDynamic(FloatFromVectorScript, ECascadeConvScriptInputType::Float);
	}

	// Put Index 0 into Float mode so the four "Index 0 Param N" floats are the active inputs (latest module).
	static void SetFloatMode(UCascadeConvScriptContext* Script)
	{
		using namespace CascadeConv;
		if (Script == nullptr) { return; }
		Script->SetParameter(TEXT("Write Parameter Index 0"), CreateScriptInputEnum(CascadeConvPaths::Enum_DynamicMaterialParametersInputMode, TEXT("Float")));
	}

	// Independently set (or disable) a parameter on the spawn and update scripts.
	static void SetDynamicParam(UCascadeConvScriptContext* SpawnScript, UCascadeConvScriptContext* UpdateScript, bool bInSpawn, bool bInUpdate, const FString& ParamName, UCascadeConvScriptInput* ParamInput)
	{
		SetForScript(SpawnScript, bInSpawn, ParamName, ParamInput);
		SetForScript(UpdateScript, bInUpdate, ParamName, ParamInput);
	}

	static void SetForScript(UCascadeConvScriptContext* Script, bool bSet, const FString& ParamName, UCascadeConvScriptInput* ParamInput)
	{
		using namespace CascadeConv;
		if (Script == nullptr) { return; }
		const bool bWrite = bSet && ParamInput != nullptr;
		// Each "Index 0 Param N" is gated by its IndexNFloatNWrite inline edit-condition toggle. Driving the param's
		// edit condition is what actually flips that toggle (writing the toggle input directly does not take).
		Script->SetParameter(ParamName, bWrite ? ParamInput : CreateScriptInputFloat(0.0f), true, bWrite);
	}

	// Disable a slot Cascade does not drive on both scripts (Float mode enables all four by default).
	static void DisableSlot(UCascadeConvScriptContext* SpawnScript, UCascadeConvScriptContext* UpdateScript, const FString& ParamName)
	{
		using namespace CascadeConv;
		if (SpawnScript != nullptr) { SpawnScript->SetParameter(ParamName, CreateScriptInputFloat(0.0f), true, false); }
		if (UpdateScript != nullptr) { UpdateScript->SetParameter(ParamName, CreateScriptInputFloat(0.0f), true, false); }
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeParameterDynamicConverter()
{
	return MakeUnique<FCascadeParameterDynamicConverter>();
}
