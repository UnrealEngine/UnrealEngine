// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Converters/Modules/CascadeMeshRotationRateShared.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Location/ParticleModuleLocationEmitter.h"
#include "Particles/ParticleEmitter.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/ParticleSystem.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"

#include "NiagaraDataInterfaceCascadeEmitterParticles.h"
#include "NiagaraDataInterfaceParticleRead.h"

class FCascadeLocationEmitterConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleLocationEmitter::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeLocationEmitterConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleLocationEmitter* Module = CastChecked<UParticleModuleLocationEmitter>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		// The Particle Attribute Reader can't read across sim targets, Cascade had no such restriction.
		UParticleEmitter* SourceEmitter = nullptr;
		if (const UParticleSystem* ParticleSystem = Module->GetTypedOuter<UParticleSystem>())
		{
			for (UParticleEmitter* CascadeEmitter : ParticleSystem->Emitters)
			{
				if (CascadeEmitter != nullptr && CascadeEmitter->EmitterName == Module->EmitterName)
				{
					SourceEmitter = CascadeEmitter;
					break;
				}
			}
		}

		// Cascade's module does nothing without its source emitter, and a reader bound to a missing emitter only adds a warning.
		if (SourceEmitter == nullptr)
		{
			Emitter->Log(FString::Printf(TEXT("Location Emitter source \"%ls\" was not found in the particle system; the module was not converted, as Cascade leaves the particle untouched."), *Module->EmitterName.ToString()), ENiagaraMessageSeverity::Warning);
			return;
		}

		const UParticleLODLevel* SourceLod = SourceEmitter->GetLODLevel(0);
		const bool bSourceGpu = SourceLod != nullptr && SourceLod->TypeDataModule != nullptr && SourceLod->TypeDataModule->IsA<UParticleModuleTypeDataGpu>();
		const bool bReaderGpu = Args.TypeDataModule != nullptr && Args.TypeDataModule->IsA<UParticleModuleTypeDataGpu>();
		if (bSourceGpu && !bReaderGpu)
		{
			Emitter->Log(FString::Printf(TEXT("Location Emitter source \"%ls\" is GPU but this emitter is CPU; a CPU emitter can't read GPU particles. Put both emitters on the same sim target."), *Module->EmitterName.ToString()), ENiagaraMessageSeverity::Error);
		}

		// Cascade moves a source particle into this emitter's space (component transform); the module copies it as is.
		const bool bSourceLocal = SourceLod != nullptr && SourceLod->RequiredModule != nullptr && SourceLod->RequiredModule->bUseLocalSpace;
		const bool bReceiverLocal = Args.RequiredModule != nullptr && Args.RequiredModule->bUseLocalSpace;
		const bool bConvertSpace = bSourceLocal != bReceiverLocal;

		// The Particle Attribute Reader can't read a CPU source from a GPU emitter, so that case reads through Cascade Emitter
		// Particles, which hands the CPU source's particles to the GPU each frame, as Cascade's GPU emitters spawned on the CPU.
		const bool bCpuSourceForGpu = !bSourceGpu && bReaderGpu;
		UCascadeConvScriptContext* LocationEmitterScript = nullptr;
		UCascadeConvScriptInput* ReaderInput = nullptr;
		if (bCpuSourceForGpu)
		{
			LocationEmitterScript = Emitter->AddUniqueModuleScript(
				TEXT("CascadeLocationEmitterFromCpu"),
				FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_CascadeLocationEmitterFromCpu)),
				ECascadeConvScriptExecutionCategory::ParticleSpawn
			);
			UNiagaraDataInterfaceCascadeEmitterParticles* EmitterParticles = NewObject<UNiagaraDataInterfaceCascadeEmitterParticles>();
			EmitterParticles->SourceEmitter = Module->EmitterName;
			ReaderInput = CreateScriptInputDI(EmitterParticles);
			LocationEmitterScript->SetParameter(TEXT("EmitterParticles"), ReaderInput);
			LocationEmitterScript->SetParameter(TEXT("RandomValue"), CreateScriptInputRandomRangeFloat(0.0f, 1.0f));
		}
		else
		{
			LocationEmitterScript = Emitter->AddUniqueModuleScript(
				TEXT("EmitterInitialLocation"),
				FCascadeConvCreateScriptContextArgs(CreateAssetData(TEXT("/CascadeNiagaraConverterV2/Modules/EmitterInitialLocation.EmitterInitialLocation"))),
				ECascadeConvScriptExecutionCategory::ParticleSpawn
			);
			UNiagaraDataInterfaceParticleRead* ParticleReader = NewObject<UNiagaraDataInterfaceParticleRead>();
			ParticleReader->EmitterBinding.EmitterName = Module->EmitterName;
			ReaderInput = CreateScriptInputDI(ParticleReader);
			LocationEmitterScript->SetParameter(TEXT("ParticleReader"), ReaderInput);
		}
		if (LocationEmitterScript == nullptr)
		{
			return;
		}
		// The source's Niagara name is only known once it converts, which may be after this emitter.
		if (UCascadeConvSystemContext* Conversion = GetActiveConversion())
		{
			Conversion->BindSourceEmitterName(ReaderInput, SourceEmitter);
		}

		LocationEmitterScript->SetParameter(TEXT("SelectionMethod"), CreateScriptInputInt(Module->SelectionMethod));

		if (Module->InheritSourceVelocity)
		{
			LocationEmitterScript->SetParameter(TEXT("InheritSourceVelocity"), CreateScriptInputBool(true));
			LocationEmitterScript->SetParameter(TEXT("InheritSourceVelocityScale"), CreateScriptInputFloat(Module->InheritSourceVelocityScale));
		}

		if (Module->bInheritSourceRotation)
		{
			LocationEmitterScript->SetParameter(TEXT("bInheritSourceRotation"), CreateScriptInputBool(true));
			LocationEmitterScript->SetParameter(TEXT("InheritSourceRotationScale"), CreateScriptInputFloat(Module->InheritSourceRotationScale));
			CascadeConvMeshRotation::ApplyLockedAxisSpin(Args);
		}

		if (bConvertSpace)
		{
			// Park the particle on a sentinel the module only overwrites when it finds a source particle, then either restore
			// it or move the found position into this emitter's space.
			const FName ModuleName(LocationEmitterScript->GetModuleName());
			Emitter->SetParameterBeforeModule(ModuleName, PrePositionName, CreateScriptInputLinkedParameter(TEXT("Particles.Position"), ECascadeConvScriptInputType::Position));
			Emitter->SetParameterBeforeModule(ModuleName, TEXT("Particles.Position"), VectorAsPosition(CreateScriptInputVector(FVector(SentinelCoordinate))));
			Emitter->SetParameterAfterModule(ModuleName, TEXT("Particles.Position"), MakeSourceToReceiverPosition(bSourceLocal));
		}
	}

private:
	static constexpr const TCHAR* PrePositionName = TEXT("Particles.CascadeLocationEmitterPrePosition");
	static constexpr double SentinelCoordinate = 1.0e15;

	static UCascadeConvScriptInput* PositionAsVector(UCascadeConvScriptInput* Position)
	{
		using namespace CascadeConv;

		UCascadeConvScriptContext* Script = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_PosToVec)));
		Script->SetParameter(TEXT("Input Position"), Position);
		return CreateScriptInputDynamic(Script, ECascadeConvScriptInputType::Vec3);
	}

	static UCascadeConvScriptInput* VectorAsPosition(UCascadeConvScriptInput* Vector)
	{
		using namespace CascadeConv;

		UCascadeConvScriptContext* Script = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_VecToPos)));
		Script->SetParameter(TEXT("Input Position"), Vector);
		return CreateScriptInputDynamic(Script, ECascadeConvScriptInputType::Position);
	}

	static UCascadeConvScriptInput* MakeSourceToReceiverPosition(bool bSourceLocal)
	{
		using namespace CascadeConv;

		UCascadeConvScriptContext* TransformScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_TransformPosition)));
		TransformScript->SetParameter(TEXT("Position"), CreateScriptInputLinkedParameter(TEXT("Particles.Position"), ECascadeConvScriptInputType::Position));
		TransformScript->SetParameter(TEXT("Source Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, bSourceLocal ? TEXT("Local") : TEXT("World")));
		TransformScript->SetParameter(TEXT("Destination Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, bSourceLocal ? TEXT("World") : TEXT("Local")));

		// A failed lookup leaves the particle exactly on the sentinel, so one component tells.
		UCascadeConvScriptContext* ChannelScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_FloatFromVector)));
		ChannelScript->SetParameter(TEXT("Vector"), PositionAsVector(CreateScriptInputLinkedParameter(TEXT("Particles.Position"), ECascadeConvScriptInputType::Position)));
		ChannelScript->SetParameter(TEXT("Channel"), CreateScriptInputEnum(CascadeConvPaths::Enum_Vector3Channels, TEXT("Z")));
		UCascadeConvScriptContext* MissedScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_SetBoolByFloatComparison)));
		MissedScript->SetParameter(TEXT("A"), CreateScriptInputDynamic(ChannelScript, ECascadeConvScriptInputType::Float));
		MissedScript->SetParameter(TEXT("ComparisonType"), CreateScriptInputEnum(CascadeConvPaths::Enum_BooleanLogicOps, TEXT("Greater Than")));
		MissedScript->SetParameter(TEXT("B"), CreateScriptInputFloat(float(0.5 * SentinelCoordinate)));

		UCascadeConvScriptContext* SelectScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MakeCustomVectorFromBool)));
		SelectScript->SetParameter(TEXT("Bool"), CreateScriptInputDynamic(MissedScript, ECascadeConvScriptInputType::Bool));
		SelectScript->SetParameter(TEXT("True Vector"), PositionAsVector(CreateScriptInputLinkedParameter(PrePositionName, ECascadeConvScriptInputType::Position)));
		SelectScript->SetParameter(TEXT("False Vector"), PositionAsVector(CreateScriptInputDynamic(TransformScript, ECascadeConvScriptInputType::Position)));
		return VectorAsPosition(CreateScriptInputDynamic(SelectScript, ECascadeConvScriptInputType::Vec3));
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeLocationEmitterConverter()
{
	return MakeUnique<FCascadeLocationEmitterConverter>();
}
