// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "NiagaraDataInterfaceSkeletalMesh.h"
#include "Particles/Location/ParticleModuleLocationSkelVertSurface.h"

class FCascadeLocationSkelVertSurfaceConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleLocationSkelVertSurface::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeLocationSkelVertSurfaceConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleLocationSkelVertSurface* Module = CastChecked<UParticleModuleLocationSkelVertSurface>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		const ECascadeConvScriptExecutionCategory ExecCategory = Module->bUpdatePositionEachFrame ? ECascadeConvScriptExecutionCategory::ParticleUpdate : ECascadeConvScriptExecutionCategory::ParticleSpawn;

		UCascadeConvScriptContext* SkelLocScript = Emitter->FindOrAddModuleScript(
			TEXT("SkeletalMeshLocation"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SkeletalMeshLocation), FCascadeConvScriptVersion(1, 1)),
			ExecCategory);

		const TCHAR* MeshSamplingType = (Module->SourceType == VERTSURFACESOURCE_Vert) ? TEXT("Surface (Vertices)") : TEXT("Surface (Triangles)");
		SkelLocScript->SetParameter(TEXT("Mesh Sampling Type"), CreateScriptInputEnum(CascadeConvPaths::Enum_SkelSamplingModeFull, MeshSamplingType));

		// Surface sampling requires CPU access.
		Emitter->SetSimTarget(ENiagaraSimTarget::CPUSim);

		SkelLocScript->SetParameter(TEXT("Sampled Position Offset"), CreateScriptInputVector(Module->UniversalOffset));

		UNiagaraDataInterfaceSkeletalMesh* SkelDI = NewObject<UNiagaraDataInterfaceSkeletalMesh>();
#if WITH_EDITORONLY_DATA
		SkelDI->PreviewMesh = Module->EditorSkelMesh;
#endif
		SkelLocScript->SetParameter(TEXT("Skeletal Mesh"), CreateScriptInputDI(SkelDI));

		SkelLocScript->SetParameter(TEXT("Velocity Sampling"), CreateScriptInputEnum(CascadeConvPaths::Enum_AttributeSamplingApplyOutput, Module->bInheritBoneVelocity ? TEXT("Apply") : TEXT("Output")));
		if (Module->bInheritBoneVelocity)
		{
			SkelLocScript->SetParameter(TEXT("Inherit Velocity (Scale)"), CreateScriptInputFloat(Module->InheritVelocityScale));
		}

		SkelLocScript->SetParameter(TEXT("Orientation Sampling"), CreateScriptInputEnum(CascadeConvPaths::Enum_AttributeSamplingApplyOutput, Module->bOrientMeshEmitters ? TEXT("Apply") : TEXT("Output")));
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeLocationSkelVertSurfaceConverter()
{
	return MakeUnique<FCascadeLocationSkelVertSurfaceConverter>();
}
