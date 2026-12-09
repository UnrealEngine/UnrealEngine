// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
		// Cascade places surface particles at a random triangle's centroid, and with bUpdatePositionEachFrame keeps them on
		// that triangle's centroid. Skeletal Mesh Location scatters over the triangle, so it only outputs and the
		// CascadeSkelSurfaceCentroid modules write the position.
		const bool bSurfaceCentroid = Module->SourceType == VERTSURFACESOURCE_Surface;
		if (bSurfaceCentroid)
		{
			SkelLocScript->SetParameter(TEXT("Position Sampling"), CreateScriptInputEnum(CascadeConvPaths::Enum_SkelMeshPositionSamplingMode, TEXT("Output")));
		}

		// Surface sampling requires CPU access.
		Emitter->SetSimTarget(ENiagaraSimTarget::CPUSim);

		SkelLocScript->SetParameter(TEXT("Sampled Position Offset"), CreateScriptInputVector(Module->UniversalOffset));

		UNiagaraDataInterfaceSkeletalMesh* SkelDI = NewObject<UNiagaraDataInterfaceSkeletalMesh>();
#if WITH_EDITORONLY_DATA
		SkelDI->PreviewMesh = Module->EditorSkelMesh;
#endif

		// Pick the source mesh the same way Bone/Socket Location does.
		SkelDI->SourceMode = ENDISkeletalMesh_SourceMode::AttachParentOrUserParameter;
		if (!Module->SkelMeshActorParamName.IsNone())
		{
			UCascadeConvSystemContext* Ctx = GetActiveConversion();
			const FString UserName = TEXT("User.") + Module->SkelMeshActorParamName.ToString();
			const FNiagaraTypeDefinition ObjectType(UObject::StaticClass());
			if (Ctx != nullptr && Ctx->RegisterUserParameter(UserName, ObjectType, TConstArrayView<uint8>()))
			{
				SkelDI->MeshUserParameter.Parameter = FNiagaraVariable(ObjectType, FName(*UserName));
			}
			else
			{
				Emitter->Log(FString::Printf(TEXT("Skel Vert/Surface Location: user parameter \"%ls\" already exists with another type, so only the attach parent can supply the source mesh."), *UserName), ENiagaraMessageSeverity::Warning);
			}
		}

		// Cascade kills the particle at spawn when the mesh is missing; Skeletal Mesh Location would keep it. Each module
		// gets its own guard, chained so any missing mesh flags the particle, and Kill Particles removes it on its first
		// update as Cascade does, whatever the emitter's lifetime settings.
		const int32 GuardIndex = Emitter->NextModuleInstanceIndex(TEXT("CascadeSkelMeshRequireMesh"));
		UCascadeConvScriptContext* RequireMeshScript = Emitter->FindOrAddModuleScript(
			GuardIndex == 0 ? FString(TEXT("CascadeSkelMeshRequireMesh")) : FString::Printf(TEXT("CascadeSkelMeshRequireMesh_%d"), GuardIndex),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_CascadeSkelMeshRequireMesh)),
			ECascadeConvScriptExecutionCategory::ParticleSpawn);
		RequireMeshScript->SetParameter(TEXT("SkeletalMesh"), CreateScriptInputDI(DuplicateObject<UNiagaraDataInterfaceSkeletalMesh>(SkelDI, GetTransientPackage())));
		if (GuardIndex > 0)
		{
			RequireMeshScript->SetPreserveStackOrder(true);
			RequireMeshScript->SetParameter(TEXT("PreviouslyMissing"), CreateScriptInputLinkedParameter(TEXT("Particles.CascadeSkelMeshMissing"), ECascadeConvScriptInputType::Bool));
		}
		UCascadeConvScriptContext* KillScript = Emitter->FindOrAddModuleScript(
			TEXT("CascadeSkelMeshKillMissing"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_KillParticles)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);
		KillScript->SetParameter(TEXT("Kill Particles"), CreateScriptInputLinkedParameter(TEXT("Particles.CascadeSkelMeshMissing"), ECascadeConvScriptInputType::Bool));

		if (bSurfaceCentroid)
		{
			UCascadeConvScriptContext* CentroidScript = Emitter->FindOrAddModuleScript(
				GuardIndex == 0 ? FString(TEXT("CascadeSkelSurfaceCentroid")) : FString::Printf(TEXT("CascadeSkelSurfaceCentroid_%d"), GuardIndex),
				FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_CascadeSkelSurfaceCentroid)),
				ECascadeConvScriptExecutionCategory::ParticleSpawn);
			CentroidScript->SetPreserveStackOrder(true);
			CentroidScript->SetParameter(TEXT("SkeletalMesh"), CreateScriptInputDI(DuplicateObject<UNiagaraDataInterfaceSkeletalMesh>(SkelDI, GetTransientPackage())));
			CentroidScript->SetParameter(TEXT("UniversalOffset"), CreateScriptInputVector(Module->UniversalOffset));
			UCascadeConvScriptContext* RandScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_RandomRangeFloat)));
			RandScript->SetParameter(TEXT("Minimum"), CreateScriptInputFloat(0.0f));
			RandScript->SetParameter(TEXT("Maximum"), CreateScriptInputFloat(1.0f));
			CentroidScript->SetParameter(TEXT("RandomValue"), CreateScriptInputDynamic(RandScript, ECascadeConvScriptInputType::Float));

			if (Module->bUpdatePositionEachFrame)
			{
				UCascadeConvScriptContext* CentroidUpdateScript = Emitter->FindOrAddModuleScript(
					GuardIndex == 0 ? FString(TEXT("CascadeSkelSurfaceCentroidUpdate")) : FString::Printf(TEXT("CascadeSkelSurfaceCentroidUpdate_%d"), GuardIndex),
					FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_CascadeSkelSurfaceCentroidUpdate)),
					ECascadeConvScriptExecutionCategory::ParticleUpdate);
				CentroidUpdateScript->SetPreserveStackOrder(true);
				CentroidUpdateScript->SetParameter(TEXT("SkeletalMesh"), CreateScriptInputDI(DuplicateObject<UNiagaraDataInterfaceSkeletalMesh>(SkelDI, GetTransientPackage())));
				CentroidUpdateScript->SetParameter(TEXT("UniversalOffset"), CreateScriptInputVector(Module->UniversalOffset));
			}
		}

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
