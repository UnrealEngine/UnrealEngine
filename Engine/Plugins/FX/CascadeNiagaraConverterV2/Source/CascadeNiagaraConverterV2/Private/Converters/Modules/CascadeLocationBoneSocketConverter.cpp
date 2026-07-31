// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "NiagaraDataInterfaceArrayFloat.h"
#include "NiagaraDataInterfaceSkeletalMesh.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSocket.h"
#include "Particles/Location/ParticleModuleLocationBoneSocket.h"

// Uses the SkeletalMeshLocation module driven by a SkeletalMesh data interface. Cascade's per-socket offsets are
// reproduced with a SelectVectorFromArray dynamic input indexed by a per-particle index (UniqueID % Count, wrapped).
class FCascadeLocationBoneSocketConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleLocationBoneSocket::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeLocationBoneSocketConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleLocationBoneSocket* Module = CastChecked<UParticleModuleLocationBoneSocket>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		const bool bUpdateEachFrame = Module->bUpdatePositionEachFrame != 0;
		const ECascadeConvScriptExecutionCategory ExecCategory = bUpdateEachFrame ? ECascadeConvScriptExecutionCategory::ParticleUpdate : ECascadeConvScriptExecutionCategory::ParticleSpawn;

		UCascadeConvScriptContext* SkelLocScript = Emitter->FindOrAddModuleScript(
			TEXT("SkeletalMeshLocation"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SkeletalMeshLocation), FCascadeConvScriptVersion(1, 1)),
			ExecCategory);

		UNiagaraDataInterfaceSkeletalMesh* SkelDI = NewObject<UNiagaraDataInterfaceSkeletalMesh>();

		const bool bSampleBones = Module->SourceType == BONESOCKETSOURCE_Bones;
		const TCHAR* SampleModeParamName = bSampleBones ? TEXT("Bone Sampling Mode") : TEXT("Socket Sampling Mode");
		const TCHAR* SampleModeEnumPath = bSampleBones ? CascadeConvPaths::Enum_BoneSamplingMode : CascadeConvPaths::Enum_SocketSamplingMode;
		if (bSampleBones)
		{
			SkelLocScript->SetParameter(TEXT("Mesh Sampling Type"), CreateScriptInputEnum(CascadeConvPaths::Enum_SkelSamplingModeFull, TEXT("Skeleton (Bones)")));
		}
		else
		{
			SkelLocScript->SetParameter(TEXT("Mesh Sampling Type"), CreateScriptInputEnum(CascadeConvPaths::Enum_SkelSamplingModeFull, TEXT("Skeleton (Sockets)")));
		}

		// UniversalOffset applies to every bone/socket (the offset Cascade adds that a bare conversion omits).
		SkelLocScript->SetParameter(TEXT("Sampled Position Offset"), CreateScriptInputVector(Module->UniversalOffset));

		// Gather filtered bone/socket names + per-entry offsets.
		const bool bSamplingAll = Module->SourceLocations.Num() == 0;
		TArray<FName> LocationNames;
		TArray<FVector> LocationOffsets;
		bool bHasPerLocationOffsets = false;
		for (const FLocationBoneSocketInfo& SourceLocation : Module->SourceLocations)
		{
			LocationNames.Add(SourceLocation.BoneSocketName);
			LocationOffsets.Add(SourceLocation.Offset);
			bHasPerLocationOffsets |= !SourceLocation.Offset.IsNearlyZero();
		}
		if (!bSamplingAll)
		{
			if (bSampleBones) { SkelDI->FilteredBones = LocationNames; }
			else { SkelDI->FilteredSockets = LocationNames; }
		}
		else if (!bSampleBones)
		{
			// Cascade samples all sockets when no sockets are listed, but SkeletalMeshLocation has no "all sockets"
			// mode (unlike bones), so reproduce it by filtering on every socket the mesh defines.
#if WITH_EDITORONLY_DATA
			if (Module->EditorSkelMesh != nullptr)
			{
				for (const USkeletalMeshSocket* Socket : Module->EditorSkelMesh->GetActiveSocketList())
				{
					if (Socket != nullptr) { SkelDI->FilteredSockets.Add(Socket->SocketName); }
				}
			}
#endif
			if (SkelDI->FilteredSockets.Num() == 0)
			{
				Emitter->Log(TEXT("Bone/Socket Location samples all sockets, but none could be enumerated from the mesh; the converted emitter samples no sockets. Specify sockets explicitly."), ENiagaraMessageSeverity::Warning);
			}
		}

		// Cascade's per-entry offsets require deterministic (sequential) selection so each particle's index maps to
		// the same array slot for both position and offset.
		ELocationBoneSocketSelectionMethod SelectionMethod = Module->SelectionMethod;
		const bool bNeedOffsets = bHasPerLocationOffsets && !bSamplingAll;
		if (bNeedOffsets)
		{
			SelectionMethod = BONESOCKETSEL_Sequential;
		}

		// Sample mode = "<Direct|Random> (<All|Filtered> Bones|Sockets)".
		const FString ModePrefix = (SelectionMethod == BONESOCKETSEL_Sequential) ? TEXT("Direct ") : TEXT("Random ");
		FString ModePostfix;
		if (bSampleBones) { ModePostfix = bSamplingAll ? TEXT("(All Bones)") : TEXT("(Filtered Bones)"); }
		else { ModePostfix = TEXT("(Filtered Sockets)"); }
		SkelLocScript->SetParameter(SampleModeParamName, CreateScriptInputEnum(SampleModeEnumPath, ModePrefix + ModePostfix));

		// Inherit bone velocity (edit-condition gated on the module).
		if (Module->bInheritBoneVelocity)
		{
			SkelLocScript->SetParameter(TEXT("Inherit Velocity (Scale)"), CreateScriptInputFloat(Module->InheritVelocityScale), true, true);
		}
		else
		{
			SkelLocScript->SetParameter(TEXT("Inherit Velocity (Scale)"), CreateScriptInputFloat(1.0f), true, false);
		}

#if WITH_EDITORONLY_DATA
		SkelDI->PreviewMesh = Module->EditorSkelMesh;
#endif

		// Cascade picked the source mesh at runtime from a skeletal-mesh actor parameter. When enabled, expose that name
		// as an Object user parameter and bind the data interface to it so the mesh can still be chosen per-instance;
		// otherwise leave the data interface's own source in place and note that the parameter was skipped.
		if (!Module->SkelMeshActorParamName.IsNone())
		{
			UCascadeConvSystemContext* Ctx = GetActiveConversion();
			if (Ctx != nullptr && Ctx->ShouldBindActorParametersToUserParameters())
			{
				const FString UserName = TEXT("User.") + Module->SkelMeshActorParamName.ToString();
				const FNiagaraTypeDefinition ObjectType(UObject::StaticClass());
				Ctx->RegisterUserParameter(UserName, ObjectType, TConstArrayView<uint8>());
				SkelDI->MeshUserParameter.Parameter = FNiagaraVariable(ObjectType, FName(*UserName));
			}
			else
			{
				Emitter->Log(
					FString::Printf(TEXT("Cascade Bone/Socket Location used a skeletal-mesh actor parameter \"%ls\" to pick its source mesh at runtime; skipped (enable \"Expose actor parameters as Niagara user parameters\" to bind it)."), *Module->SkelMeshActorParamName.ToString()),
					ENiagaraMessageSeverity::Info);
			}
		}

		SkelLocScript->SetParameter(TEXT("Skeletal Mesh"), CreateScriptInputDI(SkelDI));

		// Per-particle index used for Direct selection (and offset lookup). Sequential uses Particles.UniqueID % Count
		// so the selection advances across spawn batches like Cascade's persistent counter (ExecIndex resets per spawn
		// group) and wraps into range.
		auto MakeSelectionIndex = [&](int32 Count) -> UCascadeConvScriptInput*
		{
			if (SelectionMethod == BONESOCKETSEL_Random)
			{
				UCascadeConvScriptContext* RandScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_RandomRangeInt)));
				RandScript->SetParameter(TEXT("Minimum"), CreateScriptInputInt(0));
				RandScript->SetParameter(TEXT("Maximum"), CreateScriptInputInt(FMath::Max(0, Count - 1)));
				return CreateScriptInputDynamic(RandScript, ECascadeConvScriptInputType::Int);
			}
			UCascadeConvScriptContext* ModScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_ModuloInt)));
			ModScript->SetParameter(TEXT("A"), CreateScriptInputLinkedParameter(TEXT("Particles.UniqueID"), ECascadeConvScriptInputType::Int));
			ModScript->SetParameter(TEXT("B"), CreateScriptInputInt(FMath::Max(1, Count)));
			return CreateScriptInputDynamic(ModScript, ECascadeConvScriptInputType::Int);
		};

		if (bNeedOffsets)
		{
			// Sequential index (UniqueID % Count), fed inline to both the bone/socket pick and the offset lookup so
			// they stay in sync without a shared particle attribute whose Set would have to precede this module.
			SkelLocScript->SetParameter(TEXT("Bone / Socket Index"), MakeSelectionIndex(LocationOffsets.Num()));

			// Sampled Position Offset = SelectVectorFromArray(offsets)[index], wrapping so the index stays in range.
			UCascadeConvScriptContext* SelectScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_SelectVectorFromArray)));
			SelectScript->SetParameter(TEXT("Array Sampling Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_ArraySamplingMode, TEXT("Direct Set")));
			SelectScript->SetParameter(TEXT("Direct Array Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_WrapClamp, TEXT("Wrap")));
			SelectScript->SetParameter(TEXT("Direct Array Index"), MakeSelectionIndex(LocationOffsets.Num()));

			// Cascade's effective offset is UniversalOffset + the per-entry offset, so bake UniversalOffset into each
			// array entry (this "Sampled Position Offset" set replaces the universal-only value set above).
			TArray<FVector> CombinedOffsets;
			CombinedOffsets.Reserve(LocationOffsets.Num());
			for (const FVector& Offset : LocationOffsets) { CombinedOffsets.Add(Module->UniversalOffset + Offset); }

			UNiagaraDataInterfaceArrayFloat3* OffsetArrayDI = NewObject<UNiagaraDataInterfaceArrayFloat3>();
			OffsetArrayDI->FloatData = CombinedOffsets;
			SelectScript->SetParameter(TEXT("Vector Selection Array"), CreateScriptInputDI(OffsetArrayDI));

			SkelLocScript->SetParameter(TEXT("Sampled Position Offset"), CreateScriptInputDynamic(SelectScript, ECascadeConvScriptInputType::Vec3));
		}
		else if (SelectionMethod == BONESOCKETSEL_Sequential && !bSamplingAll && LocationOffsets.Num() > 0)
		{
			SkelLocScript->SetParameter(TEXT("Bone / Socket Index"), MakeSelectionIndex(LocationOffsets.Num()));
		}

		SkelLocScript->SetParameter(TEXT("Orientation Sampling"), CreateScriptInputEnum(CascadeConvPaths::Enum_AttributeSamplingApplyOutput, TEXT("Output")));

		// --- Unsupported Cascade features (surfaced so they aren't silently dropped) ---
		if (Module->bInheritBoneVelocity && Module->NumPreSelectedIndices > 0 && bSamplingAll)
		{
			Emitter->Log(TEXT("Cascade Bone/Socket Location used pre-selected bone indices for velocity inheritance; Niagara has no equivalent mode and this is approximated by direct sampling."), ENiagaraMessageSeverity::Info);
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeLocationBoneSocketConverter()
{
	return MakeUnique<FCascadeLocationBoneSocketConverter>();
}
