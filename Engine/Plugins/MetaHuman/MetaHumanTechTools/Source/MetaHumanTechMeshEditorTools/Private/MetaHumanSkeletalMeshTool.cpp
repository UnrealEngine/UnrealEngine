// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanSkeletalMeshTool.h"

#include "SkeletalMeshTool/SkeletalMeshToolInternal.h"
#include "MetaHumanTechMeshEditorToolsLog.h"
#include "MetaHumanSkeletalMeshUtils.h"
#include "MetaHumanCommonDataUtils.h"

#include "SkelMeshDNAUtils.h"
#include "DNAReader.h"
#include "DNAUtils.h"
#include "HAL/IConsoleManager.h"
#include "ScopedTransaction.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "MetaHumanSkeletalMeshTool"

namespace UE::MetaHuman
{
	// Selects whether interactive face edits reproduce only LOD 0 or every LOD.
	static TAutoConsoleVariable<bool> CVarMetaHumanTechToolsUpdateAllLODsOnFaceEdit
	{
		TEXT("mh.TechTools.UpdateAllLODsOnFaceEdit"),
		false,
		TEXT("If true, every LOD updates during interactive face edits; otherwise only LOD 0. Defaults to false."),
		ECVF_Default
	};

	// Serializes raw state bytes because FSharedBuffer is not reflected.
	static void SerializeSharedBuffer(FArchive& Ar, FSharedBuffer& InOutBuffer)
	{
		uint64 Size = InOutBuffer.GetSize();
		Ar << Size;
		if (Ar.IsLoading())
		{
			FUniqueBuffer Scratch = FUniqueBuffer::Alloc(Size);
			if (Size > 0)
			{
				Ar.Serialize(Scratch.GetData(), static_cast<int64>(Size));
			}
			InOutBuffer = Scratch.MoveToShared();
		}
		else if (Size > 0)
		{
			Ar.Serialize(const_cast<void*>(InOutBuffer.GetData()), static_cast<int64>(Size));
		}
	}

	static USkeletalMesh* DuplicatePrebuiltBodyMesh(TNotNull<USkeletalMesh*> InPrebuiltBodyMesh, TNotNull<UObject*> InOuter)
	{
		// DuplicateObject is templated on the source-object type; template argument deduction does not
		// consider TNotNull's implicit conversion, so convert to plain pointers first.
		USkeletalMesh* PrebuiltMesh = InPrebuiltBodyMesh;
		UObject* Outer = InOuter;
		return DuplicateObject(PrebuiltMesh, Outer);
	}
}

// Serialize reflected and non-reflected members together so undo restores the complete committed state, including the optional body fallback.
bool FMetaHumanSkelMeshToolEditState::Serialize(FArchive& Ar)
{
	Ar << bFixedBodyType;
	Ar << bHasFaceDNA;
	Ar << bHasBodyDNA;
	Ar << FaceDNABuffer;
	Ar << BodyDNABuffer;
	UE::MetaHuman::SerializeSharedBuffer(Ar, FaceStateData);
	UE::MetaHuman::SerializeSharedBuffer(Ar, BodyStateData);
	Ar << FaceEvaluationSettings.GlobalDelta;
	Ar << FaceEvaluationSettings.HighFrequencyDelta;
	Ar << FaceEvaluationSettings.HeadScale;
	Ar << FaceTextureIndex;

	bool bHasFallback = BlendableBodyFallback.IsSet();
	Ar << bHasFallback;
	// Read the optional's value only when SAVING: after the operator above, a LOADING archive has
	// overwritten bHasFallback with the ARCHIVE's flag, and GetValue() on a destination whose optional
	// is still unset asserts — any load that ADDS the fallback (e.g. a redo across an unset->set
	// transition) crashed here.
	uint8 FallbackValue = (!Ar.IsLoading() && bHasFallback) ? static_cast<uint8>(BlendableBodyFallback.GetValue()) : 0;
	Ar << FallbackValue;
	if (Ar.IsLoading())
	{
		BlendableBodyFallback = bHasFallback ? TOptional<EMetaHumanBodyType>(static_cast<EMetaHumanBodyType>(FallbackValue)) : TOptional<EMetaHumanBodyType>();
	}

	return true;
}

UMetaHumanSkeletalMeshTool::UMetaHumanSkeletalMeshTool()
	// Live states start as empty shared values (the previous implementation FMetaHumanSkeletalMeshEditData pattern).
	: FaceState(MakeShared<FFaceState>())
	, BodyState(MakeShared<FBodyState>())
{
}

// ============================================================================
// Construction & lifecycle
// ============================================================================

UMetaHumanSkeletalMeshTool::FMeshTargets UMetaHumanSkeletalMeshTool::Initialize(
	const FEditState& InEditState,
	const FCreationParams& InParams)
{
	check(!HasAnyFlags(RF_ClassDefaultObject));
	check(InParams.IdentityModels.IsValid());

	// Build meshes first; an empty result indicates mesh construction failed, while reader setup may already be local.
	USkeletalMesh* FaceMesh = nullptr;
	USkeletalMesh* BodyMesh = nullptr;
	UE::MetaHuman::Construction::GetFaceAndBodySkeletalMeshes(InEditState, InParams, FaceMesh, BodyMesh);
	if (!FaceMesh || !BodyMesh)
	{
		return {};
	}

	TSharedPtr<FDNAToSkelMeshMap> NewFaceDnaMap = MakeShareable(USkelMeshDNAUtils::CreateMapForUpdatingNeutralMesh(FaceMesh));
	TSharedPtr<FDNAToSkelMeshMap> NewBodyDnaMap = MakeShareable(USkelMeshDNAUtils::CreateMapForUpdatingNeutralMesh(BodyMesh));

	if (InEditState.bHasFaceDNA)
	{
		TArray<uint8> FaceDNABuffer = InEditState.FaceDNABuffer;
		TSharedPtr<IDNAReader> FaceDNAReader = ReadDNAFromBuffer(&FaceDNABuffer);
		FaceDna = FaceDNAReader;

		// Joint-only face Dna can update the existing mesh and map without rebuilding blendshape geometry.
		if (FaceDNAReader.IsValid() && FaceDNAReader->GetBlendShapeChannelCount() == 0)
		{
			const FMetaHumanSkeletalMeshUtils::EUpdateFlags Flags = FMetaHumanSkeletalMeshUtils::EUpdateFlags::All & ~FMetaHumanSkeletalMeshUtils::EUpdateFlags::BaseMesh;
			TSharedRef<FDNAToSkelMeshMap> FaceDnaMapRef = NewFaceDnaMap.ToSharedRef();
			FMetaHumanSkeletalMeshUtils::UpdateSkelMeshFromDNA(FaceDNAReader.ToSharedRef(), Flags, FaceDnaMapRef, EMetaHumanCharacterOrientation::Y_UP, FaceMesh);
			*NewFaceDnaMap = *FaceDnaMapRef;
		}
	}
	if (InEditState.bHasBodyDNA)
	{
		TArray<uint8> BodyDNABuffer = InEditState.BodyDNABuffer;
		BodyDna = ReadDNAFromBuffer(&BodyDNABuffer, EDNADataLayer::All);
	}

	// Hydrate both live states; failure leaves the tool uninitialized.
	TSharedPtr<FFaceState> HydratedFace;
	TSharedPtr<FBodyState> HydratedBody;
	if (!UE::MetaHuman::StateOps::HydrateStates(InEditState, *InParams.IdentityModels, HydratedFace, HydratedBody))
	{
		return {};
	}

	// Install hydrated copies and seed the committed slot before attaching weak mesh targets.
	FaceState = HydratedFace.ToSharedRef();
	BodyState = HydratedBody.ToSharedRef();
	FaceEvaluationSettings = InEditState.FaceEvaluationSettings;
	CommittedEditState = InEditState;
	bFaceDirtySinceCommit = false;
	bBodyDirtySinceCommit = false;

	// -- Environment --
	IdentityModels = InParams.IdentityModels;
	bBodyMeshDrivenByState = InParams.bBodyMeshDrivenByState;
	FaceSkeleton = InParams.FaceSkeleton;
	BodySkeleton = InParams.BodySkeleton;
	NeckAdaptParams = InParams.NeckAdaptParams;

	// Attach the newly built meshes through the weak-target boundary.
	FMeshTargets Targets;
	Targets.FaceMesh = FaceMesh;
	Targets.BodyMesh = BodyMesh;
	Targets.FaceDnaMap = NewFaceDnaMap;
	Targets.BodyDnaMap = NewBodyDnaMap;
	SetMeshTargets(Targets);

	FMeshTargets Result;
	Result.FaceMesh = FaceMesh;
	Result.BodyMesh = BodyMesh;
	Result.FaceDnaMap = NewFaceDnaMap;
	Result.BodyDnaMap = NewBodyDnaMap;
	return Result;
}

void UMetaHumanSkeletalMeshTool::SetMeshTargets(const FMeshTargets& InMeshTargets)
{
	FaceMeshTarget = InMeshTargets.FaceMesh;
	BodyMeshTarget = InMeshTargets.BodyMesh;
	FaceDnaMap = InMeshTargets.FaceDnaMap;
	BodyDnaMap = InMeshTargets.BodyDnaMap;
}

// Perform the post-initialize reproduction pass without dirtying committed state or broadcasting.
void UMetaHumanSkeletalMeshTool::Setup(const FEditState& InEditState, const FSetupParams& InParams)
{
	USkeletalMesh* FaceMesh = FaceMeshTarget.Get();
	USkeletalMesh* BodyMesh = BodyMeshTarget.Get();
	if (!FaceMesh || !BodyMesh)
	{
		// Detached or stale targets make setup a no-op.
		return;
	}

	if (InEditState.bHasBodyDNA && InEditState.bFixedBodyType)
	{
		// Already loaded via GetFaceAndBodySkeletalMeshes — nothing to do.
	}
	else if (InEditState.bHasBodyDNA && !InEditState.bFixedBodyType)
	{
		TArray<uint8> DNABuffer = InEditState.BodyDNABuffer;
		TSharedPtr<IDNAReader> BodyDnaReader = ReadDNAFromBuffer(&DNABuffer, EDNADataLayer::All);
		if (!BodyDnaReader.IsValid())
		{
			UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Setup: failed to read body DNA"));
			return;
		}
		UE::MetaHuman::MeshOps::UpdateBodyMeshFromDnaForBuild(BodyMesh, BodyDnaMap, BodyDnaReader.ToSharedRef(), *BodyState);
	}
	else if (bBodyMeshDrivenByState)
	{
		const FMetaHumanRigEvaluatedState BodyEval = BodyState->GetVerticesAndVertexNormals();
		UE::MetaHuman::MeshOps::ReproduceBodyMesh(BodyMesh, BodyDnaMap, *BodyState, BodyEval, ELodUpdateOption::All, true, PreviewMergedHeadAndBodyMesh, &PreviewMergedMeshMapping);
	}
	// else: the body mesh is a prebuilt asset; body mesh replacement is handled by the caller.

	if (InParams.bEvaluateFaceStateBeforeFaceFromBody)
	{
		const FMetaHumanRigEvaluatedState FaceEval = FaceState->Evaluate();
		UE::MetaHuman::MeshOps::ReproduceFaceMesh(FaceMesh, FaceDnaMap, *FaceState, FaceEval, GetUpdateOptionForEditing(), PreviewMergedHeadAndBodyMesh, &PreviewMergedMeshMapping);
	}

	// Select neutral updating from the input state, then choose neck-adapt or state-driven face-from-body.
	const bool bUpdateNeutral = InParams.bUpdateNeutralOnlyWithFaceDna ? InEditState.bHasFaceDNA : true;
	if (NeckAdaptParams.IsSet())
	{
		USkeletalMesh* CombinedMesh = NeckAdaptParams->GetCombinedBodyMesh(BodyState->GetMetaHumanBodyType());
		check(CombinedMesh);
		const UE::MetaHuman::MeshOps::FNeckAdaptInputs Inputs = UE::MetaHuman::MeshOps::SnapshotNeckAdaptInputs(CombinedMesh, NeckAdaptParams->CombinedArchetypeDna.ToSharedRef());
		TSharedRef<FFaceState> NewFace = UE::MetaHuman::MeshOps::AdaptNeckState(*FaceState, Inputs);
		FaceState = NewFace;
		const FMetaHumanRigEvaluatedState FaceEval = NewFace->Evaluate();
		UE::MetaHuman::MeshOps::ReproduceFaceAfterBody(FaceMesh, BodyMesh, FaceDnaMap, *NewFace, FaceEval, ELodUpdateOption::All, bUpdateNeutral, PreviewMergedHeadAndBodyMesh, &PreviewMergedMeshMapping);
	}
	else
	{
		TSharedRef<FFaceState> NewFace = UE::MetaHuman::StateOps::FaceFromBodyCore(*FaceState, *BodyState);
		FaceState = NewFace;
		const FMetaHumanRigEvaluatedState FaceEval = NewFace->Evaluate();
		UE::MetaHuman::MeshOps::ReproduceFaceAfterBody(FaceMesh, BodyMesh, FaceDnaMap, *NewFace, FaceEval, ELodUpdateOption::All, bUpdateNeutral, PreviewMergedHeadAndBodyMesh, &PreviewMergedMeshMapping);
	}

	FMetaHumanSkeletalMeshUtils::UpdateMeshDescriptionFromLODModelVerticesNormalsAndTangents(FaceMesh);

	if (InParams.bApplyEyelashesAndTeethVariants)
	{
		UE::MetaHuman::StateOps::SetEyelashesVariant(*FaceState, InParams.EyelashesVariantIndex);
		UE::MetaHuman::StateOps::SetTeethExpressionActivations(*FaceState, InParams.Teeth);
		UE::MetaHuman::StateOps::SetTeethVariant(*FaceState, InParams.Teeth);

		const FMetaHumanRigEvaluatedState FaceEval = FaceState->Evaluate();
		UE::MetaHuman::MeshOps::ReproduceFaceMesh(FaceMesh, FaceDnaMap, *FaceState, FaceEval, ELodUpdateOption::All, PreviewMergedHeadAndBodyMesh, &PreviewMergedMeshMapping);
	}

	USkelMeshDNAUtils::RebuildRenderData(FaceMesh);
	FMetaHumanSkeletalMeshUtils::UpdateMeshDescriptionFromLODModel(FaceMesh);
}

UMetaHumanSkeletalMeshTool::FIdentityModels UMetaHumanSkeletalMeshTool::CreateIdentityModels(const FIdentityModelInitParams& InParams)
{
	return UE::MetaHuman::Construction::CreateIdentityModels(InParams);
}

USkeletalMesh* UMetaHumanSkeletalMeshTool::CreateFaceMeshFromDna(const FSoftObjectPath& InSkeleton, TNotNull<UObject*> InOuter, const TSharedPtr<IDNAReader>& InDNAReader)
{
	// Delegate mesh construction; ownership remains with the caller-supplied outer.
	return UE::MetaHuman::Construction::CreateFaceMeshFromDna(InSkeleton, InOuter, InDNAReader);
}

USkeletalMesh* UMetaHumanSkeletalMeshTool::CreateBodyMeshFromDna(const FSoftObjectPath& InSkeleton, TNotNull<UObject*> InOuter, const TSharedPtr<IDNAReader>& InDNAReader)
{
	return UE::MetaHuman::Construction::CreateBodyMeshFromDna(InSkeleton, InOuter, InDNAReader);
}

USkeletalMesh* UMetaHumanSkeletalMeshTool::ImportBodyDna(TSharedRef<IDNAReader> InBodyDNAReader)
{
	USkeletalMesh* BodyMesh = BodyMeshTarget.Get();
	if (!BodyMesh)
	{
		return nullptr;
	}
	if (!FMetaHumanSkeletalMeshUtils::CheckDNACompatibility(USkelMeshDNAUtils::GetDNAReader(BodyMesh).Get(), InBodyDNAReader.ToSharedPtr().Get()))
	{
		return nullptr;
	}
	return UE::MetaHuman::Construction::CreateBodyMeshFromDna(BodySkeleton, GetTransientPackage(), InBodyDNAReader.ToSharedPtr());
}

UPhysicsAsset* UMetaHumanSkeletalMeshTool::CreatePhysicsAssetForCharacter(TNotNull<UPhysicsAsset*> InArchetype, const FString& InCharacterName, TNotNull<UObject*> InOuter, const FBodyState& InBodyState) const
{
	return UE::MetaHuman::Construction::CreatePhysicsAssetForCharacter(InArchetype, InCharacterName, InOuter, InBodyState);
}

// ============================================================================
// State access & queries
// ============================================================================

TSharedRef<const UMetaHumanSkeletalMeshTool::FFaceState> UMetaHumanSkeletalMeshTool::GetFaceState() const
{
	return FaceState;
}

TSharedRef<const UMetaHumanSkeletalMeshTool::FBodyState> UMetaHumanSkeletalMeshTool::GetBodyState() const
{
	return BodyState;
}

TSharedRef<UMetaHumanSkeletalMeshTool::FFaceState> UMetaHumanSkeletalMeshTool::CopyFaceState() const
{
	return MakeShared<FFaceState>(*FaceState);
}

TSharedRef<UMetaHumanSkeletalMeshTool::FBodyState> UMetaHumanSkeletalMeshTool::CopyBodyState() const
{
	return MakeShared<FBodyState>(*BodyState);
}

UMetaHumanSkeletalMeshTool::FStateSnapshot UMetaHumanSkeletalMeshTool::SnapshotStates() const
{
	return FStateSnapshot{ FaceState, BodyState };
}

const FMetaHumanSkelMeshToolFaceEvaluationSettings& UMetaHumanSkeletalMeshTool::GetFaceEvaluationSettings() const
{
	return FaceEvaluationSettings;
}

TArray<FVector3f> UMetaHumanSkeletalMeshTool::GetFaceGizmos() const
{
	return UE::MetaHuman::StateOps::EvaluateFaceGizmos(*FaceState);
}

TArray<FVector3f> UMetaHumanSkeletalMeshTool::GetFaceLandmarks() const
{
	return UE::MetaHuman::StateOps::EvaluateFaceLandmarks(*FaceState);
}

TArray<FVector3f> UMetaHumanSkeletalMeshTool::GetBodyGizmos() const
{
	return UE::MetaHuman::StateOps::GetBodyGizmos(*BodyState);
}

TArray<FMetaHumanCharacterBodyConstraint> UMetaHumanSkeletalMeshTool::GetBodyConstraints(bool bInScaleWithHeight) const
{
	return UE::MetaHuman::StateOps::GetBodyConstraints(*BodyState, bInScaleWithHeight);
}

void UMetaHumanSkeletalMeshTool::GetFaceModelCoefficients(TArray<float>& OutCoefficients) const
{
	UE::MetaHuman::StateOps::GetFaceModelCoefficients(*FaceState, OutCoefficients);
}

float UMetaHumanSkeletalMeshTool::GetBodyGlobalDeltaScale() const
{
	return UE::MetaHuman::StateOps::GetBodyGlobalDeltaScale(*BodyState);
}

int32 UMetaHumanSkeletalMeshTool::SelectFaceVertex(const FRay& InRay, FVector& OutHitLocation, FVector& OutHitNormal) const
{
	return UE::MetaHuman::StateOps::SelectFaceVertex(*FaceState, InRay, OutHitLocation, OutHitNormal);
}

int32 UMetaHumanSkeletalMeshTool::SelectBodyVertex(const FRay& InRay, FVector& OutHitLocation, FVector& OutHitNormal) const
{
	return UE::MetaHuman::StateOps::SelectBodyVertex(*BodyState, InRay, OutHitLocation, OutHitNormal);
}

TMap<FString, float> UMetaHumanSkeletalMeshTool::GetFaceAndBodyMeasurements(const FIdentityModels& InIdentityModels) const
{
	return UE::MetaHuman::StateOps::GetFaceAndBodyMeasurements(InIdentityModels, *FaceState, *BodyState);
}

void UMetaHumanSkeletalMeshTool::WriteDebugAutoriggingData(const FString& InOutputPath) const
{
	FaceState->WriteDebugAutoriggingData(InOutputPath);
}

// ============================================================================
// State-only helpers mutate caller-supplied face state and never broadcast.
// ============================================================================

void UMetaHumanSkeletalMeshTool::AddFaceLandmark(int32 InMeshVertexIndex)
{
	FaceState->AddLandmark(InMeshVertexIndex);
}

void UMetaHumanSkeletalMeshTool::RemoveFaceLandmark(int32 InLandmarkIndex)
{
	FaceState->RemoveLandmark(InLandmarkIndex);
}

void UMetaHumanSkeletalMeshTool::SetEyelashesVariant(TSharedRef<FFaceState> InOutFaceState, int32 InVariantIndex) const
{
	UE::MetaHuman::StateOps::SetEyelashesVariant(*InOutFaceState, InVariantIndex);
}

void UMetaHumanSkeletalMeshTool::SetTeethVariant(TSharedRef<FFaceState> InOutFaceState, const FTeethVariantParams& InTeethParams) const
{
	UE::MetaHuman::StateOps::SetTeethVariant(*InOutFaceState, InTeethParams);
}

void UMetaHumanSkeletalMeshTool::SetHighFrequencyVariantFromTextureIndex(TSharedRef<FFaceState> InOutFaceState, int32 InFaceTextureIndex) const
{
	UE::MetaHuman::StateOps::SetHighFrequencyVariantFromTextureIndex(*InOutFaceState, InFaceTextureIndex);
}

// ============================================================================
// Reproduction helpers are the sole MeshUpdated broadcasters; public call sites own StateChanged ordering.
// ============================================================================

void UMetaHumanSkeletalMeshTool::ReproduceFace(const FMetaHumanRigEvaluatedState& InFaceEval, ELodUpdateOption InLodUpdateOption)
{
	if (USkeletalMesh* FaceMesh = FaceMeshTarget.Get())
	{
		UE::MetaHuman::MeshOps::ReproduceFaceMesh(FaceMesh, FaceDnaMap, *FaceState, InFaceEval, InLodUpdateOption, PreviewMergedHeadAndBodyMesh, &PreviewMergedMeshMapping);
		OnFaceMeshUpdated.Broadcast(/*bNeedsUpdateComponent*/ false);   // MeshUpdated follows successful face reproduction.
	}
}

void UMetaHumanSkeletalMeshTool::ReproduceBody(const FMetaHumanRigEvaluatedState& InBodyEval, ELodUpdateOption InLodUpdateOption, bool bInUpdateDnaState)
{
	if (USkeletalMesh* BodyMesh = BodyMeshTarget.Get())
	{
		UE::MetaHuman::MeshOps::ReproduceBodyMesh(BodyMesh, BodyDnaMap, *BodyState, InBodyEval, InLodUpdateOption, bInUpdateDnaState, PreviewMergedHeadAndBodyMesh, &PreviewMergedMeshMapping);
		// Body reproduction emits MeshUpdated only after the mesh operation succeeds; the face path follows the same contract.
		OnBodyMeshUpdated.Broadcast(/*bNeedsUpdateComponent*/ false);
	}
}

// Derive the face state from the body, then reproduce the dependent face mesh.
void UMetaHumanSkeletalMeshTool::UpdateFaceFromBody(ELodUpdateOption InLodUpdateOption, bool bInUpdateNeutral)
{
	TSharedRef<FFaceState> NewFace = FaceState;
	ELodUpdateOption FaceUpdateOption = InLodUpdateOption;
	if (NeckAdaptParams.IsSet())
	{
		USkeletalMesh* CombinedMesh = NeckAdaptParams->GetCombinedBodyMesh(BodyState->GetMetaHumanBodyType());
		check(CombinedMesh);
		const UE::MetaHuman::MeshOps::FNeckAdaptInputs Inputs = UE::MetaHuman::MeshOps::SnapshotNeckAdaptInputs(CombinedMesh, NeckAdaptParams->CombinedArchetypeDna.ToSharedRef());
		NewFace = UE::MetaHuman::MeshOps::AdaptNeckState(*FaceState, Inputs);
		// The previous implementation neck-adapt path drives its own full update irrespective of the requested option.
		FaceUpdateOption = ELodUpdateOption::All;
	}
	else
	{
		NewFace = UE::MetaHuman::StateOps::FaceFromBodyCore(*FaceState, *BodyState);
	}

	FaceState = NewFace;
	bFaceDirtySinceCommit = true;

	USkeletalMesh* FaceMesh = FaceMeshTarget.Get();
	USkeletalMesh* BodyMesh = BodyMeshTarget.Get();
	if (FaceMesh && BodyMesh)
	{
		const FMetaHumanRigEvaluatedState FaceEval = NewFace->Evaluate();
		UE::MetaHuman::MeshOps::ReproduceFaceAfterBody(FaceMesh, BodyMesh, FaceDnaMap, *NewFace, FaceEval, FaceUpdateOption, bInUpdateNeutral, PreviewMergedHeadAndBodyMesh, &PreviewMergedMeshMapping);
		OnFaceMeshUpdated.Broadcast(/*bNeedsUpdateComponent*/ false);
	}
}

// ============================================================================
// Interactive edit
// ============================================================================

TArray<FVector3f> UMetaHumanSkeletalMeshTool::SetFaceGizmoPosition(TSharedRef<const FFaceState> InStartState, int32 InGizmoIndex, const FVector3f& InPosition, bool bInSymmetric, bool bInEnforceBounds)
{
	// StateOps computes the new state; this method owns reproduction and the final state broadcast.
	FaceState = UE::MetaHuman::StateOps::SetGizmoPositionCore(*InStartState, InGizmoIndex, InPosition, bInSymmetric, bInEnforceBounds);
	bFaceDirtySinceCommit = true;

	const FMetaHumanRigEvaluatedState FaceEval = FaceState->Evaluate();
	ReproduceFace(FaceEval, GetUpdateOptionForEditing());
	OnFaceStateChanged.Broadcast();

	return UE::MetaHuman::StateOps::EvaluateFaceGizmosFromVertices(*FaceState, FaceEval.Vertices);
}

TArray<FVector3f> UMetaHumanSkeletalMeshTool::SetFaceGizmoRotation(TSharedRef<const FFaceState> InStartState, int32 InGizmoIndex, const FVector3f& InRotation, bool bInSymmetric, bool bInEnforceBounds)
{
	FaceState = UE::MetaHuman::StateOps::SetGizmoRotationCore(*InStartState, InGizmoIndex, InRotation, bInSymmetric, bInEnforceBounds);
	bFaceDirtySinceCommit = true;

	const FMetaHumanRigEvaluatedState FaceEval = FaceState->Evaluate();
	ReproduceFace(FaceEval, GetUpdateOptionForEditing());
	OnFaceStateChanged.Broadcast();

	return UE::MetaHuman::StateOps::EvaluateFaceGizmosFromVertices(*FaceState, FaceEval.Vertices);
}

TArray<FVector3f> UMetaHumanSkeletalMeshTool::SetFaceGizmoScale(TSharedRef<const FFaceState> InStartState, int32 InGizmoIndex, float InScale, bool bInSymmetric, bool bInEnforceBounds)
{
	FaceState = UE::MetaHuman::StateOps::SetGizmoScaleCore(*InStartState, InGizmoIndex, InScale, bInSymmetric, bInEnforceBounds);
	bFaceDirtySinceCommit = true;

	const FMetaHumanRigEvaluatedState FaceEval = FaceState->Evaluate();
	ReproduceFace(FaceEval, GetUpdateOptionForEditing());
	OnFaceStateChanged.Broadcast();

	return UE::MetaHuman::StateOps::EvaluateFaceGizmosFromVertices(*FaceState, FaceEval.Vertices);
}

TArray<FVector3f> UMetaHumanSkeletalMeshTool::TranslateFaceLandmark(TSharedRef<const FFaceState> InStartState, int32 InLandmarkIndex, const FVector3f& InDelta, bool bInSymmetric)
{
	FaceState = UE::MetaHuman::StateOps::TranslateLandmarkCore(*InStartState, InLandmarkIndex, InDelta, bInSymmetric);
	bFaceDirtySinceCommit = true;

	const FMetaHumanRigEvaluatedState FaceEval = FaceState->Evaluate();
	ReproduceFace(FaceEval, GetUpdateOptionForEditing());
	OnFaceStateChanged.Broadcast();

	return UE::MetaHuman::StateOps::EvaluateFaceLandmarksFromVertices(*FaceState, FaceEval.Vertices);
}

void UMetaHumanSkeletalMeshTool::TranslateFaceLandmarks(const TArray<int32>& InLandmarkIndices, const TArray<FVector3f>& InDeltas)
{
	if (InLandmarkIndices.Num() != InDeltas.Num())
	{
		UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("TranslateFaceLandmarks requires matching index and delta counts (%d, %d)"), InLandmarkIndices.Num(), InDeltas.Num());
		return;
	}

	// Apply all landmark deltas before one reproduction and one state broadcast.
	for (int32 Index = 0; Index < InLandmarkIndices.Num(); ++Index)
	{
		const bool bSymmetric = false;
		FaceState->TranslateLandmark(InLandmarkIndices[Index], InDeltas[Index], bSymmetric);
	}
	bFaceDirtySinceCommit = true;

	const FMetaHumanRigEvaluatedState FaceEval = FaceState->Evaluate();
	ReproduceFace(FaceEval, GetUpdateOptionForEditing());
	OnFaceStateChanged.Broadcast();
}

void UMetaHumanSkeletalMeshTool::SetFaceModelCoefficients(const TArray<float>& InCoefficients)
{
	// Update coefficients, reproduce once, then notify listeners of the state change.
	FaceState->SetFaceModelCoefficients(InCoefficients);
	bFaceDirtySinceCommit = true;

	const FMetaHumanRigEvaluatedState FaceEval = FaceState->Evaluate();
	ReproduceFace(FaceEval, GetUpdateOptionForEditing());
	OnFaceStateChanged.Broadcast();
}

TArray<FVector3f> UMetaHumanSkeletalMeshTool::BlendFaceRegion(int32 InRegionIndex, const TSharedPtr<const FFaceState>& InStartState, const TArray<TSharedPtr<const FFaceState>>& InPresetStates, TConstArrayView<float> InPresetWeights, EBlendOptions InBlendOptions, bool bInBlendSymmetrically)
{
	// A failed blend returns the current positions without installing state or broadcasting.
	if (TSharedPtr<FFaceState> Blended = UE::MetaHuman::StateOps::BlendFaceRegionCore(*InStartState, InRegionIndex, InPresetStates, InPresetWeights, InBlendOptions, bInBlendSymmetrically))
	{
		FaceState = Blended.ToSharedRef();
		bFaceDirtySinceCommit = true;

		const FMetaHumanRigEvaluatedState FaceEval = FaceState->Evaluate();
		ReproduceFace(FaceEval, GetUpdateOptionForEditing());
		OnFaceStateChanged.Broadcast();   // StateChanged is emitted after reproduction.

		return UE::MetaHuman::StateOps::EvaluateFaceGizmosFromVertices(*FaceState, FaceEval.Vertices);
	}

	return UE::MetaHuman::StateOps::EvaluateFaceGizmos(*FaceState);
}

TArray<FVector3f> UMetaHumanSkeletalMeshTool::BlendBodyRegion(int32 InRegionIndex, EBodyBlendOptions InBodyBlendOptions, const TSharedPtr<const FBodyState>& InStartState, const TArray<TSharedPtr<const FBodyState>>& InPresetStates, TConstArrayView<float> InPresetWeights)
{
	// Install a successful body blend, reproduce body and dependent face, then notify body before face.
	if (TSharedPtr<FBodyState> Blended = UE::MetaHuman::StateOps::BlendBodyRegionCore(*InStartState, InRegionIndex, InBodyBlendOptions, InPresetStates, InPresetWeights))
	{
		BodyState = Blended.ToSharedRef();
		bBodyDirtySinceCommit = true;

		const FMetaHumanRigEvaluatedState BodyEval = BodyState->GetVerticesAndVertexNormals();
		ReproduceBody(BodyEval, ELodUpdateOption::LOD0Only, /*bInUpdateDnaState*/ false);
		UpdateFaceFromBody(ELodUpdateOption::LOD0Only, /*bInUpdateNeutral*/ false);
		OnBodyStateChanged.Broadcast();   // Body state is reported before the dependent face state.
		OnFaceStateChanged.Broadcast();
	}

	return UE::MetaHuman::StateOps::GetBodyGizmos(*BodyState);
}

void UMetaHumanSkeletalMeshTool::SetBodyConstraints(const TArray<FMetaHumanCharacterBodyConstraint>& InConstraints)
{
	// Replace constraints and reproduce both body and dependent face before broadcasting.
	BodyState->EvaluateBodyConstraints(InConstraints);
	bBodyDirtySinceCommit = true;

	const FMetaHumanRigEvaluatedState BodyEval = BodyState->GetVerticesAndVertexNormals();
	ReproduceBody(BodyEval, ELodUpdateOption::All, /*bInUpdateDnaState*/ false);
	UpdateFaceFromBody(ELodUpdateOption::All, /*bInUpdateNeutral*/ false);
	OnBodyStateChanged.Broadcast();
	OnFaceStateChanged.Broadcast();
}

void UMetaHumanSkeletalMeshTool::SetBodyGlobalDeltaScale(float InGlobalDeltaScale)
{
	// Change the body scale, reproduce both meshes, then broadcast body and face state changes.
	BodyState->SetGlobalDeltaScale(InGlobalDeltaScale);
	bBodyDirtySinceCommit = true;

	const FMetaHumanRigEvaluatedState BodyEval = BodyState->GetVerticesAndVertexNormals();
	ReproduceBody(BodyEval, ELodUpdateOption::All, /*bInUpdateDnaState*/ false);
	UpdateFaceFromBody(ELodUpdateOption::All, /*bInUpdateNeutral*/ false);
	OnBodyStateChanged.Broadcast();
	OnFaceStateChanged.Broadcast();
}

void UMetaHumanSkeletalMeshTool::ApplyFaceEvaluationSettings(const FMetaHumanSkelMeshToolFaceEvaluationSettings& InFaceEvaluationSettings)
{
	// Apply settings to state and stored evaluation parameters before the final state broadcast.
	UE::MetaHuman::StateOps::ApplyFaceEvaluationSettings(*FaceState, InFaceEvaluationSettings);
	bFaceDirtySinceCommit = true;

	const FMetaHumanRigEvaluatedState FaceEval = FaceState->Evaluate();
	ReproduceFace(FaceEval, GetUpdateOptionForEditing());

	FaceEvaluationSettings = InFaceEvaluationSettings;
	OnFaceStateChanged.Broadcast();   // Internal tool logic preserves the surrounding state or mesh-update invariant.
}

void UMetaHumanSkeletalMeshTool::ApplyEyelashesAndTeethProperties(int32 InEyelashesVariantIndex, const FTeethVariantParams& InTeethParams, bool bInApplyEyelashes, bool bInApplyTeeth, ELodUpdateOption InLodUpdateOption)
{
	// Apply requested variants, reproduce the face once, and broadcast the resulting state.
	if (bInApplyEyelashes)
	{
		UE::MetaHuman::StateOps::SetEyelashesVariant(*FaceState, InEyelashesVariantIndex);
	}
	if (bInApplyTeeth)
	{
		UE::MetaHuman::StateOps::SetTeethExpressionActivations(*FaceState, InTeethParams);
		UE::MetaHuman::StateOps::SetTeethVariant(*FaceState, InTeethParams);
	}
	bFaceDirtySinceCommit = true;

	const FMetaHumanRigEvaluatedState FaceEval = FaceState->Evaluate();
	ReproduceFace(FaceEval, InLodUpdateOption);
	OnFaceStateChanged.Broadcast();   // Internal tool logic preserves the surrounding state or mesh-update invariant.
}

void UMetaHumanSkeletalMeshTool::ResetFace()
{
	// Reset face state, reproduce the mesh, then broadcast the state change.
	FaceState->Reset();
	bFaceDirtySinceCommit = true;

	const FMetaHumanRigEvaluatedState FaceEval = FaceState->Evaluate();
	ReproduceFace(FaceEval, GetUpdateOptionForEditing());
	OnFaceStateChanged.Broadcast();   // Internal tool logic preserves the surrounding state or mesh-update invariant.
}

void UMetaHumanSkeletalMeshTool::ResetParametricBody()
{
	// Reset body state, reproduce the body and dependent face, then broadcast both changes.
	BodyState->Reset();
	bBodyDirtySinceCommit = true;

	const FMetaHumanRigEvaluatedState BodyEval = BodyState->GetVerticesAndVertexNormals();
	ReproduceBody(BodyEval, ELodUpdateOption::All, /*bInUpdateDnaState*/ false);
	UpdateFaceFromBody(ELodUpdateOption::All, /*bInUpdateNeutral*/ false);
	OnBodyStateChanged.Broadcast();
	OnFaceStateChanged.Broadcast();
}

bool UMetaHumanSkeletalMeshTool::ParametricFitToCompatibilityBody()
{
	// Only non-blendable bodies are converted; the successful path reproduces and broadcasts once.
	if (BodyState->GetMetaHumanBodyType() != EMetaHumanBodyType::BlendableBody)
	{
		const bool bFitFromCompatibilityBody = true;
		BodyState->SetMetaHumanBodyType(EMetaHumanBodyType::BlendableBody, bFitFromCompatibilityBody);
		bBodyDirtySinceCommit = true;

		const FMetaHumanRigEvaluatedState BodyEval = BodyState->GetVerticesAndVertexNormals();
		ReproduceBody(BodyEval, ELodUpdateOption::All, /*bInUpdateDnaState*/ false);
		UpdateFaceFromBody(ELodUpdateOption::All, /*bInUpdateNeutral*/ false);
		OnBodyStateChanged.Broadcast();
		OnFaceStateChanged.Broadcast();
		return true;
	}

	return false;
}

// ============================================================================
// State installation and commit boundaries.
// ============================================================================

void UMetaHumanSkeletalMeshTool::ApplyFaceState(TSharedRef<const FFaceState> InFaceState)
{
	// Install a copy so the caller's const state remains unchanged and unretained.
	FaceState = MakeShared<FFaceState>(*InFaceState);
	bFaceDirtySinceCommit = true;

	// Mirror the state's evaluation parameters into the stored settings (previous implementation kept them in sync here).
	FaceEvaluationSettings.GlobalDelta = FaceState->GetSettings().GlobalVertexDeltaScale();
	FaceEvaluationSettings.HighFrequencyDelta = FaceState->GetSettings().GlobalHighFrequencyScale();
	FaceEvaluationSettings.HeadScale = FaceState->GetFaceScale();

	const FMetaHumanRigEvaluatedState FaceEval = FaceState->Evaluate();
	ReproduceFace(FaceEval, ELodUpdateOption::All);
	if (USkeletalMesh* FaceMesh = FaceMeshTarget.Get())
	{
		FMetaHumanSkeletalMeshUtils::UpdateMeshDescriptionFromLODModelVerticesNormalsAndTangents(FaceMesh);
	}

	OnFaceStateChanged.Broadcast();
}

void UMetaHumanSkeletalMeshTool::ApplyBodyState(const FBodyState& InBodyState, EBodyMeshUpdateMode InUpdateMode, bool bInEvaluateBodyPose, TArray<FTransform>& OutDebugBoneTransforms)
{
	// Install a body-state copy, set its temporary pose flag, then reproduce using the requested update mode.
	TSharedRef<FBodyState> NewBody = MakeShared<FBodyState>(InBodyState);
	NewBody->SetEvaluatePose(bInEvaluateBodyPose);
	BodyState = NewBody;
	bBodyDirtySinceCommit = true;

	const FMetaHumanRigEvaluatedState BodyEval = BodyState->GetVerticesAndVertexNormals();
	if (InUpdateMode == EBodyMeshUpdateMode::Minimal)
	{
		ReproduceBody(BodyEval, ELodUpdateOption::LOD0Only, /*bInUpdateDnaState*/ false);
		UpdateFaceFromBody(ELodUpdateOption::LOD0AndLOD1Only, /*bInUpdateNeutral*/ false);
	}
	else
	{
		check(InUpdateMode == EBodyMeshUpdateMode::Full);
		ReproduceBody(BodyEval, ELodUpdateOption::All, /*bInUpdateDnaState*/ true);
		UpdateFaceFromBody(ELodUpdateOption::All, /*bInUpdateNeutral*/ true);
		if (USkeletalMesh* FaceMesh = FaceMeshTarget.Get())
		{
			FMetaHumanSkeletalMeshUtils::UpdateMeshDescriptionFromLODModelVerticesNormalsAndTangents(FaceMesh);
		}
	}

	if (bInEvaluateBodyPose)
	{
		GetDebugBoneTransforms(OutDebugBoneTransforms);
	}
	else
	{
		OutDebugBoneTransforms.Empty();
	}

	OnBodyStateChanged.Broadcast();
	OnFaceStateChanged.Broadcast();   // Internal tool logic preserves the surrounding state or mesh-update invariant.
}

void UMetaHumanSkeletalMeshTool::ApplyBodyStateIfMeshDriven(const FBodyState& InBodyState, EBodyMeshUpdateMode InUpdateMode)
{
	// Prebuilt body meshes are not driven by body state, so skip installation and reproduction.
	if (!bBodyMeshDrivenByState)
	{
		return;
	}

	TArray<FTransform> Unused;
	ApplyBodyState(InBodyState, InUpdateMode, /*bInEvaluateBodyPose*/ false, Unused);
}

// ============================================================================
// Commit functions below are the only FScopedTransaction and Modify sites; consumers never open transactions.
// ============================================================================

const UMetaHumanSkeletalMeshTool::FEditState& UMetaHumanSkeletalMeshTool::GetCommittedState() const
{
	return CommittedEditState;
}

void UMetaHumanSkeletalMeshTool::CommitFaceState()
{
	if (bSuppressCommit || !bFaceDirtySinceCommit)
	{
		return;
	}

	FSharedBuffer FaceBuffer;
	FaceState->Serialize(FaceBuffer);

	const FText Label = TransactionLabel.IsEmptyOrWhitespace() ? LOCTEXT("CommitFaceState", "Edit MetaHuman Face") : TransactionLabel;
	FScopedTransaction Transaction(Label);
	Modify();

	CommittedEditState.FaceStateData = FaceBuffer;
	CommittedEditState.FaceEvaluationSettings = FaceEvaluationSettings;
	bFaceDirtySinceCommit = false;

	OnCommitted.Broadcast();
}

void UMetaHumanSkeletalMeshTool::CommitBodyState()
{
	if (bSuppressCommit || !bBodyDirtySinceCommit)
	{
		return;
	}

	FSharedBuffer BodyBuffer;
	BodyState->Serialize(BodyBuffer);

	const FText Label = TransactionLabel.IsEmptyOrWhitespace() ? LOCTEXT("CommitBodyState", "Edit MetaHuman Body") : TransactionLabel;
	FScopedTransaction Transaction(Label);
	Modify();

	CommittedEditState.BodyStateData = BodyBuffer;
	bBodyDirtySinceCommit = false;

	OnCommitted.Broadcast();
}

void UMetaHumanSkeletalMeshTool::Commit()
{
	if (bSuppressCommit || (!bFaceDirtySinceCommit && !bBodyDirtySinceCommit))
	{
		return;
	}

	// Serialize outside the transaction so a failure never leaves a half-written undo record.
	bool bDoFace = bFaceDirtySinceCommit;
	FSharedBuffer FaceBuffer;
	if (bDoFace)
	{
		FaceState->Serialize(FaceBuffer);
	}

	bool bDoBody = bBodyDirtySinceCommit;
	FSharedBuffer BodyBuffer;
	if (bDoBody)
	{
		BodyState->Serialize(BodyBuffer);
	}

	if (!bDoFace && !bDoBody)
	{
		return;
	}

	const FText Label = TransactionLabel.IsEmptyOrWhitespace() ? LOCTEXT("CommitState", "Edit MetaHuman Skeletal Mesh") : TransactionLabel;
	FScopedTransaction Transaction(Label);
	Modify();

	if (bDoFace)
	{
		CommittedEditState.FaceStateData = FaceBuffer;
		CommittedEditState.FaceEvaluationSettings = FaceEvaluationSettings;
		bFaceDirtySinceCommit = false;
	}
	if (bDoBody)
	{
		CommittedEditState.BodyStateData = BodyBuffer;
		bBodyDirtySinceCommit = false;
	}

	OnCommitted.Broadcast();
}

void UMetaHumanSkeletalMeshTool::BeginInteraction()
{
	// The snapshots are both the mutation cores' begin-drag baseline and the Cancel restore point.
	InteractionFaceSnapshot = MakeShared<FFaceState>(*FaceState);
	InteractionBodySnapshot = MakeShared<FBodyState>(*BodyState);
}

void UMetaHumanSkeletalMeshTool::EndInteraction()
{
	InteractionFaceSnapshot.Reset();
	InteractionBodySnapshot.Reset();

	// The per-half dirty flags scope the persisted halves to what the interaction actually touched.
	Commit();
}

void UMetaHumanSkeletalMeshTool::CancelInteraction()
{
	if (!InteractionFaceSnapshot.IsValid() || !InteractionBodySnapshot.IsValid())
	{
		return;
	}

	// Restore both slots verbatim (no face-from-body rerun — the snapshots are the exact pre-drag
	// pair), reproduce, broadcast state-changed only. NO transaction: the cancel path has no write
	// access to the committed slot, so accept/cancel corruption is impossible by construction. The
	// dirty flags stay conservatively set — the worst case is a later byte-identical commit.
	FaceState = MakeShared<FFaceState>(*InteractionFaceSnapshot);
	BodyState = MakeShared<FBodyState>(*InteractionBodySnapshot);
	InteractionFaceSnapshot.Reset();
	InteractionBodySnapshot.Reset();

	ReproduceBody(BodyState->GetVerticesAndVertexNormals(), ELodUpdateOption::All, /*bInUpdateDnaState*/ false);
	ReproduceFace(FaceState->Evaluate(), ELodUpdateOption::All);
	OnBodyStateChanged.Broadcast();
	OnFaceStateChanged.Broadcast();
}

void UMetaHumanSkeletalMeshTool::RevertToCommitted()
{
	// Same recipe as the undo reconcile: hydrate committed -> live, reproduce, state-changed only.
	ReconcileAfterUndo();
}

void UMetaHumanSkeletalMeshTool::PostEditUndo()
{
	Super::PostEditUndo();

	{
		// Reconcile under the suppress guard: no nested transaction, no persist (the base-pattern rule).
		TGuardValue<bool> SuppressCommitGuard(bSuppressCommit, true);
		ReconcileAfterUndo();
	}

	// The owning asset is not part of this tool-only transaction, so its mirror is stale; the host
	// re-mirrors on OnCommitted (UCharacterEditToolBase::PostEditUndo pattern).
	OnCommitted.Broadcast();
}

void UMetaHumanSkeletalMeshTool::ReconcileAfterUndo()
{
	if (!IdentityModels.IsValid())
	{
		return;
	}

	TSharedPtr<FFaceState> HydratedFace;
	TSharedPtr<FBodyState> HydratedBody;
	if (!UE::MetaHuman::StateOps::HydrateStates(CommittedEditState, *IdentityModels, HydratedFace, HydratedBody))
	{
		UE_LOG(LogMetaHumanTechMeshEditorTools, Warning, TEXT("ReconcileAfterUndo: the committed state failed to hydrate; the live state is unchanged."));
		return;
	}

	FaceState = HydratedFace.ToSharedRef();
	BodyState = HydratedBody.ToSharedRef();
	FaceEvaluationSettings = CommittedEditState.FaceEvaluationSettings;
	bFaceDirtySinceCommit = false;
	bBodyDirtySinceCommit = false;
	InteractionFaceSnapshot.Reset();
	InteractionBodySnapshot.Reset();

	ReproduceBody(BodyState->GetVerticesAndVertexNormals(), ELodUpdateOption::All, /*bInUpdateDnaState*/ false);
	ReproduceFace(FaceState->Evaluate(), ELodUpdateOption::All);
	OnBodyStateChanged.Broadcast();
	OnFaceStateChanged.Broadcast();
}

// ============================================================================
// Import, fit, and conform operations.
// ============================================================================

UMetaHumanSkeletalMeshTool::EImportErrorCode UMetaHumanSkeletalMeshTool::ImportFromTemplateMeshes(const FIdentityModels& InIdentityModels, const FConformTemplateMeshes& InTemplateMeshes, const FImportFromTemplateParams& InImportParams)
{
	// Validate the template before requesting conforming data; failures leave live face state unchanged.
	if (!IsValid(InTemplateMeshes.TemplateMesh))
	{
		UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("ImportFromTemplateMeshes called with an invalid template mesh"));
		return EImportErrorCode::InvalidHeadMesh;
	}

	TMap<EHeadFitToTargetMeshes, TArray<FVector3f>> ConformalVertices;
	const EImportErrorCode ErrorCode = GetDataForConforming(InIdentityModels, InTemplateMeshes, InImportParams, ConformalVertices);
	if (ErrorCode != EImportErrorCode::Success)
	{
		UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Selected asset must be a SkelMesh or Static Mesh consistent with MetaHuman topology to be imported"));
		return ErrorCode;
	}

	const FFitToTargetOptions FitToTargetOptions{ InImportParams.AlignmentOptions, /*bDisableHighFrequencyDelta*/ true };
	return ImportFromTargetVertices(InIdentityModels, ConformalVertices, FitToTargetOptions);
}

UMetaHumanSkeletalMeshTool::EImportErrorCode UMetaHumanSkeletalMeshTool::ImportFromTargetVertices(const FIdentityModels& InIdentityModels, const TMap<EHeadFitToTargetMeshes, TArray<FVector3f>>& InTargetVertices, const FFitToTargetOptions& InFitToTargetOptions)
{
	// Require a head entry before fitting target vertices into a candidate face state.
	if (!InTargetVertices.Contains(EHeadFitToTargetMeshes::Head))
	{
		UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("The target vertices must contain a head mesh entry"));
		return EImportErrorCode::NoHeadMeshPresent;
	}

	TSharedPtr<FFaceState> Fitted = UE::MetaHuman::StateOps::FitFaceToTargetVertices(*FaceState, InIdentityModels, InTargetVertices, InFitToTargetOptions);
	if (!Fitted)
	{
		return EImportErrorCode::FittingError;
	}

	ApplyFaceState(Fitted.ToSharedRef());
	return EImportErrorCode::Success;
}

bool UMetaHumanSkeletalMeshTool::FitToFaceDna(TSharedRef<IDNAReader> InFaceDna, const FFitToTargetOptions& InFitToTargetOptions)
{
	// Neck adaptation resets the fitted neck region; a subsequent face-from-body pass refits it.
	const bool bAdaptNeck = NeckAdaptParams.IsSet();

	TSharedPtr<FFaceState> Fitted = UE::MetaHuman::StateOps::FitFaceToDna(*FaceState, InFaceDna, InFitToTargetOptions, /*bInResetNeckRegion*/ bAdaptNeck);
	if (!Fitted)
	{
		return false;
	}

	ApplyFaceState(Fitted.ToSharedRef());

	if (bAdaptNeck)
	{
		UpdateFaceFromBody(ELodUpdateOption::All, /*bInUpdateNeutral*/ true);
		OnFaceStateChanged.Broadcast();   // second face mutation of this composition (neck refit)
	}

	return true;
}

bool UMetaHumanSkeletalMeshTool::ConformBody(const TArray<FVector3f>& InVertices, const TArray<FVector3f>& InJointRotations, bool bInRepose, bool bInEstimateJointsFromMesh, TSharedPtr<FBodyState>& OutBodyStateToCommit)
{
	// Build a candidate body state and return it for the caller's commit path; the owning asset is untouched.
	TSharedPtr<FBodyState> Conformed = UE::MetaHuman::StateOps::ConformBodyState(*BodyState, InVertices, InJointRotations, bInRepose, bInEstimateJointsFromMesh);
	if (!Conformed)
	{
		return false;
	}

	// previous implementation end-state parity: the applied live copy is unposed, and previous implementation's out-state aliased it.
	Conformed->SetEvaluatePose(false);
	ApplyBodyStateIfMeshDriven(*Conformed, EBodyMeshUpdateMode::Full);
	OutBodyStateToCommit = Conformed;
	return true;
}

bool UMetaHumanSkeletalMeshTool::SetBodyJoints(const TArray<FVector3f>& InTranslations, const TArray<FVector3f>& InRotations, bool bInImportHelperJoints, TSharedPtr<FBodyState>& OutBodyStateToCommit)
{
	// Apply imported joints to the current candidate without discarding the prior conform result.
	TSharedPtr<FBodyState> WithJoints = UE::MetaHuman::StateOps::SetBodyJointsState(*BodyState, InTranslations, InRotations, bInImportHelperJoints);
	if (!WithJoints)
	{
		return false;
	}

	WithJoints->SetEvaluatePose(false);
	ApplyBodyStateIfMeshDriven(*WithJoints, EBodyMeshUpdateMode::Full);
	OutBodyStateToCommit = WithJoints;
	return true;
}

bool UMetaHumanSkeletalMeshTool::SetBodyMesh(const TArray<FVector3f>& InVertices, bool bInRepositionHelperJoints, TSharedPtr<FBodyState>& OutBodyStateToCommit)
{
	// Apply imported vertices to a candidate state, then return it for commit.
	TSharedPtr<FBodyState> WithMesh = UE::MetaHuman::StateOps::SetBodyMeshState(*BodyState, InVertices, bInRepositionHelperJoints);
	if (!WithMesh)
	{
		return false;
	}

	WithMesh->SetEvaluatePose(false);
	ApplyBodyStateIfMeshDriven(*WithMesh, EBodyMeshUpdateMode::Full);
	OutBodyStateToCommit = WithMesh;
	return true;
}

bool UMetaHumanSkeletalMeshTool::ParametricFitToDnaBody(const FEditState& InEditState, const FIdentityModels& InIdentityModels, TSharedPtr<FBodyState>& OutBodyStateToCommit)
{
	if (!InEditState.bHasBodyDNA)
	{
		return false;
	}

	TArray<uint8> DNABuffer = InEditState.BodyDNABuffer;
	TSharedPtr<IDNAReader> BodyDnaReader = ReadDNAFromBuffer(&DNABuffer, EDNADataLayer::All);
	if (!BodyDnaReader.IsValid())
	{
		return false;
	}

	TSharedPtr<IDNAReader> HeadDna;
	if (InEditState.bHasFaceDNA)
	{
		TArray<uint8> DNAFaceBuffer = InEditState.FaceDNABuffer;
		HeadDna = ReadDNAFromBuffer(&DNAFaceBuffer, EDNADataLayer::All);
	}

	TArray<FVector3f> Vertices;
	if (GetMeshForBodyConforming(InIdentityModels, BodyDnaReader.ToSharedRef(), HeadDna, Vertices) != EImportErrorCode::Success)
	{
		return false;
	}

	TArray<FVector3f> JointTranslations;
	TArray<FVector3f> JointRotations;
	if (GetJointsForBodyConforming(InIdentityModels, BodyDnaReader.ToSharedRef(), JointTranslations, JointRotations) != EImportErrorCode::Success)
	{
		return false;
	}

	TSharedPtr<FBodyState> Conformed = UE::MetaHuman::StateOps::ConformBodyState(*BodyState, Vertices, JointRotations, /*bInRepose*/ true, /*bInEstimateJointsFromMesh*/ false);
	if (!Conformed)
	{
		return false;
	}

	// Preserve the conform result while applying the imported helper joints.
	TSharedPtr<FBodyState> WithJoints = UE::MetaHuman::StateOps::SetBodyJointsState(*Conformed, JointTranslations, JointRotations, /*bInImportHelperJoints*/ true);
	TSharedPtr<FBodyState> Result = WithJoints ? WithJoints : Conformed;

	Result->SetMetaHumanBodyType(EMetaHumanBodyType::BlendableBody);   // Internal tool logic preserves the surrounding state or mesh-update invariant.
	Result->SetEvaluatePose(false);
	ApplyBodyStateIfMeshDriven(*Result, EBodyMeshUpdateMode::Full);
	OutBodyStateToCommit = Result;
	return true;
}

bool UMetaHumanSkeletalMeshTool::FitToBodyDna(TSharedRef<IDNAReader> InBodyDna, EMetaHumanCharacterBodyFitOptions InBodyFitOptions)
{
	// Fit a candidate body state, then install its copy through the normal reproduction path.
	TSharedPtr<FBodyState> Fitted = UE::MetaHuman::StateOps::FitBodyToDna(*BodyState, InBodyDna, InBodyFitOptions);
	if (!Fitted)
	{
		return false;
	}

	TArray<FTransform> Unused;
	ApplyBodyState(*Fitted, EBodyMeshUpdateMode::Full, /*bInEvaluateBodyPose*/ false, Unused);
	return true;
}

bool UMetaHumanSkeletalMeshTool::SetToTargetPosedState(const FSharedBuffer& InPosedBodyStateBuffer)
{
	// Deserialize the posed input, fit the face from its vertices, then install an unposed body copy.
	TSharedPtr<FBodyState> Posed = UE::MetaHuman::StateOps::DeserializePosedBodyState(*BodyState, InPosedBodyStateBuffer);
	if (!Posed)
	{
		return false;
	}

	const FMetaHumanRigEvaluatedState PosedEval = Posed->GetVerticesAndVertexNormals();

	if (TSharedPtr<FFaceState> FittedFace = UE::MetaHuman::StateOps::FitFaceFromBodyVertices(*FaceState, PosedEval.Vertices))
	{
		ApplyFaceState(FittedFace.ToSharedRef());
	}

	TArray<FTransform> Unused;
	ApplyBodyState(*Posed, EBodyMeshUpdateMode::Minimal, /*bInEvaluateBodyPose*/ false, Unused);
	return true;
}

UMetaHumanSkeletalMeshTool::EImportErrorCode UMetaHumanSkeletalMeshTool::GetDataForConforming(const FIdentityModels& InIdentityModels, const FConformTemplateMeshes& InTemplateMeshes, const FImportFromTemplateParams& InImportParams, TMap<EHeadFitToTargetMeshes, TArray<FVector3f>>& OutVertices)
{
	return UE::MetaHuman::MeshOps::GetDataForConforming(InIdentityModels, InTemplateMeshes, InImportParams, OutVertices);
}

UMetaHumanSkeletalMeshTool::EImportErrorCode UMetaHumanSkeletalMeshTool::GetMeshForBodyConforming(const FIdentityModels& InIdentityModels, TSharedRef<IDNAReader> InBodyDna, TSharedPtr<IDNAReader> InHeadDna, TArray<FVector3f>& OutVertices)
{
	return UE::MetaHuman::StateOps::GetMeshForBodyConformingFromDna(InIdentityModels, InBodyDna, InHeadDna, OutVertices);
}

UMetaHumanSkeletalMeshTool::EImportErrorCode UMetaHumanSkeletalMeshTool::GetMeshForBodyConforming(const FIdentityModels& InIdentityModels, UObject* InBodyTemplateMesh, UObject* InHeadTemplateMesh, bool bInMatchVerticesByUVs, TArray<FVector3f>& OutVertices)
{
	return UE::MetaHuman::MeshOps::GetMeshForBodyConformingFromMeshes(InIdentityModels, InBodyTemplateMesh, InHeadTemplateMesh, bInMatchVerticesByUVs, OutVertices);
}

UMetaHumanSkeletalMeshTool::EImportErrorCode UMetaHumanSkeletalMeshTool::GetMeshForBodyConforming(const FIdentityModels& InIdentityModels, UObject* InBodyTemplateMesh, UObject* InHeadTemplateMesh, bool bInMatchVerticesByUVs, TArray<FVector>& OutVertices)
{
	TArray<FVector3f> Vertices;
	const EImportErrorCode ErrorCode = GetMeshForBodyConforming(InIdentityModels, InBodyTemplateMesh, InHeadTemplateMesh, bInMatchVerticesByUVs, Vertices);
	OutVertices.Reset();
	OutVertices.Reserve(Vertices.Num());
	for (const FVector3f& V : Vertices)
	{
		OutVertices.Add(FVector(V));
	}
	return ErrorCode;
}

UMetaHumanSkeletalMeshTool::EImportErrorCode UMetaHumanSkeletalMeshTool::GetJointsForBodyConforming(const FIdentityModels& InIdentityModels, TSharedRef<IDNAReader> InBodyDna, TArray<FVector3f>& OutJointWorldTranslations, TArray<FVector3f>& OutJointRotations)
{
	return UE::MetaHuman::StateOps::GetJointsForBodyConformingFromDna(InIdentityModels, InBodyDna, OutJointWorldTranslations, OutJointRotations);
}

UMetaHumanSkeletalMeshTool::EImportErrorCode UMetaHumanSkeletalMeshTool::GetJointsForBodyConforming(const FIdentityModels& InIdentityModels, USkeletalMesh* InSkelMesh, TArray<FVector3f>& OutJointWorldTranslations, TArray<FVector3f>& OutJointRotations)
{
	return UE::MetaHuman::MeshOps::GetJointsForBodyConformingFromMesh(InIdentityModels, InSkelMesh, OutJointWorldTranslations, OutJointRotations);
}

UMetaHumanSkeletalMeshTool::EImportErrorCode UMetaHumanSkeletalMeshTool::GetJointsForBodyConforming(const FIdentityModels& InIdentityModels, USkeletalMesh* InSkelMesh, TArray<FVector>& OutJointWorldTranslations, TArray<FVector>& OutJointRotations)
{
	TArray<FVector3f> JointTranslations, JointRotations;
	const EImportErrorCode ErrorCode = GetJointsForBodyConforming(InIdentityModels, InSkelMesh, JointTranslations, JointRotations);
	OutJointWorldTranslations.Reset();
	OutJointWorldTranslations.Reserve(JointTranslations.Num());
	for (const FVector3f& V : JointTranslations)
	{
		OutJointWorldTranslations.Add(FVector(V));
	}
	OutJointRotations.Reset();
	OutJointRotations.Reserve(JointRotations.Num());
	for (const FVector3f& V : JointRotations) { OutJointRotations.Add(FVector(V)); }
	return ErrorCode;
}

// ============================================================================
// DNA
// ============================================================================

TSharedPtr<IDNAReader> UMetaHumanSkeletalMeshTool::ApplyFaceDna(const FEditState& InEditState, const FIdentityModels& InIdentityModels, TSharedRef<IDNAReader> InFaceDna, ELodUpdateOption InLodUpdateOption, bool bInResettingToArchetypeDNA, bool& bOutFaceMeshWasUpdated, USkeletalMesh*& OutFaceMesh)
{
	// Reset outputs before validating the target and merging reader data.
	bOutFaceMeshWasUpdated = false;

	USkeletalMesh* FaceMesh = FaceMeshTarget.Get();
	if (!FaceMesh)
	{
		return nullptr;
	}

	if (!FMetaHumanSkeletalMeshUtils::CheckDNACompatibility(USkelMeshDNAUtils::GetDNAReader(FaceMesh).Get(), &InFaceDna.Get()))
	{
		return nullptr;
	}

	// Merge face reader data with body data when available; otherwise use the face reader directly.
	TSharedPtr<IDNAReader> MergedFaceDna;
	USkeletalMesh* BodyMesh = BodyMeshTarget.Get();
	TSharedPtr<IDNAReader> BodyMeshDnaReader = BodyMesh ? USkelMeshDNAUtils::GetDNAReader(BodyMesh) : nullptr;
	if (BodyMesh && BodyMeshDnaReader)
	{
		TSharedPtr<IDNAReader> BodyDnaForMerge;
		if (InEditState.bFixedBodyType && InEditState.bHasBodyDNA)
		{
			TArray<uint8> DNABuffer = InEditState.BodyDNABuffer;
			BodyDnaForMerge = ReadDNAFromBuffer(&DNABuffer, EDNADataLayer::All);
		}
		else
		{
			// Ensure the body DNA is updated from the body state.
			BodyDnaForMerge = UE::MetaHuman::StateOps::BodyStateToDna(*BodyState, BodyMeshDnaReader);
		}

		const bool bUpdateDescendentFaceJoints = bInResettingToArchetypeDNA;
		MergedFaceDna = UE::MetaHuman::StateOps::BuildMergedFaceDna(InIdentityModels, *BodyState, *FaceState, BodyDnaForMerge, InFaceDna.ToSharedPtr(), bUpdateDescendentFaceJoints);
		if (!MergedFaceDna)
		{
			return nullptr;
		}
	}
	else
	{
		// No body (or the body carries no DNA user data): the face DNA applies as-is.
		MergedFaceDna = InFaceDna.ToSharedPtr();
	}

	const bool bHasBlendShapes = InFaceDna->GetBlendShapeChannelCount() > 0;
	if (!bHasBlendShapes)
	{
		const FMetaHumanRigEvaluatedState VerticesAndNormals = FaceState->Evaluate();

		if (!bInResettingToArchetypeDNA)
		{
			const float Tolerance = 0.001f;
			if (!FMetaHumanSkeletalMeshUtils::CompareDnaToStateVertices(MergedFaceDna, VerticesAndNormals.Vertices, FaceState.ToSharedPtr(), Tolerance))
			{
				UE_LOG(LogMetaHumanTechMeshEditorTools, Warning, TEXT("DNA vertices mismatch with the State"));
			}
		}

		UE::MetaHuman::MeshOps::ApplyDnaToFaceMeshJointsOnly(FaceMesh, FaceDnaMap, MergedFaceDna.ToSharedRef());

		// Joint-only updates preserve the mesh and map, then reproduce the current face state.
		ReproduceFace(VerticesAndNormals, InLodUpdateOption);
		bOutFaceMeshWasUpdated = true;
		OutFaceMesh = FaceMesh;
	}
	else
	{
		// Blendshape DNA: the face mesh is recreated wholesale
		if (USkeletalMesh* CreatedFaceMesh = UE::MetaHuman::Construction::CreateFaceMeshFromDna(FaceSkeleton, GetTransientPackage(), MergedFaceDna))
		{
			OutFaceMesh = CreatedFaceMesh;
			FaceMeshTarget = CreatedFaceMesh;
			FaceDnaMap = MakeShareable(USkelMeshDNAUtils::CreateMapForUpdatingNeutralMesh(CreatedFaceMesh));
			OnFaceMeshUpdated.Broadcast(/*bNeedsUpdateComponent*/ true);   // The replacement mesh requires component refresh.
			bOutFaceMeshWasUpdated = true;
		}
	}

	return MergedFaceDna;
}

TSharedPtr<IDNAReader> UMetaHumanSkeletalMeshTool::AlignFaceDnaWithBody(const FIdentityModels& InIdentityModels, TSharedPtr<IDNAReader> InFaceDna, TSharedPtr<IDNAReader> InBodyDna, TSharedPtr<IDNAReader> InFaceMeshReferenceDna, bool bInUpdateDescendantFaceJoints) const
{
	return UE::MetaHuman::StateOps::AlignFaceDnaWithBody(InIdentityModels, InFaceMeshReferenceDna, *BodyState, *FaceState, InFaceDna, InBodyDna, bInUpdateDescendantFaceJoints);
}

TSharedPtr<IDNAReader> UMetaHumanSkeletalMeshTool::GetBodyDnaFromCurrentState(TSharedPtr<IDNAReader> InBaseDna) const
{
	return UE::MetaHuman::StateOps::BodyStateToDna(*BodyState, InBaseDna);
}

bool UMetaHumanSkeletalMeshTool::UpdateBodyMeshFromDnaInPlace(TSharedRef<IDNAReader> InBodyDNAReader)
{
	USkeletalMesh* BodyMesh = BodyMeshTarget.Get();
	if (!BodyMesh)
	{
		return false;
	}
	return UE::MetaHuman::MeshOps::UpdateBodyMeshFromDnaInPlace(BodyMesh, BodyDnaMap, InBodyDNAReader);
}

// ============================================================================
// Reconfiguration / outputs
// ============================================================================

void UMetaHumanSkeletalMeshTool::SetMetaHumanBodyType(EMetaHumanBodyType InBodyType, EBodyMeshUpdateMode InUpdateMode)
{
	// Internal tool logic preserves the surrounding state or mesh-update invariant.
	BodyState->SetMetaHumanBodyType(InBodyType);
	bBodyDirtySinceCommit = true;

	const FMetaHumanRigEvaluatedState BodyEval = BodyState->GetVerticesAndVertexNormals();
	if (InUpdateMode == EBodyMeshUpdateMode::Minimal)
	{
		ReproduceBody(BodyEval, ELodUpdateOption::LOD0Only, /*bInUpdateDnaState*/ false);
		UpdateFaceFromBody(ELodUpdateOption::LOD0Only, /*bInUpdateNeutral*/ false);
	}
	else
	{
		ReproduceBody(BodyEval, ELodUpdateOption::All, /*bInUpdateDnaState*/ true);
		UpdateFaceFromBody(ELodUpdateOption::All, /*bInUpdateNeutral*/ true);
	}

	OnBodyStateChanged.Broadcast();
	OnFaceStateChanged.Broadcast();   // Internal tool logic preserves the surrounding state or mesh-update invariant.
}

void UMetaHumanSkeletalMeshTool::SetMetaHumanBodyTypeWithPrebuiltMesh(EMetaHumanBodyType InBodyType, TNotNull<USkeletalMesh*> InPrebuiltBodyMesh, TNotNull<UObject*> InMeshOuter, USkeletalMesh*& OutBodyMesh)
{
	// Install the duplicated prebuilt body target, then reproduce the dependent face and broadcast body before face.
	BodyState->SetMetaHumanBodyType(InBodyType);
	bBodyDirtySinceCommit = true;

	OutBodyMesh = UE::MetaHuman::DuplicatePrebuiltBodyMesh(InPrebuiltBodyMesh, InMeshOuter);
	BodyMeshTarget = OutBodyMesh;   // re-attach: the prebuilt duplicate replaces the working body target

	UpdateFaceFromBody(ELodUpdateOption::All, /*bInUpdateNeutral*/ false);
	OnBodyStateChanged.Broadcast();
	OnFaceStateChanged.Broadcast();   // Internal tool logic preserves the surrounding state or mesh-update invariant.
}

bool UMetaHumanSkeletalMeshTool::UpdateMeshesFromConformIteration(const FMetaHumanRigEvaluatedState& InBodyVerticesAndNormals, const FMetaHumanRigEvaluatedState& InFaceVerticesAndNormals, const TArray<FVector3f>& InJointTranslations, const TArray<FRotator3f>& InJointRotations, TArray<FTransform>& OutDebugBoneTransforms)
{
	USkeletalMesh* FaceMesh = FaceMeshTarget.Get();
	USkeletalMesh* BodyMesh = BodyMeshTarget.Get();
	if (!FaceMesh || !BodyMesh)
	{
		OutDebugBoneTransforms.Reset();
		return false;
	}
	return UE::MetaHuman::MeshOps::UpdateMeshesFromConformIteration(
		FaceMesh, BodyMesh, FaceDnaMap, BodyDnaMap,
		*FaceState, *BodyState,
		InBodyVerticesAndNormals, InFaceVerticesAndNormals, InJointTranslations, InJointRotations, OutDebugBoneTransforms);
}

void UMetaHumanSkeletalMeshTool::GetDebugBoneTransforms(TArray<FTransform>& OutDebugBoneTransforms) const
{
	USkeletalMesh* BodyMesh = BodyMeshTarget.Get();
	if (!BodyMesh)
	{
		OutDebugBoneTransforms.Reset();
		return;
	}
	UE::MetaHuman::MeshOps::GetDebugBoneTransforms(BodyMesh, BodyDnaMap, *BodyState, OutDebugBoneTransforms);
}

USkeletalMesh* UMetaHumanSkeletalMeshTool::CreateCombinedFaceAndBodyMesh(const FString& InAssetPath) const
{
	USkeletalMesh* FaceMesh = FaceMeshTarget.Get();
	USkeletalMesh* BodyMesh = BodyMeshTarget.Get();
	if (!FaceMesh || !BodyMesh)
	{
		return nullptr;
	}
	return UE::MetaHuman::MeshOps::CreateCombinedFaceAndBodyMesh(FaceMesh, BodyMesh, InAssetPath);
}

void UMetaHumanSkeletalMeshTool::UpdatePhysicsAssetFromBodyState(TNotNull<UPhysicsAsset*> InOutPhysicsAsset) const
{
	UE::MetaHuman::MeshOps::UpdatePhysicsAssetFromBodyState(InOutPhysicsAsset, *BodyState);
}

void UMetaHumanSkeletalMeshTool::EnableSkeletalPostProcessing(USkeletalMesh* InFaceMesh, USkeletalMesh* InBodyMesh, const FSoftObjectPath& InFaceABP, const FSoftObjectPath& InBodyABP)
{
	if (InFaceMesh)
	{
		FMetaHumanCommonDataUtils::SetPostProcessAnimBP(InFaceMesh, InFaceABP.GetLongPackageName());
	}
	if (InBodyMesh)
	{
		FMetaHumanCommonDataUtils::SetPostProcessAnimBP(InBodyMesh, InBodyABP.GetLongPackageName());
	}
}

void UMetaHumanSkeletalMeshTool::DisableSkeletalPostProcessing(USkeletalMesh* InFaceMesh, USkeletalMesh* InBodyMesh)
{
	if (InFaceMesh)
	{
		FMetaHumanCommonDataUtils::SetPostProcessAnimBP(InFaceMesh, {});
	}
	if (InBodyMesh)
	{
		FMetaHumanCommonDataUtils::SetPostProcessAnimBP(InBodyMesh, {});
	}
}

ELodUpdateOption UMetaHumanSkeletalMeshTool::GetUpdateOptionForEditing()
{
	return UE::MetaHuman::CVarMetaHumanTechToolsUpdateAllLODsOnFaceEdit.GetValueOnGameThread() ? ELodUpdateOption::All : ELodUpdateOption::LOD0Only;
}

#undef LOCTEXT_NAMESPACE
