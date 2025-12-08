// Copyright Epic Games, Inc. All Rights Reserved.

#include "PreviewPropOp.h"

#include "SceneView.h"
#include "Retargeter/IKRetargetProcessor.h"

#if WITH_EDITOR
#include "PrimitiveDrawingUtils.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSequenceBase.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/EngineTypes.h"
#endif

#include "StaticMeshAttributes.h"
#include "AI/NavigationModifier.h"
#include "GeometryCollection/Facades/CollectionUVFacade.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PreviewPropOp)

#define LOCTEXT_NAMESPACE "PreviewPropOp"

const UClass* FIKRetargetPreviewPropOpSettings::GetControllerType() const
{
	return UIKRetargetPreviewPropController::StaticClass();
}

void FIKRetargetPreviewPropOpSettings::CopySettingsAtRuntime(const FIKRetargetOpSettingsBase* InSettingsToCopyFrom)
{
	static TArray<FName> PropertiesToIgnore = {"AttachMapping", "PreviewProps"};
	FIKRetargetOpBase::CopyStructProperties(
		FIKRetargetPreviewPropOpSettings::StaticStruct(),
		InSettingsToCopyFrom,
		this,
		PropertiesToIgnore);
}

#if WITH_EDITOR
USkeleton* FIKRetargetPreviewPropOpSettings::GetSkeleton(const FName InPropertyName)
{
	if (InPropertyName == GET_MEMBER_NAME_CHECKED(FPreviewPropsData, SourceAttachBone))
	{
		return const_cast<USkeleton*>(SourceSkeletonAsset);
	}

	return nullptr;
}
#endif //WITH_EDITOR

bool FIKRetargetPreviewPropOp::Initialize(
	const FIKRetargetProcessor& InProcessor,
	const FRetargetSkeleton& InSourceSkeleton,
	const FTargetSkeleton& InTargetSkeleton,
	const FIKRetargetOpBase* InParentOp,
	FIKRigLogger& InLog)
{
	bIsInitialized = false;
#if WITH_EDITOR
	PropMeshData.Reset();
	
	if (Settings.PreviewProps.IsEmpty())
	{
		return false;
	}
	
	TObjectPtr<UMaterialInterface> PropDefMaterialInterface = Settings.DebugMaterial;
	if (!PropDefMaterialInterface)
	{
		PropDefMaterialInterface = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EditorMaterials/Cloth/CameraLitDoubleSided.CameraLitDoubleSided"), nullptr, LOAD_None, nullptr);
	}

	if (!PropDefMaterialInterface)
	{
		return false;
	}

	PropDefaultMaterial = TStrongObjectPtr(UMaterialInstanceDynamic::Create(PropDefMaterialInterface, GetTransientPackage()));
	if (!PropDefaultMaterial)
	{
		return false;
	}
	
	for (const FPreviewPropsData& PreviewData : Settings.PreviewProps)
	{
		if (!PreviewData.PropMesh || PreviewData.SourceAttachBone.BoneName == NAME_None)
		{
			continue;
		}
		
		int32 SourceAttachIdx = InSourceSkeleton.FindBoneIndexByName(PreviewData.SourceAttachBone.BoneName);
		if (SourceAttachIdx == INDEX_NONE)
		{
			continue;
		}

		FName TargetAttachBone = ApplyBoneMap(PreviewData.SourceAttachBone.BoneName);
		int32 TargetAttachIdx = InTargetSkeleton.FindBoneIndexByName(TargetAttachBone);

		FPropMeshData NewMesh;
		NewMesh.SourceAttachBoneIndex = SourceAttachIdx;
		NewMesh.TargetAttachBoneIndex = TargetAttachIdx;
		NewMesh.AttachTransform = PreviewData.AttachTransform;
		
		if (GetMeshVertTris(NewMesh, PreviewData))
		{
			FScopeLock ScopeLock(&DebugDataMutex);
			PropMeshData.Add(NewMesh);
		}
	}

	bIsInitialized = !PropMeshData.IsEmpty();
#endif //WITH_EDITOR
	return bIsInitialized;
}

void FIKRetargetPreviewPropOp::Run(
	FIKRetargetProcessor& InProcessor,
	const double InDeltaTime,
	const TArray<FTransform>& InSourceGlobalPose,
	TArray<FTransform>& OutTargetGlobalPose)
{
#if WITH_EDITOR
	if (!bIsInitialized)
	{
		return;
	}

	double SourceScale = InProcessor.GetSourceScaleFactor();
	FTransform SourceScaleTfm{FQuat::Identity, FVector::ZeroVector, FVector(SourceScale)};
	
	FScopeLock ScopeLock(&DebugDataMutex);
	
	DebugPropInfo.PropTfmInfo.Reset(PropMeshData.Num());

	int32 PropIdx = 0;
	for (const FPropMeshData& PropMesh : PropMeshData)
	{
		FPropTfmInfo& PropInfo = DebugPropInfo.PropTfmInfo.AddDefaulted_GetRef();
		
		FTransform SourceBoneTfm = InSourceGlobalPose[PropMesh.SourceAttachBoneIndex];
		PropInfo.SourceTfm = PropMesh.AttachTransform * SourceScaleTfm * SourceBoneTfm;

		PropInfo.bValidTargetTfm = (PropMesh.TargetAttachBoneIndex != INDEX_NONE);
		if (PropInfo.bValidTargetTfm)
		{
			FTransform TargetBoneTfm = OutTargetGlobalPose[PropMesh.TargetAttachBoneIndex];
			PropInfo.TargetTfm = PropMesh.AttachTransform * TargetBoneTfm;
		}
		
		// TODO: Move this into processing for props w/ anim seq only 
		float TestPropAnimLength = 0.5;
		float TestPropPlayhead = ComputePropAnimPlayhead(TestPropAnimLength, true);

		++PropIdx;
	}
	
#endif // WITH_EDITOR
}

void FIKRetargetPreviewPropOp::AnimGraphPreUpdateMainThread(USkeletalMeshComponent& SourceMeshComponent, USkeletalMeshComponent& TargetMeshComponent)
{
#if WITH_EDITOR
	if (!bIsInitialized)
	{
		return;
	}

	UAnimInstance* SourceAnimInstance = SourceMeshComponent.GetAnimInstance();
	if (!SourceAnimInstance)
	{
		return;
	}
	
	// Use full montage time
	const FAnimMontageInstance* MontageInstance = SourceAnimInstance->GetActiveMontageInstance();
	if (MontageInstance)
	{
		// TODO: DeltaTimeRecord doesn't seem to work for montages when scrubbing
		CacheSourceCharacterAnim = MontageInstance->Montage;
		SourceAnimPlayhead = MontageInstance->GetPosition();
		return;
	}
	
	UpdateAnimSeqPlayhead(SourceAnimInstance);
#endif //WITH_EDITOR
}

FIKRetargetOpSettingsBase* FIKRetargetPreviewPropOp::GetSettings()
{
	return &Settings;
}

const UScriptStruct* FIKRetargetPreviewPropOp::GetSettingsType() const
{
	return FIKRetargetPreviewPropOpSettings::StaticStruct();
}

const UScriptStruct* FIKRetargetPreviewPropOp::GetType() const
{
	return FIKRetargetPreviewPropOp::StaticStruct();
}

FName FIKRetargetPreviewPropOp::ApplyBoneMap(FName SourceBone)
{
	if (Settings.AttachMapping.IsEmpty() || !Settings.AttachMapping.Contains(SourceBone))
	{
		return SourceBone;
	}

	return Settings.AttachMapping[SourceBone];
}

#if WITH_EDITOR
// -----------------
// All functionality is editor-only since at runtime op does nothing

void FIKRetargetPreviewPropOp::UpdateAnimSeqPlayhead(UAnimInstance* SourceAnimInstance)
{
	// Get source tick records
	TMap<FName, FAnimGroupInstance> SyncGroupTickRecords = SourceAnimInstance->GetSyncGroupMapRead();
	TArray<FAnimTickRecord> UngroupedTickRecords = SourceAnimInstance->GetUngroupedActivePlayersRead();
	
	auto FindFirstTickRecord = [](const TArray<FAnimTickRecord>& ActivePlayers)
		{
			for (const FAnimTickRecord& ActivePlayer : ActivePlayers)
			{
				if (Cast<UAnimSequence>(ActivePlayer.SourceAsset) != nullptr)
				{
					// Used to determine which notifies should we considered "active".
					check(ActivePlayer.DeltaTimeRecord->IsPreviousValid())
					return &ActivePlayer;
				}
			}
			
			return static_cast<const FAnimTickRecord*>(nullptr);
		};
	
	const FAnimTickRecord* FoundTickRecord = nullptr;
	// Find all the anim sequences (with sync groups) we updated this tick.
	for (const TTuple<FName, FAnimGroupInstance>& SyncGroupPair : SyncGroupTickRecords)
	{
		FoundTickRecord = FindFirstTickRecord(SyncGroupPair.Value.ActivePlayers);
		if (FoundTickRecord)
		{
			break;
		}
	}
	
	if (!FoundTickRecord)
	{
		// Find all the anim sequences (no sync groups) we updated this tick.
		FoundTickRecord = FindFirstTickRecord(UngroupedTickRecords);
	}
	
	if (!FoundTickRecord)
	{
		CacheSourceCharacterAnim = nullptr;
		SourceAnimPlayhead = 0.0f; 
	}
	else
	{
		CacheSourceCharacterAnim = Cast<UAnimSequenceBase>(FoundTickRecord->SourceAsset); 
		SourceAnimPlayhead = FoundTickRecord->DeltaTimeRecord->GetPrevious() + FoundTickRecord->DeltaTimeRecord->Delta;
	}
}

float FIKRetargetPreviewPropOp::ComputePropAnimPlayhead(float PropAnimLength, bool bLooping) const
{
	if (!CacheSourceCharacterAnim)
	{
		return 0.0f;
	}
	
	if (!bLooping)
	{
		return FMath::Min(PropAnimLength, SourceAnimPlayhead);
	}
	
	// NOTE: This will pop at the end of char sequence if SourceAnimLength is not an integer multiple of PropAnimLength
	// TODO: Potentially compute a playrate to force correct looping behaviour? 
	return FMath::Fmod(SourceAnimPlayhead, PropAnimLength);
}

bool FIKRetargetPreviewPropOp::GetMeshVertTris(FPropMeshData& OutMeshData, const FPreviewPropsData& PreviewProp)
{
	const FMeshDescription* Desc = PreviewProp.PropMesh->GetMeshDescription(0);
	if (!Desc)
	{
		return false;
	}

	int32 NumVerts = Desc->Vertices().Num();
	int32 NumTris = Desc->Triangles().Num();
	
	OutMeshData.Vertices.Reset(NumVerts);
	OutMeshData.Indices.SetNumUninitialized(3*NumTris);

	// TODO: Almost certainly incorrectly "welding" all vert instances into whatever the first seen vert is!
	TVertexInstanceAttributesConstRef<FVector2f> TexCoords = Desc->VertexInstanceAttributes().GetAttributesRef<FVector2f>(MeshAttribute::VertexInstance::TextureCoordinate);
	TVertexInstanceAttributesConstRef<FVector3f> Tangents = Desc->VertexInstanceAttributes().GetAttributesRef<FVector3f>(MeshAttribute::VertexInstance::Tangent);
	TVertexInstanceAttributesConstRef<FVector3f> Normals = Desc->VertexInstanceAttributes().GetAttributesRef<FVector3f>(MeshAttribute::VertexInstance::Normal);
	TVertexInstanceAttributesConstRef<float> BinormalSigns = Desc->VertexInstanceAttributes().GetAttributesRef<float>(MeshAttribute::VertexInstance::BinormalSign);

	int32 TriIdx = 0;
	TMap<FVertexID, int32> TriVertMap;
	for (const FTriangleID TriID : Desc->Triangles().GetElementIDs())
	{
		TConstArrayView<FVertexInstanceID> TriInst = Desc->GetTriangleVertexInstances(TriID);
		TConstArrayView<FVertexID> TriVerts = Desc->GetTriangleVertices(TriID);

		for (int32 Idx=0; Idx < 3; ++Idx)
		{
			const FVertexID VertID = TriVerts[Idx];
			if (!TriVertMap.Contains(VertID))
			{
				int32 NewVertIdx = OutMeshData.Vertices.Num();

				FDynamicMeshVertex NewVert{Desc->GetVertexPosition(VertID)};
				if (TexCoords.IsValid())
				{
					// Max channels supported is 8
					int32 TexChannels = FMath::Min(TexCoords.GetNumChannels(), 8);
					for (int32 ChanIdx = 0; ChanIdx < TexChannels; ++ChanIdx)
					{
						NewVert.TextureCoordinate[ChanIdx] = TexCoords.Get(TriInst[Idx],ChanIdx);
					}
				}
				if (Tangents.IsValid() && Normals.IsValid() && BinormalSigns.IsValid())
				{
					FVector3f Vtan = Tangents.Get(TriInst[Idx],0);
					FVector3f Vnormal = Normals.Get(TriInst[Idx],0);
					float Vsgn = BinormalSigns.Get(TriInst[Idx],0);
					NewVert.TangentX = Vtan;
					NewVert.TangentZ = Vnormal;
					NewVert.TangentZ.Vector.W = static_cast<int8>(Vsgn);
				}

				OutMeshData.Vertices.Add(NewVert);
				TriVertMap.Add(VertID, NewVertIdx);
			}
			OutMeshData.Indices[TriIdx*3 + Idx] = TriVertMap[VertID];
		}
		
		++TriIdx;
	}

	return true;
}



FCriticalSection FIKRetargetPreviewPropOp::DebugDataMutex;

void FIKRetargetPreviewPropOp::DebugDraw(
	FPrimitiveDrawInterface* InPDI,
	const FTransform& InSourceTransform,
	const FTransform& InComponentTransform,
	const double InComponentScale,
	const FIKRetargetDebugDrawState& InEditorState) const
{
	FScopeLock ScopeLock(&DebugDataMutex);
	
	if (!Settings.bDebugDraw)
	{
		return;
	}

	if (!bIsInitialized)
	{
		return;
	}

	// Breakpoints or slow updates can have a debug call run between init/run calls
	if (DebugPropInfo.PropTfmInfo.Num() != PropMeshData.Num())
	{
		return;
	}

	// TODO: Seems ridiculous to keep a strong and weak ptr, but this seems to stop crash on exit (look into GC of material)
	if (!PropDefaultMaterial.IsValid())
	{
		return;
	}

	FTransform SourceNoScaleTfm = FTransform(InSourceTransform.GetRotation(), InSourceTransform.GetTranslation());

	int PropIdx = 0;
	for (const FPropTfmInfo& PropInfo : DebugPropInfo.PropTfmInfo)
	{
		const FPropMeshData& PropMesh = PropMeshData[PropIdx];
		if (Settings.bShowSourceProps)
		{
			FDynamicMeshBuilder MeshBuilder(InPDI->View->GetFeatureLevel());
			{
				MeshBuilder.AddVertices(PropMesh.Vertices);
				MeshBuilder.AddTriangles(PropMesh.Indices);
			}
			
			FTransform SourceWorldTfm = DebugPropInfo.PropTfmInfo[PropIdx].SourceTfm * SourceNoScaleTfm;
			
			const FMaterialRenderProxy* MaterialProxy = PropDefaultMaterial->GetRenderProxy();
			if (MaterialProxy)
			{
				MeshBuilder.Draw(InPDI, SourceWorldTfm.ToMatrixWithScale(), MaterialProxy, SDPG_World, false);
			}
		}

		if (PropInfo.bValidTargetTfm)
		{
			FDynamicMeshBuilder MeshBuilder(InPDI->View->GetFeatureLevel());
			{
				MeshBuilder.AddVertices(PropMesh.Vertices);
				MeshBuilder.AddTriangles(PropMesh.Indices);
			}

			FTransform TargetWorldTfm = DebugPropInfo.PropTfmInfo[PropIdx].TargetTfm * InComponentTransform;
			
			const FMaterialRenderProxy* MaterialProxy = PropDefaultMaterial->GetRenderProxy();
			if (MaterialProxy)
			{
				MeshBuilder.Draw(InPDI, TargetWorldTfm.ToMatrixWithScale(), MaterialProxy, SDPG_World, false);
			}
		}
		
		++PropIdx;
	}
}

#endif //WITH_EDITOR

FIKRetargetPreviewPropOpSettings UIKRetargetPreviewPropController::GetSettings()
{
	return *reinterpret_cast<FIKRetargetPreviewPropOpSettings*>(OpSettingsToControl);
}

void UIKRetargetPreviewPropController::SetSettings(FIKRetargetPreviewPropOpSettings InSettings)
{
	OpSettingsToControl->CopySettingsAtRuntime(&InSettings);
}

#undef LOCTEXT_NAMESPACE
