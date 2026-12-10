// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Conversion/CascadeNiagaraUtils.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Location/ParticleModuleLocationPrimitiveTriangle.h"

// Triangle location -> the bespoke CascadeLocationTriangle module, which picks the point as Cascade does, then the offset is
// moved into simulation space and added to the position.
class FCascadeLocationTriangleConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleLocationPrimitiveTriangle::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeLocationTriangleConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleLocationPrimitiveTriangle* Module = CastChecked<UParticleModuleLocationPrimitiveTriangle>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		// Module names keep no "_N" suffix, which FName splits off, so each triangle's position set finds its own module.
		const int32 InstanceIndex = Emitter->NextModuleInstanceIndex(TEXT("CascadeLocationTriangleCount"));
		const FString ScriptName = InstanceIndex == 0 ? FString(TEXT("CascadeLocationTriangle")) : FString::Printf(TEXT("CascadeLocationTriangle%d"), InstanceIndex + 1);
		UCascadeConvScriptContext* TriangleScript = Emitter->AddUniqueModuleScript(ScriptName, FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_CascadeLocationTriangle)), ECascadeConvScriptExecutionCategory::ParticleSpawn);
		if (TriangleScript == nullptr)
		{
			return;
		}

		TriangleScript->SetParameter(TEXT("StartOffset"), CreateScriptInputForDistribution(Module->StartOffset.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
		TriangleScript->SetParameter(TEXT("Height"), CreateScriptInputForDistribution(Module->Height.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
		TriangleScript->SetParameter(TEXT("Angle"), CreateScriptInputForDistribution(Module->Angle.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
		TriangleScript->SetParameter(TEXT("Thickness"), CreateScriptInputForDistribution(Module->Thickness.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
		for (const TCHAR* RandomName : { TEXT("Weight0"), TEXT("Weight1"), TEXT("Weight2"), TEXT("ThicknessRandom") })
		{
			TriangleScript->SetParameter(RandomName, CreateScriptInputRandomRangeFloat(0.0f, 1.0f));
		}

		// Cascade moves the offset by EmitterToSimulation: the Required module's rotation, then the component's for world space.
		UCascadeConvScriptInput* Offset = CreateScriptInputLinkedParameter(TEXT("Particles.CascadeTriangleOffset"), ECascadeConvScriptInputType::Vec3);
		UCascadeConvScriptContext* AddScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddVectorToPosition)));
		AddScript->SetParameter(TEXT("Position"), CreateScriptInputLinkedParameter(TEXT("Particles.Position"), ECascadeConvScriptInputType::Position));
		AddScript->SetParameter(TEXT("Vector"), Utils::TransformLocalToSimulation(Utils::RotateByEmitterRotation(Offset, Args.RequiredModule)));
		Emitter->SetParameterAfterModule(FName(TriangleScript->GetModuleName()), TEXT("Particles.Position"), CreateScriptInputDynamic(AddScript, ECascadeConvScriptInputType::Position));
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeLocationTriangleConverter()
{
	return MakeUnique<FCascadeLocationTriangleConverter>();
}
