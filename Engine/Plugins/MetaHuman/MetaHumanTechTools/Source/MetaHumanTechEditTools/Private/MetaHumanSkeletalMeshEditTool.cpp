// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanSkeletalMeshEditTool.h"

#include "SkeletalMeshTool/SkeletalMeshToolInternal.h"
#include "MetaHumanSkeletalMeshEditToolConfig.h"
#include "MetaHumanTechEditToolsLog.h"
#include "MetaHumanSkeletalMeshUtils.h"
#include "MetaHumanCommonDataUtils.h"

#include "SkelMeshDNAUtils.h"
#include "DNAReader.h"
#include "DNAUtils.h"
#include "HAL/IConsoleManager.h"
#include "ScopedTransaction.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "MetaHumanSkeletalMeshEditTool"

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

	static USkeletalMesh* DuplicatePrebuiltBodyMesh(TNotNull<USkeletalMesh*> InPrebuiltBodyMesh, TNotNull<UObject*> InOuter)
	{
		// DuplicateObject is templated on the source-object type; template argument deduction does not
		// consider TNotNull's implicit conversion, so convert to plain pointers first.
		USkeletalMesh* PrebuiltMesh = InPrebuiltBodyMesh;
		UObject* Outer = InOuter;
		return DuplicateObject(PrebuiltMesh, Outer);
	}
}

UMetaHumanSkeletalMeshEditTool::UMetaHumanSkeletalMeshEditTool()
	// Live states start as empty shared values (the previous implementation FMetaHumanSkeletalMeshEditData pattern).
	: FaceState(MakeShared<FFaceState>())
	, BodyState(MakeShared<FBodyState>())
{
}

// ============================================================================
// Construction & lifecycle
// ============================================================================

bool UMetaHumanSkeletalMeshEditTool::Initialize(const FInitParams& InParams)
{
	check(!HasAnyFlags(RF_ClassDefaultObject));

	ToolName = InParams.ToolName;
	SetTransactionLabel(InParams.TransactionSessionName);

	// The host owns the target set. The tool writes generated meshes into it.
	TargetSet = InParams.TargetSet;
	if (!ensure(TargetSet))
	{
		return false;
	}

	Config = InParams.Config;
	if (!ensure(Config))
	{
		return false;
	}
	bUpdateNeutralOnlyWithFaceDna = false;

	// Retained rather than used locally: a fixed-body selection made later has to re-resolve the catalog, and
	// the config is the only thing that can validate a body name against it.

	// The config owns and caches the solver models, sharing them across every character that references it.
	const TSharedPtr<FIdentityModels> ConfigIdentityModels = Config->GetOrBuildIdentityModels();
	if (!ConfigIdentityModels.IsValid())
	{
		UE_LOGF(LogMetaHumanTechEditTools, Error,
			"Initialize: identity config '%ls' failed to build its identity models", *Config->GetName());
		return false;
	}

	const bool bFixedBodyType = Config->BodyMode == EMetaHumanIdentityBodyMode::FixedMeshSet;

	FEditState EditState = InParams.InitialState;
	EditState.bFixedBodyType = bFixedBodyType;

	FCreationParams CreationParams;
	CreationParams.OuterForGeneratedAssets = InParams.OuterForGeneratedAssets;
	OuterForGeneratedAssets = InParams.OuterForGeneratedAssets;
	CreationParams.bCreateMeshFromDNA = false;
	CreationParams.bBuildArchetypeMeshesFromDna = false;
	CreationParams.FaceArchetypeMeshAsset = Config->FaceArchetypeMesh.ToSoftObjectPath();
	CreationParams.IdentityModels = ConfigIdentityModels;

	FSetupParams SetupParams;
	SetupParams.Extensions = InParams.Extensions;

	if (bFixedBodyType)
	{
		// Resolve the character's selection, then the config default. Check each entry because catalog data can be stale.
		const FMetaHumanIdentityBodyMesh* ResolvedBodyMesh = EditState.BodyMeshName.IsNone()
			? nullptr
			: Config->FindBodyMesh(EditState.BodyMeshName);

		if (!ResolvedBodyMesh && !EditState.BodyMeshName.IsNone())
		{
			// The catalog may change after the character is saved. Fall back when the selection is stale.
			UE_LOGF(LogMetaHumanTechEditTools, Warning,
				"Initialize: body selection '%ls' matches no entry in identity config '%ls'; using the default",
				*EditState.BodyMeshName.ToString(), *Config->GetName());
		}

		if (!ResolvedBodyMesh)
		{
			ResolvedBodyMesh = Config->FindDefaultBodyMesh();
		}

		if (!ResolvedBodyMesh)
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error,
				"Initialize: identity config '%ls' is in fixed body mode but its DefaultBodyMesh '%ls' matches no "
				"entry in its BodyMeshSet",
				*Config->GetName(), *Config->DefaultBodyMesh.ToString());
			return false;
		}

		// Record the resolved entry so a stale selection is fixed instead of reported on every load.
		EditState.BodyMeshName = ResolvedBodyMesh->Name;

		CreationParams.BodyArchetypeMeshAsset = ResolvedBodyMesh->Mesh.ToSoftObjectPath();
		if (CreationParams.BodyArchetypeMeshAsset.IsNull())
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error,
				"Initialize: body '%ls' in identity config '%ls' has no Mesh set",
				*ResolvedBodyMesh->Name.ToString(), *Config->GetName());
			return false;
		}

		// Fixed bodies use the prebuilt mesh. Face-from-body adapts to its combined head/body mesh.
		CreationParams.bBodyMeshDrivenByState = false;

		USkeletalMesh* CombinedBodyMesh = ResolvedBodyMesh->CombinedMesh.LoadSynchronous();
		const TSharedPtr<IDNAReader> CombinedBodyDnaReader = Config->LoadCombinedBodyDnaReader();
		if (!CombinedBodyMesh || !CombinedBodyDnaReader.IsValid())
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error,
				"Initialize: fixed body mode requires body '%ls' to have a CombinedMesh (%ls) and identity config "
				"'%ls' to have a loadable CombinedBodyDna (%ls)",
				*ResolvedBodyMesh->Name.ToString(),
				CombinedBodyMesh ? TEXT("set") : TEXT("missing"),
				*Config->GetName(),
				CombinedBodyDnaReader.IsValid() ? TEXT("loaded") : TEXT("missing"));
			return false;
		}

		FMetaHumanSkelMeshToolNeckAdaptParams FixedBodyNeckAdaptParams;
		FixedBodyNeckAdaptParams.CombinedArchetypeDna = CombinedBodyDnaReader;
		FixedBodyCombinedMesh = CombinedBodyMesh;
		ActiveFixedBodyMeshName = ResolvedBodyMesh->Name;
		FixedBodyNeckAdaptParams.GetCombinedBodyMesh = [this](EMetaHumanBodyType) -> USkeletalMesh*
			{
				return FixedBodyCombinedMesh;
			};
		CreationParams.NeckAdaptParams = MoveTemp(FixedBodyNeckAdaptParams);

		// Match the neck-adapt setup sequencing: evaluate the face state before face-from-body, and only update
		// the neutral when face DNA is present (never, for a fixed body).
		SetupParams.bEvaluateFaceStateBeforeFaceFromBody = true;
		SetupParams.bUpdateNeutralOnlyWithFaceDna = true;
		bUpdateNeutralOnlyWithFaceDna = SetupParams.bUpdateNeutralOnlyWithFaceDna;
	}
	else
	{
		// Parametric body: the mesh is deformed from the solved body state, and face-from-body is state-driven
		// (no neck-adapt), so the archetype body mesh comes from the config rather than a catalog entry.
		CreationParams.BodyArchetypeMeshAsset = Config->BodyArchetypeMesh.ToSoftObjectPath();
	}

	const bool bBuiltMeshes = BuildMeshesAndHydrateStates(EditState, CreationParams);
	if (!bBuiltMeshes)
	{
		UE_LOGF(LogMetaHumanTechEditTools, Error,
			"Initialize: failed to build the face and body meshes from identity config '%ls'", *Config->GetName());
		return false;
	}

	Setup(EditState, SetupParams);

	return true;
}

bool UMetaHumanSkeletalMeshEditTool::BuildMeshesAndHydrateStates(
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
		return false;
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
		return false;
	}

	// A fixed body-mesh config supplies no body solver, so the hydrated body is an inert placeholder. Latch that
	// here: it gates body serialization, evaluation and reproduction for the tool's lifetime.
	bHasBodyModel = InParams.IdentityModels->Body.IsValid();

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

	// Attach the newly built meshes and their DNA maps to the host-owned target set.
	if (!ensure(TargetSet))
	{
		return false;
	}
	TargetSet->FaceMesh = FaceMesh;
	TargetSet->BodyMesh = BodyMesh;
	TargetSet->FaceDnaMap = NewFaceDnaMap;
	TargetSet->BodyDnaMap = NewBodyDnaMap;

	return true;
}

USkeletalMesh* UMetaHumanSkeletalMeshEditTool::GetFaceMeshTarget() const
{
	return TargetSet ? TargetSet->FaceMesh : nullptr;
}

USkeletalMesh* UMetaHumanSkeletalMeshEditTool::GetBodyMeshTarget() const
{
	return TargetSet ? TargetSet->BodyMesh : nullptr;
}

TSharedPtr<FDNAToSkelMeshMap> UMetaHumanSkeletalMeshEditTool::GetFaceDnaMap() const
{
	return TargetSet ? TargetSet->FaceDnaMap : nullptr;
}

TSharedPtr<FDNAToSkelMeshMap> UMetaHumanSkeletalMeshEditTool::GetBodyDnaMap() const
{
	return TargetSet ? TargetSet->BodyDnaMap : nullptr;
}

void UMetaHumanSkeletalMeshEditTool::AttachFaceMeshTarget(USkeletalMesh* InFaceMesh, TSharedPtr<FDNAToSkelMeshMap> InFaceDnaMap)
{
	if (!ensure(TargetSet))
	{
		return;
	}

	TargetSet->FaceMesh = InFaceMesh;
	TargetSet->FaceDnaMap = MoveTemp(InFaceDnaMap);
}

void UMetaHumanSkeletalMeshEditTool::AttachBodyMeshTarget(
	USkeletalMesh* InBodyMesh,
	TSharedPtr<FDNAToSkelMeshMap> InBodyDnaMap)
{
	if (!ensure(TargetSet))
	{
		return;
	}

	TargetSet->BodyMesh = InBodyMesh;
	TargetSet->BodyDnaMap = MoveTemp(InBodyDnaMap);
}


// Perform the post-initialize reproduction pass without dirtying committed state or broadcasting.
void UMetaHumanSkeletalMeshEditTool::Setup(const FEditState& InEditState, const FSetupParams& InParams)
{
	USkeletalMesh* FaceMesh = GetFaceMeshTarget();
	USkeletalMesh* BodyMesh = GetBodyMeshTarget();
	if (!FaceMesh || !BodyMesh)
	{
		// Detached or stale targets make setup a no-op.
		UE_LOGF(LogMetaHumanTechEditTools, Warning,
			"Setup: no-op for tool '%ls' - %ls target is detached or stale",
			*ToolName.ToString(), !FaceMesh ? TEXT("face mesh") : TEXT("body mesh"));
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
		if (BodyDnaReader.IsValid())
		{
			UE::MetaHuman::MeshOps::UpdateBodyMeshFromDnaForBuild(BodyMesh, GetBodyDnaMap(), BodyDnaReader.ToSharedRef(), *BodyState);
		}
		else
		{
			// Setup continues so the face mesh is still built and published, but the result is degraded, not merely
			// missing a body update: the face path below reproduces against this same un-updated BodyMesh, so the
			// face is bind-posed against the archetype body rather than the DNA's. Hence Error, not Warning.
			UE_LOGF(LogMetaHumanTechEditTools, Error,
				"Setup: tool '%ls' - failed to parse body DNA buffer; body mesh left unchanged and the face will be "
				"reproduced against it", *ToolName.ToString());
		}
	}
	else if (bBodyMeshDrivenByState && bHasBodyModel)
	{
		const FMetaHumanRigEvaluatedState BodyEval = BodyState->GetVerticesAndVertexNormals();
		UE::MetaHuman::MeshOps::ReproduceBodyMesh(BodyMesh, GetBodyDnaMap(), *BodyState, BodyEval, ELodUpdateOption::All, true, PreviewMergedHeadAndBodyMesh, &PreviewMergedMeshMapping);
	}
	// else: the body mesh is a prebuilt asset; body mesh replacement is handled by the caller.

	if (InParams.bEvaluateFaceStateBeforeFaceFromBody)
	{
		const FMetaHumanRigEvaluatedState FaceEval = FaceState->Evaluate();
		UE::MetaHuman::MeshOps::ReproduceFaceMesh(FaceMesh, GetFaceDnaMap(), *FaceState, FaceEval, GetUpdateOptionForEditing(), PreviewMergedHeadAndBodyMesh, &PreviewMergedMeshMapping);
	}

	// Select neutral updating from the input state, then choose neck-adapt or state-driven face-from-body.
	bUpdateNeutralOnlyWithFaceDna = InParams.bUpdateNeutralOnlyWithFaceDna;
	const bool bUpdateNeutral = bUpdateNeutralOnlyWithFaceDna ? InEditState.bHasFaceDNA : true;
	if (NeckAdaptParams.IsSet())
	{
		// Skip only the adaptation when the combined mesh cannot be resolved - do not return. By this point
		// ReproduceFaceMesh may already have written new LOD vertices, and the tail of this function is what
		// rebuilds the render data and mesh description from them; returning early would leave the face mesh
		// modified but unpublished while Initialize still reported success.
		if (USkeletalMesh* CombinedMesh = ResolveNeckAdaptCombinedMesh())
		{
			const UE::MetaHuman::MeshOps::FNeckAdaptInputs Inputs = UE::MetaHuman::MeshOps::SnapshotNeckAdaptInputs(CombinedMesh, NeckAdaptParams->CombinedArchetypeDna.ToSharedRef());
			TSharedRef<FFaceState> NewFace = UE::MetaHuman::MeshOps::AdaptNeckState(*FaceState, Inputs);
			FaceState = NewFace;
			const FMetaHumanRigEvaluatedState FaceEval = NewFace->Evaluate();
			UE::MetaHuman::MeshOps::ReproduceFaceAfterBody(FaceMesh, BodyMesh, GetFaceDnaMap(), *NewFace, FaceEval, ELodUpdateOption::All, bUpdateNeutral, PreviewMergedHeadAndBodyMesh, &PreviewMergedMeshMapping);
		}
	}
	else
	{
		TSharedRef<FFaceState> NewFace = UE::MetaHuman::StateOps::FaceFromBodyCore(*FaceState, *BodyState);
		FaceState = NewFace;
		const FMetaHumanRigEvaluatedState FaceEval = NewFace->Evaluate();
		UE::MetaHuman::MeshOps::ReproduceFaceAfterBody(FaceMesh, BodyMesh, GetFaceDnaMap(), *NewFace, FaceEval, ELodUpdateOption::All, bUpdateNeutral, PreviewMergedHeadAndBodyMesh, &PreviewMergedMeshMapping);
	}

	FMetaHumanSkeletalMeshUtils::UpdateMeshDescriptionFromLODModelVerticesNormalsAndTangents(FaceMesh);

	// Each extension is applied only when requested: an unset option leaves that part of the archetype alone,
	// which is not the same as applying an empty/none variant over it. One reproduction covers them all.
	const FInitExtensionParams& Extensions = InParams.Extensions;
	if (Extensions.EyelashesVariantIndex.IsSet() || Extensions.Teeth.IsSet())
	{
		if (Extensions.EyelashesVariantIndex.IsSet())
		{
			UE::MetaHuman::StateOps::SetEyelashesVariant(*FaceState, Extensions.EyelashesVariantIndex.GetValue());
		}

		if (Extensions.Teeth.IsSet())
		{
			UE::MetaHuman::StateOps::SetTeethExpressionActivations(*FaceState, Extensions.Teeth.GetValue());
			UE::MetaHuman::StateOps::SetTeethVariant(*FaceState, Extensions.Teeth.GetValue());
		}

		const FMetaHumanRigEvaluatedState FaceEval = FaceState->Evaluate();
		UE::MetaHuman::MeshOps::ReproduceFaceMesh(FaceMesh, GetFaceDnaMap(), *FaceState, FaceEval, ELodUpdateOption::All, PreviewMergedHeadAndBodyMesh, &PreviewMergedMeshMapping);
	}

	USkelMeshDNAUtils::RebuildRenderData(FaceMesh);
	FMetaHumanSkeletalMeshUtils::UpdateMeshDescriptionFromLODModel(FaceMesh);
}

UMetaHumanSkeletalMeshEditTool::FIdentityModels UMetaHumanSkeletalMeshEditTool::CreateIdentityModels(const FIdentityModelInitParams& InParams)
{
	return UE::MetaHuman::Construction::CreateIdentityModels(InParams);
}

USkeletalMesh* UMetaHumanSkeletalMeshEditTool::CreateFaceMeshFromDna(const FSoftObjectPath& InSkeleton, TNotNull<UObject*> InOuter, const TSharedPtr<IDNAReader>& InDNAReader)
{
	// Delegate mesh construction; ownership remains with the caller-supplied outer.
	return UE::MetaHuman::Construction::CreateFaceMeshFromDna(InSkeleton, InOuter, InDNAReader);
}

USkeletalMesh* UMetaHumanSkeletalMeshEditTool::CreateBodyMeshFromDna(const FSoftObjectPath& InSkeleton, TNotNull<UObject*> InOuter, const TSharedPtr<IDNAReader>& InDNAReader)
{
	return UE::MetaHuman::Construction::CreateBodyMeshFromDna(InSkeleton, InOuter, InDNAReader);
}

USkeletalMesh* UMetaHumanSkeletalMeshEditTool::ImportBodyDna(TSharedRef<IDNAReader> InBodyDNAReader)
{
	USkeletalMesh* BodyMesh = GetBodyMeshTarget();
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

UPhysicsAsset* UMetaHumanSkeletalMeshEditTool::CreatePhysicsAssetForCharacter(UPhysicsAsset* InArchetype, const FString& InCharacterName, TNotNull<UObject*> InOuter, const FBodyState& InBodyState) const
{
	return UE::MetaHuman::Construction::CreatePhysicsAssetForCharacter(InArchetype, InCharacterName, InOuter, InBodyState);
}

// ============================================================================
// State access & queries
// ============================================================================

UMetaHumanSkelMeshTargetSet* UMetaHumanSkeletalMeshEditTool::GetMeshTargets() const
{
	return TargetSet;
}

void UMetaHumanSkeletalMeshEditTool::SetTargetSet(UMetaHumanSkelMeshTargetSet* InTargetSet)
{
	TargetSet = InTargetSet;
}

TConstArrayView<FMetaHumanIdentityBodyMesh> UMetaHumanSkeletalMeshEditTool::GetAvailableBodyMeshes() const
{
	return Config && Config->BodyMode == EMetaHumanIdentityBodyMode::FixedMeshSet
		? TConstArrayView<FMetaHumanIdentityBodyMesh>(Config->BodyMeshSet)
		: TConstArrayView<FMetaHumanIdentityBodyMesh>();
}

FName UMetaHumanSkeletalMeshEditTool::GetSelectedBodyMesh() const
{
	return CommittedEditState.BodyMeshName;
}

bool UMetaHumanSkeletalMeshEditTool::SetFixedBodyMesh(FName InBodyMeshName)
{
	if (!Config || Config->BodyMode != EMetaHumanIdentityBodyMode::FixedMeshSet)
	{
		UE_LOGF(LogMetaHumanTechEditTools, Warning, "SetFixedBodyMesh rejected: tool is not in FixedMeshSet mode");
		return false;
	}

	if (CommittedEditState.BodyMeshName == InBodyMeshName)
	{
		return true;
	}

	const FMetaHumanIdentityBodyMesh* BodyDefinition = Config->FindBodyMesh(InBodyMeshName);
	if (!BodyDefinition)
	{
		UE_LOGF(LogMetaHumanTechEditTools, Warning, "SetFixedBodyMesh rejected: body '%ls' was not found", *InBodyMeshName.ToString());
		return false;
	}

	USkeletalMesh* CatalogBodyMesh = BodyDefinition->Mesh.LoadSynchronous();
	USkeletalMesh* NewCombinedMesh = BodyDefinition->CombinedMesh.LoadSynchronous();
	if (!CatalogBodyMesh || !NewCombinedMesh || !OuterForGeneratedAssets)
	{
		UE_LOGF(LogMetaHumanTechEditTools, Warning, "SetFixedBodyMesh rejected: body '%ls' is missing Mesh, CombinedMesh, or a working outer", *InBodyMeshName.ToString());
		return false;
	}

	// The face half of this operation is not optional: the documented contract re-adapts the face to the new
	// body's combined mesh, and the caller treats a false return as "nothing changed, revert the selection UI".
	// Check face-adaptation prerequisites before changing the body.
	if (!GetFaceMeshTarget() || !NeckAdaptParams.IsSet())
	{
		UE_LOGF(LogMetaHumanTechEditTools, Warning,
			"SetFixedBodyMesh rejected: body '%ls' cannot be adapted because the face target or neck adaptation data is unavailable",
			*InBodyMeshName.ToString());
		return false;
	}

	USkeletalMesh* NewBodyMesh = UE::MetaHuman::DuplicatePrebuiltBodyMesh(CatalogBodyMesh, OuterForGeneratedAssets);
	if (!NewBodyMesh)
	{
		UE_LOGF(LogMetaHumanTechEditTools, Warning, "SetFixedBodyMesh rejected: failed to duplicate body '%ls'", *InBodyMeshName.ToString());
		return false;
	}

	// Modify the persistent host tool so the body selection can be undone after the transient tool closes.
	const FText TransactionLabel = LOCTEXT("SetFixedBodyMesh", "Select MetaHuman Body");
	FScopedTransaction Transaction(TransactionLabel);
	Modify();

	const TSharedPtr<FDNAToSkelMeshMap> NewBodyDnaMap =
		MakeShareable(USkelMeshDNAUtils::CreateMapForUpdatingNeutralMesh(NewBodyMesh));
	if (!NewBodyDnaMap.IsValid())
	{
		UE_LOGF(LogMetaHumanTechEditTools, Warning, "SetFixedBodyMesh rejected: failed to create a DNA map for body '%ls'", *InBodyMeshName.ToString());
		return false;
	}

	AttachBodyMeshTarget(NewBodyMesh, NewBodyDnaMap);
	FixedBodyCombinedMesh = NewCombinedMesh;
	ActiveFixedBodyMeshName = BodyDefinition->Name;
	CommittedEditState.BodyMeshName = BodyDefinition->Name;
	// Broadcast face state only when the face was rebuilt.
	const bool bFaceRebuilt = RebuildFaceForFixedBody();
	OnMeshTargetsChanged.Broadcast();
	if (bFaceRebuilt)
	{
		OnFaceMeshUpdated.Broadcast(/*bNeedsUpdateComponent*/ false);
		OnFaceStateChanged.Broadcast();
	}
	NotifyCommitted();
	return true;
}

TSharedRef<const UMetaHumanSkeletalMeshEditTool::FFaceState> UMetaHumanSkeletalMeshEditTool::GetFaceState() const
{
	return FaceState;
}

TSharedRef<const UMetaHumanSkeletalMeshEditTool::FBodyState> UMetaHumanSkeletalMeshEditTool::GetBodyState() const
{
	return BodyState;
}

bool UMetaHumanSkeletalMeshEditTool::HasBodyModel() const
{
	return bHasBodyModel;
}

TSharedRef<UMetaHumanSkeletalMeshEditTool::FFaceState> UMetaHumanSkeletalMeshEditTool::CopyFaceState() const
{
	return MakeShared<FFaceState>(*FaceState);
}

TSharedRef<UMetaHumanSkeletalMeshEditTool::FBodyState> UMetaHumanSkeletalMeshEditTool::CopyBodyState() const
{
	return MakeShared<FBodyState>(*BodyState);
}

UMetaHumanSkeletalMeshEditTool::FStateSnapshot UMetaHumanSkeletalMeshEditTool::SnapshotStates() const
{
	return FStateSnapshot{ FaceState, BodyState };
}

const FMetaHumanSkelMeshToolFaceEvaluationSettings& UMetaHumanSkeletalMeshEditTool::GetFaceEvaluationSettings() const
{
	return FaceEvaluationSettings;
}

TArray<FVector3f> UMetaHumanSkeletalMeshEditTool::GetFaceGizmos() const
{
	return UE::MetaHuman::StateOps::EvaluateFaceGizmos(*FaceState);
}

void UMetaHumanSkeletalMeshEditTool::GetFaceGizmoPositionBounds(int32 InGizmoIndex, FVector3f& OutMinPosition, FVector3f& OutMaxPosition, float InBBoxReduction, bool bInExpandToCurrent) const
{
	FaceState->GetGizmoPositionBounds(InGizmoIndex, OutMinPosition, OutMaxPosition, InBBoxReduction, bInExpandToCurrent);
}

void UMetaHumanSkeletalMeshEditTool::GetFaceGizmoRotationBounds(int32 InGizmoIndex, FVector3f& OutMinRotation, FVector3f& OutMaxRotation, bool bInExpandToCurrent) const
{
	FaceState->GetGizmoRotationBounds(InGizmoIndex, OutMinRotation, OutMaxRotation, bInExpandToCurrent);
}

void UMetaHumanSkeletalMeshEditTool::GetFaceGizmoScaleBounds(int32 InGizmoIndex, float& OutMinScale, float& OutMaxScale, bool bInExpandToCurrent) const
{
	FaceState->GetGizmoScaleBounds(InGizmoIndex, OutMinScale, OutMaxScale, bInExpandToCurrent);
}

bool UMetaHumanSkeletalMeshEditTool::HasFaceLandmark(int32 InMeshVertexIndex) const
{
	return FaceState->HasLandmark(InMeshVertexIndex);
}

TArray<FVector3f> UMetaHumanSkeletalMeshEditTool::GetFaceLandmarks() const
{
	return UE::MetaHuman::StateOps::EvaluateFaceLandmarks(*FaceState);
}

TArray<FVector3f> UMetaHumanSkeletalMeshEditTool::GetBodyGizmos() const
{
	// The body queries below all read through the solver state, which a fixed body mesh does not have. They
	// return empty rather than asserting so body UI can be driven uniformly; test HasBodyModel() to know
	// whether to offer body editing at all.
	if (!bHasBodyModel)
	{
		return {};
	}

	return UE::MetaHuman::StateOps::GetBodyGizmos(*BodyState);
}

TArray<FMetaHumanCharacterBodyConstraint> UMetaHumanSkeletalMeshEditTool::GetBodyConstraints(bool bInScaleWithHeight) const
{
	if (!bHasBodyModel)
	{
		return {};
	}

	return UE::MetaHuman::StateOps::GetBodyConstraints(*BodyState, bInScaleWithHeight);
}

void UMetaHumanSkeletalMeshEditTool::GetFaceModelCoefficients(TArray<float>& OutCoefficients) const
{
	UE::MetaHuman::StateOps::GetFaceModelCoefficients(*FaceState, OutCoefficients);
}

float UMetaHumanSkeletalMeshEditTool::GetBodyGlobalDeltaScale() const
{
	if (!bHasBodyModel)
	{
		return 0.0f;
	}

	return UE::MetaHuman::StateOps::GetBodyGlobalDeltaScale(*BodyState);
}

int32 UMetaHumanSkeletalMeshEditTool::SelectFaceVertex(const FRay& InRay, FVector& OutHitLocation, FVector& OutHitNormal) const
{
	return UE::MetaHuman::StateOps::SelectFaceVertex(*FaceState, InRay, OutHitLocation, OutHitNormal);
}

int32 UMetaHumanSkeletalMeshEditTool::SelectBodyVertex(const FRay& InRay, FVector& OutHitLocation, FVector& OutHitNormal) const
{
	if (!bHasBodyModel)
	{
		OutHitLocation = FVector::ZeroVector;
		OutHitNormal = FVector::ZeroVector;
		return INDEX_NONE;
	}

	return UE::MetaHuman::StateOps::SelectBodyVertex(*BodyState, InRay, OutHitLocation, OutHitNormal);
}

TMap<FString, float> UMetaHumanSkeletalMeshEditTool::GetFaceAndBodyMeasurements(const FIdentityModels& InIdentityModels) const
{
	// Measurements are body-solver derived; a fixed body mesh has no measurable state.
	if (!bHasBodyModel)
	{
		return {};
	}

	return UE::MetaHuman::StateOps::GetFaceAndBodyMeasurements(InIdentityModels, *FaceState, *BodyState);
}

void UMetaHumanSkeletalMeshEditTool::WriteDebugAutoriggingData(const FString& InOutputPath) const
{
	FaceState->WriteDebugAutoriggingData(InOutputPath);
}

// ============================================================================
// Landmark helpers mutate the live face state and broadcast StateChanged only: landmarks do not affect
// geometry, so neither reproduces a mesh nor fires MeshUpdated (unlike the caller-supplied-state helpers
// below, which never broadcast at all).
// ============================================================================

TArray<FVector3f> UMetaHumanSkeletalMeshEditTool::AddFaceLandmark(int32 InMeshVertexIndex)
{
	// Returns the full set of evaluated landmark positions (including the one just added), for the caller to
	// redraw without a separate query.
	FaceState->AddLandmark(InMeshVertexIndex);
	bFaceDirtySinceCommit = true;

	OnFaceStateChanged.Broadcast();
	return UE::MetaHuman::StateOps::EvaluateFaceLandmarks(*FaceState);
}

TArray<FVector3f> UMetaHumanSkeletalMeshEditTool::RemoveFaceLandmark(int32 InLandmarkIndex)
{
	// Returns the remaining evaluated landmark positions after the removal.
	FaceState->RemoveLandmark(InLandmarkIndex);
	bFaceDirtySinceCommit = true;

	OnFaceStateChanged.Broadcast();
	return UE::MetaHuman::StateOps::EvaluateFaceLandmarks(*FaceState);
}

void UMetaHumanSkeletalMeshEditTool::SetEyelashesVariant(TSharedRef<FFaceState> InOutFaceState, int32 InVariantIndex) const
{
	UE::MetaHuman::StateOps::SetEyelashesVariant(*InOutFaceState, InVariantIndex);
}

void UMetaHumanSkeletalMeshEditTool::SetTeethVariant(TSharedRef<FFaceState> InOutFaceState, const FTeethVariantParams& InTeethParams) const
{
	UE::MetaHuman::StateOps::SetTeethVariant(*InOutFaceState, InTeethParams);
}

void UMetaHumanSkeletalMeshEditTool::SetHighFrequencyVariantFromTextureIndex(TSharedRef<FFaceState> InOutFaceState, int32 InFaceTextureIndex) const
{
	UE::MetaHuman::StateOps::SetHighFrequencyVariantFromTextureIndex(*InOutFaceState, InFaceTextureIndex);
}

// ============================================================================
// Reproduction helpers are the sole MeshUpdated broadcasters; public call sites own StateChanged ordering.
// ============================================================================

bool UMetaHumanSkeletalMeshEditTool::RebuildFaceForFixedBody()
{
	USkeletalMesh* FaceMesh = GetFaceMeshTarget();
	USkeletalMesh* BodyMesh = GetBodyMeshTarget();
	if (!FaceMesh || !BodyMesh || !NeckAdaptParams.IsSet() || !FixedBodyCombinedMesh)
	{
		UE_LOGF(LogMetaHumanTechEditTools, Warning, "RebuildFaceForFixedBody skipped: required targets or neck adaptation data are missing");
		return false;
	}

	const UE::MetaHuman::MeshOps::FNeckAdaptInputs Inputs = UE::MetaHuman::MeshOps::SnapshotNeckAdaptInputs(
		FixedBodyCombinedMesh, NeckAdaptParams->CombinedArchetypeDna.ToSharedRef());
	TSharedRef<FFaceState> NewFace = UE::MetaHuman::MeshOps::AdaptNeckState(*FaceState, Inputs);
	FaceState = NewFace;
	bFaceDirtySinceCommit = true;
	const FMetaHumanRigEvaluatedState FaceEval = NewFace->Evaluate();
	const bool bUpdateNeutral = bUpdateNeutralOnlyWithFaceDna ? CommittedEditState.bHasFaceDNA : true;
	UE::MetaHuman::MeshOps::ReproduceFaceAfterBody(
		FaceMesh, BodyMesh, GetFaceDnaMap(), *NewFace, FaceEval, ELodUpdateOption::All, bUpdateNeutral,
		PreviewMergedHeadAndBodyMesh, &PreviewMergedMeshMapping);
	FMetaHumanSkeletalMeshUtils::UpdateMeshDescriptionFromLODModelVerticesNormalsAndTangents(FaceMesh);
	USkelMeshDNAUtils::RebuildRenderData(FaceMesh);
	FMetaHumanSkeletalMeshUtils::UpdateMeshDescriptionFromLODModel(FaceMesh);
	return true;
}

void UMetaHumanSkeletalMeshEditTool::ReproduceFace(const FMetaHumanRigEvaluatedState& InFaceEval, ELodUpdateOption InLodUpdateOption)
{
	if (USkeletalMesh* FaceMesh = GetFaceMeshTarget())
	{
		UE::MetaHuman::MeshOps::ReproduceFaceMesh(FaceMesh, GetFaceDnaMap(), *FaceState, InFaceEval, InLodUpdateOption, PreviewMergedHeadAndBodyMesh, &PreviewMergedMeshMapping);
		OnFaceMeshUpdated.Broadcast(/*bNeedsUpdateComponent*/ false);   // MeshUpdated follows successful face reproduction.
	}
}

void UMetaHumanSkeletalMeshEditTool::ReproduceBody(const FMetaHumanRigEvaluatedState& InBodyEval, ELodUpdateOption InLodUpdateOption, bool bInUpdateDnaState)
{
	if (!bHasBodyModel)
	{
		// No body solver: the body mesh is a prebuilt asset that is never deformed from state.
		return;
	}

	if (USkeletalMesh* BodyMesh = GetBodyMeshTarget())
	{
		UE::MetaHuman::MeshOps::ReproduceBodyMesh(BodyMesh, GetBodyDnaMap(), *BodyState, InBodyEval, InLodUpdateOption, bInUpdateDnaState, PreviewMergedHeadAndBodyMesh, &PreviewMergedMeshMapping);
		// Body reproduction emits MeshUpdated only after the mesh operation succeeds; the face path follows the same contract.
		OnBodyMeshUpdated.Broadcast(/*bNeedsUpdateComponent*/ false);
	}
}

USkeletalMesh* UMetaHumanSkeletalMeshEditTool::ResolveNeckAdaptCombinedMesh() const
{
	USkeletalMesh* CombinedMesh = NeckAdaptParams->GetCombinedBodyMesh(BodyState->GetMetaHumanBodyType());
	if (!CombinedMesh)
	{
		// Reported rather than asserted: GetCombinedBodyMesh is a caller-supplied TFunction, so a missing catalog
		// entry is an authoring error, not an engine invariant - and a check() would be compiled out in
		// Test/Shipping, letting the null reach SnapshotNeckAdaptInputs.
		UE_LOGF(LogMetaHumanTechEditTools, Error,
			"Tool '%ls': NeckAdaptParams::GetCombinedBodyMesh returned null for the current body type; "
			"neck adaptation cannot run", *ToolName.ToString());
	}
	return CombinedMesh;
}

void UMetaHumanSkeletalMeshEditTool::UpdateFaceFromBody(ELodUpdateOption InLodUpdateOption, bool bInUpdateNeutral)
{
	TSharedRef<FFaceState> NewFace = FaceState;
	ELodUpdateOption FaceUpdateOption = InLodUpdateOption;
	if (NeckAdaptParams.IsSet())
	{
		USkeletalMesh* CombinedMesh = ResolveNeckAdaptCombinedMesh();
		if (!CombinedMesh)
		{
			// Bail before FaceState is replaced: leaving the face untouched is recoverable, whereas adapting it
			// against no body is not.
			return;
		}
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

	USkeletalMesh* FaceMesh = GetFaceMeshTarget();
	USkeletalMesh* BodyMesh = GetBodyMeshTarget();
	if (FaceMesh && BodyMesh)
	{
		const FMetaHumanRigEvaluatedState FaceEval = NewFace->Evaluate();
		UE::MetaHuman::MeshOps::ReproduceFaceAfterBody(FaceMesh, BodyMesh, GetFaceDnaMap(), *NewFace, FaceEval, FaceUpdateOption, bInUpdateNeutral, PreviewMergedHeadAndBodyMesh, &PreviewMergedMeshMapping);
		OnFaceMeshUpdated.Broadcast(/*bNeedsUpdateComponent*/ false);
	}
}

// ============================================================================
// Interactive edit
// ============================================================================

TArray<FVector3f> UMetaHumanSkeletalMeshEditTool::SetFaceGizmoPosition(TSharedRef<const FFaceState> InStartState, int32 InGizmoIndex, const FVector3f& InPosition, bool bInSymmetric, bool bInEnforceBounds)
{
	// StateOps computes the new state; this method owns reproduction and the final state broadcast.
	FaceState = UE::MetaHuman::StateOps::SetGizmoPositionCore(*InStartState, InGizmoIndex, InPosition, bInSymmetric, bInEnforceBounds);
	bFaceDirtySinceCommit = true;

	const FMetaHumanRigEvaluatedState FaceEval = FaceState->Evaluate();
	ReproduceFace(FaceEval, GetUpdateOptionForEditing());
	OnFaceStateChanged.Broadcast();

	return UE::MetaHuman::StateOps::EvaluateFaceGizmosFromVertices(*FaceState, FaceEval.Vertices);
}

TArray<FVector3f> UMetaHumanSkeletalMeshEditTool::SetFaceGizmoRotation(TSharedRef<const FFaceState> InStartState, int32 InGizmoIndex, const FVector3f& InRotation, bool bInSymmetric, bool bInEnforceBounds)
{
	FaceState = UE::MetaHuman::StateOps::SetGizmoRotationCore(*InStartState, InGizmoIndex, InRotation, bInSymmetric, bInEnforceBounds);
	bFaceDirtySinceCommit = true;

	const FMetaHumanRigEvaluatedState FaceEval = FaceState->Evaluate();
	ReproduceFace(FaceEval, GetUpdateOptionForEditing());
	OnFaceStateChanged.Broadcast();

	return UE::MetaHuman::StateOps::EvaluateFaceGizmosFromVertices(*FaceState, FaceEval.Vertices);
}

TArray<FVector3f> UMetaHumanSkeletalMeshEditTool::SetFaceGizmoScale(TSharedRef<const FFaceState> InStartState, int32 InGizmoIndex, float InScale, bool bInSymmetric, bool bInEnforceBounds)
{
	FaceState = UE::MetaHuman::StateOps::SetGizmoScaleCore(*InStartState, InGizmoIndex, InScale, bInSymmetric, bInEnforceBounds);
	bFaceDirtySinceCommit = true;

	const FMetaHumanRigEvaluatedState FaceEval = FaceState->Evaluate();
	ReproduceFace(FaceEval, GetUpdateOptionForEditing());
	OnFaceStateChanged.Broadcast();

	return UE::MetaHuman::StateOps::EvaluateFaceGizmosFromVertices(*FaceState, FaceEval.Vertices);
}

TArray<FVector3f> UMetaHumanSkeletalMeshEditTool::TranslateFaceLandmark(TSharedRef<const FFaceState> InStartState, int32 InLandmarkIndex, const FVector3f& InDelta, bool bInSymmetric)
{
	FaceState = UE::MetaHuman::StateOps::TranslateLandmarkCore(*InStartState, InLandmarkIndex, InDelta, bInSymmetric);
	bFaceDirtySinceCommit = true;

	const FMetaHumanRigEvaluatedState FaceEval = FaceState->Evaluate();
	ReproduceFace(FaceEval, GetUpdateOptionForEditing());
	OnFaceStateChanged.Broadcast();

	return UE::MetaHuman::StateOps::EvaluateFaceLandmarksFromVertices(*FaceState, FaceEval.Vertices);
}

void UMetaHumanSkeletalMeshEditTool::TranslateFaceLandmarks(const TArray<int32>& InLandmarkIndices, const TArray<FVector3f>& InDeltas)
{
	// The arrays are consumed in lockstep by index below; a mismatched pair would read InDeltas out of bounds.
	if (InLandmarkIndices.Num() != InDeltas.Num())
	{
		UE_LOGF(LogMetaHumanTechEditTools, Error,
			"TranslateFaceLandmarks: %d landmark indices but %d deltas; rejecting mismatched arrays",
			InLandmarkIndices.Num(), InDeltas.Num());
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

void UMetaHumanSkeletalMeshEditTool::SetFaceModelCoefficients(const TArray<float>& InCoefficients)
{
	// Update coefficients, reproduce once, then notify listeners of the state change.
	FaceState->SetFaceModelCoefficients(InCoefficients);
	bFaceDirtySinceCommit = true;

	const FMetaHumanRigEvaluatedState FaceEval = FaceState->Evaluate();
	ReproduceFace(FaceEval, GetUpdateOptionForEditing());
	OnFaceStateChanged.Broadcast();
}

TArray<FVector3f> UMetaHumanSkeletalMeshEditTool::BlendFaceRegion(int32 InRegionIndex, const TSharedPtr<const FFaceState>& InStartState, const TArray<TSharedPtr<const FFaceState>>& InPresetStates, TConstArrayView<float> InPresetWeights, EBlendOptions InBlendOptions, bool bInBlendSymmetrically)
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

TArray<FVector3f> UMetaHumanSkeletalMeshEditTool::BlendBodyRegion(int32 InRegionIndex, EBodyBlendOptions InBodyBlendOptions, const TSharedPtr<const FBodyState>& InStartState, const TArray<TSharedPtr<const FBodyState>>& InPresetStates, TConstArrayView<float> InPresetWeights)
{
	if (!ensureMsgf(bHasBodyModel, TEXT("BlendBodyRegion requires a body model; this character has a fixed body mesh")))
	{
		return {};
	}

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

void UMetaHumanSkeletalMeshEditTool::SetBodyConstraints(const TArray<FMetaHumanCharacterBodyConstraint>& InConstraints)
{
	if (!ensureMsgf(bHasBodyModel, TEXT("SetBodyConstraints requires a body model; this character has a fixed body mesh")))
	{
		return;
	}

	// Replace constraints and reproduce both body and dependent face before broadcasting.
	BodyState->EvaluateBodyConstraints(InConstraints);
	bBodyDirtySinceCommit = true;

	const FMetaHumanRigEvaluatedState BodyEval = BodyState->GetVerticesAndVertexNormals();
	ReproduceBody(BodyEval, ELodUpdateOption::All, /*bInUpdateDnaState*/ false);
	UpdateFaceFromBody(ELodUpdateOption::All, /*bInUpdateNeutral*/ false);
	OnBodyStateChanged.Broadcast();
	OnFaceStateChanged.Broadcast();
}

void UMetaHumanSkeletalMeshEditTool::SetBodyGlobalDeltaScale(float InGlobalDeltaScale)
{
	if (!ensureMsgf(bHasBodyModel, TEXT("SetBodyGlobalDeltaScale requires a body model; this character has a fixed body mesh")))
	{
		return;
	}

	// Change the body scale, reproduce both meshes, then broadcast body and face state changes.
	BodyState->SetGlobalDeltaScale(InGlobalDeltaScale);
	bBodyDirtySinceCommit = true;

	const FMetaHumanRigEvaluatedState BodyEval = BodyState->GetVerticesAndVertexNormals();
	ReproduceBody(BodyEval, ELodUpdateOption::All, /*bInUpdateDnaState*/ false);
	UpdateFaceFromBody(ELodUpdateOption::All, /*bInUpdateNeutral*/ false);
	OnBodyStateChanged.Broadcast();
	OnFaceStateChanged.Broadcast();
}

void UMetaHumanSkeletalMeshEditTool::ApplyFaceEvaluationSettings(const FMetaHumanSkelMeshToolFaceEvaluationSettings& InFaceEvaluationSettings)
{
	// Apply settings to state and stored evaluation parameters before the final state broadcast.
	UE::MetaHuman::StateOps::ApplyFaceEvaluationSettings(*FaceState, InFaceEvaluationSettings);
	bFaceDirtySinceCommit = true;

	const FMetaHumanRigEvaluatedState FaceEval = FaceState->Evaluate();
	ReproduceFace(FaceEval, GetUpdateOptionForEditing());

	FaceEvaluationSettings = InFaceEvaluationSettings;
	OnFaceStateChanged.Broadcast();   // Internal tool logic preserves the surrounding state or mesh-update invariant.
}

void UMetaHumanSkeletalMeshEditTool::ApplyEyelashesAndTeethProperties(int32 InEyelashesVariantIndex, const FTeethVariantParams& InTeethParams, bool bInApplyEyelashes, bool bInApplyTeeth, ELodUpdateOption InLodUpdateOption)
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

void UMetaHumanSkeletalMeshEditTool::ResetFaceNeckRegion()
{
	// Same recipe as the FitToFaceDna neck path: reset the region on a copy, install it through
	// ApplyFaceState, then re-fit the neck against the body (face-from-body with a neutral update).
	TSharedRef<FFaceState> NewState = CopyFaceState();
	NewState->ResetNeckRegion();
	ApplyFaceState(NewState);

	UpdateFaceFromBody(ELodUpdateOption::All, /*bInUpdateNeutral*/ true);
	OnFaceStateChanged.Broadcast();   // second face mutation of this composition (neck refit)
}

void UMetaHumanSkeletalMeshEditTool::ResetFace()
{
	// Reset face state, reproduce the mesh, then broadcast the state change.
	FaceState->Reset();
	bFaceDirtySinceCommit = true;

	const FMetaHumanRigEvaluatedState FaceEval = FaceState->Evaluate();
	ReproduceFace(FaceEval, GetUpdateOptionForEditing());
	OnFaceStateChanged.Broadcast();   // Internal tool logic preserves the surrounding state or mesh-update invariant.
}

void UMetaHumanSkeletalMeshEditTool::ResetParametricBody()
{
	if (!ensureMsgf(bHasBodyModel, TEXT("ResetParametricBody requires a body model; this character has a fixed body mesh")))
	{
		return;
	}

	// Reset body state, reproduce the body and dependent face, then broadcast both changes.
	BodyState->Reset();
	bBodyDirtySinceCommit = true;

	const FMetaHumanRigEvaluatedState BodyEval = BodyState->GetVerticesAndVertexNormals();
	ReproduceBody(BodyEval, ELodUpdateOption::All, /*bInUpdateDnaState*/ false);
	UpdateFaceFromBody(ELodUpdateOption::All, /*bInUpdateNeutral*/ false);
	OnBodyStateChanged.Broadcast();
	OnFaceStateChanged.Broadcast();
}

bool UMetaHumanSkeletalMeshEditTool::ParametricFitToCompatibilityBody()
{
	if (!ensureMsgf(bHasBodyModel, TEXT("ParametricFitToCompatibilityBody requires a body model; this character has a fixed body mesh")))
	{
		return false;
	}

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

void UMetaHumanSkeletalMeshEditTool::ApplyFaceState(TSharedRef<const FFaceState> InFaceState)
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
	if (USkeletalMesh* FaceMesh = GetFaceMeshTarget())
	{
		FMetaHumanSkeletalMeshUtils::UpdateMeshDescriptionFromLODModelVerticesNormalsAndTangents(FaceMesh);
	}

	OnFaceStateChanged.Broadcast();
}

void UMetaHumanSkeletalMeshEditTool::ApplyBodyState(const FBodyState& InBodyState, EBodyMeshUpdateMode InUpdateMode, bool bInEvaluateBodyPose, TArray<FTransform>& OutDebugBoneTransforms)
{
	if (!ensureMsgf(bHasBodyModel, TEXT("ApplyBodyState requires a body model; this character has a fixed body mesh")))
	{
		OutDebugBoneTransforms.Empty();
		return;
	}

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
		if (USkeletalMesh* FaceMesh = GetFaceMeshTarget())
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

void UMetaHumanSkeletalMeshEditTool::ApplyBodyStateIfMeshDriven(const FBodyState& InBodyState, EBodyMeshUpdateMode InUpdateMode)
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
// Commit functions below open transactions and call Modify(); consumers never open transactions themselves.
// SetFixedBodyMesh is the one transaction site outside this section: the catalog selection it writes into
// CommittedEditState must be undoable on its own, so it opens its own transaction rather than waiting for a
// commit. Any audit of what undo restores has to account for it as well as the commits below.
// ============================================================================

const UMetaHumanSkeletalMeshEditTool::FEditState& UMetaHumanSkeletalMeshEditTool::GetCommittedState() const
{
	return CommittedEditState;
}

void UMetaHumanSkeletalMeshEditTool::SetTransactionLabel(const FText& InLabel)
{
	TransactionSessionName = InLabel;
}

void UMetaHumanSkeletalMeshEditTool::CommitFaceState()
{
	if (bSuppressCommit || !bFaceDirtySinceCommit)
	{
		return;
	}

	FSharedBuffer FaceBuffer;
	FaceState->Serialize(FaceBuffer);

	const FText Label = TransactionSessionName.IsEmptyOrWhitespace() ? LOCTEXT("CommitFaceState", "Edit MetaHuman Face") : TransactionSessionName;
	FScopedTransaction Transaction(Label);
	Modify();

	CommittedEditState.FaceStateData = FaceBuffer;
	CommittedEditState.FaceEvaluationSettings = FaceEvaluationSettings;
	bFaceDirtySinceCommit = false;

	NotifyCommitted();
}

void UMetaHumanSkeletalMeshEditTool::CommitBodyState()
{
	// Without a solver the body state cannot serialize (FState::Serialize check()s it) and has nothing to persist.
	if (bSuppressCommit || !bBodyDirtySinceCommit || !bHasBodyModel)
	{
		return;
	}

	FSharedBuffer BodyBuffer;
	if (!BodyState->Serialize(BodyBuffer))
	{
		UE_LOGF(LogMetaHumanTechEditTools, Warning, "CommitBodyState: the body state failed to serialize; the committed state is unchanged.");
		return;
	}

	const FText Label = TransactionSessionName.IsEmptyOrWhitespace() ? LOCTEXT("CommitBodyState", "Edit MetaHuman Body") : TransactionSessionName;
	FScopedTransaction Transaction(Label);
	Modify();

	CommittedEditState.BodyStateData = BodyBuffer;
	bBodyDirtySinceCommit = false;

	NotifyCommitted();
}

void UMetaHumanSkeletalMeshEditTool::Commit()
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

	// A fixed body mesh has no serializable state, so its half of the commit is skipped and BodyStateData stays
	// empty - which is exactly what HydrateStates expects to find on the way back in.
	bool bDoBody = bBodyDirtySinceCommit && bHasBodyModel;
	FSharedBuffer BodyBuffer;
	if (bDoBody && !BodyState->Serialize(BodyBuffer))
	{
		UE_LOGF(LogMetaHumanTechEditTools, Warning, "Commit: the body state failed to serialize; only the face half will be committed.");
		bDoBody = false;
	}

	if (!bDoFace && !bDoBody)
	{
		return;
	}

	const FText Label = TransactionSessionName.IsEmptyOrWhitespace() ? LOCTEXT("CommitState", "Edit MetaHuman Skeletal Mesh") : TransactionSessionName;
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

	NotifyCommitted();
}

void UMetaHumanSkeletalMeshEditTool::BeginInteraction()
{
	// The snapshots are both the mutation cores' begin-drag baseline and the Cancel restore point.
	InteractionFaceSnapshot = MakeShared<FFaceState>(*FaceState);
	InteractionBodySnapshot = MakeShared<FBodyState>(*BodyState);
}

void UMetaHumanSkeletalMeshEditTool::EndInteraction()
{
	InteractionFaceSnapshot.Reset();
	InteractionBodySnapshot.Reset();

	// The per-half dirty flags scope the persisted halves to what the interaction actually touched.
	Commit();
}

void UMetaHumanSkeletalMeshEditTool::CancelInteraction()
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

	// Evaluating the body requires a solver (GetVerticesAndVertexNormals check()s it), so a fixed body mesh
	// restores the placeholder state and reproduces the face only.
	if (bHasBodyModel)
	{
		ReproduceBody(BodyState->GetVerticesAndVertexNormals(), ELodUpdateOption::All, /*bInUpdateDnaState*/ false);
	}
	ReproduceFace(FaceState->Evaluate(), ELodUpdateOption::All);
	OnBodyStateChanged.Broadcast();
	OnFaceStateChanged.Broadcast();
}

void UMetaHumanSkeletalMeshEditTool::RevertToCommitted()
{
	// Same recipe as the undo reconcile: hydrate committed -> live, reproduce, state-changed only.
	ReconcileAfterUndo();
}

void UMetaHumanSkeletalMeshEditTool::Shutdown()
{
	// Release the tool's reference to the host-owned target set and drop the identity models. The meshes
	// themselves survive - the host still owns the set - but this tool can no longer reach them, which is what
	// makes a post-teardown ReconcileAfterUndo a no-op rather than reproducing into released resources.
	TargetSet = nullptr;

	IdentityModels.Reset();
	NeckAdaptParams.Reset();
	InteractionFaceSnapshot.Reset();
	InteractionBodySnapshot.Reset();

	Super::Shutdown();
}

void UMetaHumanSkeletalMeshEditTool::ReconcileAfterUndo()
{
	if (!IdentityModels.IsValid())
	{
		return;
	}

	TSharedPtr<FFaceState> HydratedFace;
	TSharedPtr<FBodyState> HydratedBody;
	if (!UE::MetaHuman::StateOps::HydrateStates(CommittedEditState, *IdentityModels, HydratedFace, HydratedBody))
	{
		UE_LOGF(LogMetaHumanTechEditTools, Warning, "ReconcileAfterUndo: the committed state failed to hydrate; the live state is unchanged.");
		return;
	}

	FaceState = HydratedFace.ToSharedRef();
	BodyState = HydratedBody.ToSharedRef();
	FaceEvaluationSettings = CommittedEditState.FaceEvaluationSettings;

	if (CommittedEditState.bFixedBodyType && Config)
	{
		// Fixed-body selection is serialized as BodyMeshName, but the selected mesh target is runtime state, so a
		// transaction that moved the selection has to re-resolve the preview mesh. Gated on the name because
		// duplicating the catalog mesh is the expensive half and is pure waste when the selection did not move.
		bool bCanRebuildFixedBodyFace = true;
		if (ActiveFixedBodyMeshName != CommittedEditState.BodyMeshName)
		{
			const FMetaHumanIdentityBodyMesh* BodyDefinition = Config->FindBodyMesh(CommittedEditState.BodyMeshName);
			USkeletalMesh* CatalogBodyMesh = BodyDefinition ? BodyDefinition->Mesh.LoadSynchronous() : nullptr;
			USkeletalMesh* RestoredCombinedMesh = BodyDefinition ? BodyDefinition->CombinedMesh.LoadSynchronous() : nullptr;
			USkeletalMesh* RestoredBodyMesh = CatalogBodyMesh && OuterForGeneratedAssets
				? UE::MetaHuman::DuplicatePrebuiltBodyMesh(CatalogBodyMesh, OuterForGeneratedAssets)
				: nullptr;
			if (BodyDefinition && RestoredBodyMesh && RestoredCombinedMesh)
			{
				const TSharedPtr<FDNAToSkelMeshMap> RestoredBodyDnaMap =
					MakeShareable(USkelMeshDNAUtils::CreateMapForUpdatingNeutralMesh(RestoredBodyMesh));
				if (!RestoredBodyDnaMap.IsValid())
				{
					bCanRebuildFixedBodyFace = false;
					UE_LOGF(LogMetaHumanTechEditTools, Error,
						"ReconcileAfterUndo: could not create a DNA map for restored body '%ls'.",
						*CommittedEditState.BodyMeshName.ToString());
				}
				else
				{
					AttachBodyMeshTarget(RestoredBodyMesh, RestoredBodyDnaMap);
					FixedBodyCombinedMesh = RestoredCombinedMesh;
				ActiveFixedBodyMeshName = CommittedEditState.BodyMeshName;
					OnMeshTargetsChanged.Broadcast();
				}
			}
			else
			{
				// The restore failed, so the previously attached body is still the only one this tool can render.
				// Self-heal the committed name to what is actually attached, as Initialize() does for a stale
				// authored selection: leaving the unreachable name in place would make GetSelectedBodyMesh() and
				// the selection UI report a body that is not loaded, adapt the face against the wrong combined
				// mesh, and retry the same failing load on every later undo.
				UE_LOGF(LogMetaHumanTechEditTools, Warning,
					"ReconcileAfterUndo: failed to restore fixed body mesh '%ls'; keeping '%ls' attached.",
					*CommittedEditState.BodyMeshName.ToString(), *ActiveFixedBodyMeshName.ToString());

				// No OnMeshTargetsChanged here: nothing was replaced, and that delegate means "the targets are new"
				// - subscribers respond by recreating material instances and reattaching preview meshes. The heal
				// also puts the selection back to the body the UI is already showing, so there is nothing to refresh.
				CommittedEditState.BodyMeshName = ActiveFixedBodyMeshName;

				const FMetaHumanIdentityBodyMesh* ActiveBodyDefinition = Config->FindBodyMesh(ActiveFixedBodyMeshName);
				FixedBodyCombinedMesh = ActiveBodyDefinition ? ActiveBodyDefinition->CombinedMesh.LoadSynchronous() : nullptr;
				if (!FixedBodyCombinedMesh)
				{
					bCanRebuildFixedBodyFace = false;
					UE_LOGF(LogMetaHumanTechEditTools, Error,
						"ReconcileAfterUndo: could not resolve combined mesh for the attached fixed body '%ls'; skipping face re-adaptation.",
						*ActiveFixedBodyMeshName.ToString());
				}
			}
		}

		// The re-adapt is NOT gated on the name. A face buffer records no trace of which body it was adapted to,
		// and SetFixedBodyMesh does not serialize one, so undoing a later face commit can restore a buffer that was
		// captured under a previous body while the name still matches the attached one. Re-adapting every time is
		// what Setup() already does on load, which is why a reload self-heals a mismatch that undo otherwise keeps.
		if (bCanRebuildFixedBodyFace)
		{
			RebuildFaceForFixedBody();
		}
	}
	bFaceDirtySinceCommit = false;
	bBodyDirtySinceCommit = false;
	InteractionFaceSnapshot.Reset();
	InteractionBodySnapshot.Reset();

	// As in CancelInteraction: the body half is solver-backed only.
	if (bHasBodyModel)
	{
		ReproduceBody(BodyState->GetVerticesAndVertexNormals(), ELodUpdateOption::All, /*bInUpdateDnaState*/ false);
	}
	ReproduceFace(FaceState->Evaluate(), ELodUpdateOption::All);
	OnBodyStateChanged.Broadcast();
	OnFaceStateChanged.Broadcast();
}

// ============================================================================
// Import, fit, and conform operations.
// ============================================================================

UMetaHumanSkeletalMeshEditTool::EImportErrorCode UMetaHumanSkeletalMeshEditTool::ImportFromTemplateMeshes(const FIdentityModels& InIdentityModels, const FConformTemplateMeshes& InTemplateMeshes, const FImportFromTemplateParams& InImportParams)
{
	// Validate the template before requesting conforming data; failures leave live face state unchanged.
	if (!IsValid(InTemplateMeshes.TemplateMesh))
	{
		UE_LOGF(LogMetaHumanTechEditTools, Error, "ImportFromTemplateMeshes called with an invalid template mesh");
		return EImportErrorCode::InvalidHeadMesh;
	}

	TMap<EHeadFitToTargetMeshes, TArray<FVector3f>> ConformalVertices;
	const EImportErrorCode ErrorCode = GetDataForConforming(InIdentityModels, InTemplateMeshes, InImportParams, ConformalVertices);
	if (ErrorCode != EImportErrorCode::Success)
	{
		UE_LOGF(LogMetaHumanTechEditTools, Error, "Selected asset must be a SkelMesh or Static Mesh consistent with MetaHuman topology to be imported");
		return ErrorCode;
	}

	const FFitToTargetOptions FitToTargetOptions{ InImportParams.AlignmentOptions, /*bDisableHighFrequencyDelta*/ true };
	return ImportFromTargetVertices(InIdentityModels, ConformalVertices, FitToTargetOptions);
}

UMetaHumanSkeletalMeshEditTool::EImportErrorCode UMetaHumanSkeletalMeshEditTool::ImportFromTargetVertices(const FIdentityModels& InIdentityModels, const TMap<EHeadFitToTargetMeshes, TArray<FVector3f>>& InTargetVertices, const FFitToTargetOptions& InFitToTargetOptions)
{
	// Require a head entry before fitting target vertices into a candidate face state.
	if (!InTargetVertices.Contains(EHeadFitToTargetMeshes::Head))
	{
		UE_LOGF(LogMetaHumanTechEditTools, Error, "The target vertices must contain a head mesh entry");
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

bool UMetaHumanSkeletalMeshEditTool::FitToFaceDna(TSharedRef<IDNAReader> InFaceDna, const FFitToTargetOptions& InFitToTargetOptions)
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

bool UMetaHumanSkeletalMeshEditTool::ConformBody(const TArray<FVector3f>& InVertices, const TArray<FVector3f>& InJointRotations, bool bInRepose, bool bInEstimateJointsFromMesh, TSharedPtr<FBodyState>& OutBodyStateToCommit)
{
	// This drives the solver directly on a state that is a check()-on-evaluate placeholder when there is none.
	if (!ensureMsgf(bHasBodyModel, TEXT("ConformBody requires a body model; this character has a fixed body mesh")))
	{
		return false;
	}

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

bool UMetaHumanSkeletalMeshEditTool::SetBodyJoints(const TArray<FVector3f>& InTranslations, const TArray<FVector3f>& InRotations, bool bInImportHelperJoints, TSharedPtr<FBodyState>& OutBodyStateToCommit)
{
	if (!ensureMsgf(bHasBodyModel, TEXT("SetBodyJoints requires a body model; this character has a fixed body mesh")))
	{
		return false;
	}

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

bool UMetaHumanSkeletalMeshEditTool::SetBodyMesh(const TArray<FVector3f>& InVertices, bool bInRepositionHelperJoints, TSharedPtr<FBodyState>& OutBodyStateToCommit)
{
	if (!ensureMsgf(bHasBodyModel, TEXT("SetBodyMesh requires a body model; this character has a fixed body mesh")))
	{
		return false;
	}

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

bool UMetaHumanSkeletalMeshEditTool::ParametricFitToDnaBody(const FEditState& InEditState, const FIdentityModels& InIdentityModels, TSharedPtr<FBodyState>& OutBodyStateToCommit)
{
	if (!ensureMsgf(bHasBodyModel, TEXT("ParametricFitToDnaBody requires a body model; this character has a fixed body mesh")))
	{
		return false;
	}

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

bool UMetaHumanSkeletalMeshEditTool::FitToBodyDna(TSharedRef<IDNAReader> InBodyDna, EMetaHumanCharacterBodyFitOptions InBodyFitOptions)
{
	if (!ensureMsgf(bHasBodyModel, TEXT("FitToBodyDna requires a body model; this character has a fixed body mesh")))
	{
		return false;
	}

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

bool UMetaHumanSkeletalMeshEditTool::SetToTargetPosedState(const FSharedBuffer& InPosedBodyStateBuffer)
{
	if (!ensureMsgf(bHasBodyModel, TEXT("SetToTargetPosedState requires a body model; this character has a fixed body mesh")))
	{
		return false;
	}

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

UMetaHumanSkeletalMeshEditTool::EImportErrorCode UMetaHumanSkeletalMeshEditTool::GetDataForConforming(const FIdentityModels& InIdentityModels, const FConformTemplateMeshes& InTemplateMeshes, const FImportFromTemplateParams& InImportParams, TMap<EHeadFitToTargetMeshes, TArray<FVector3f>>& OutVertices)
{
	return UE::MetaHuman::MeshOps::GetDataForConforming(InIdentityModels, InTemplateMeshes, InImportParams, OutVertices);
}

UMetaHumanSkeletalMeshEditTool::EImportErrorCode UMetaHumanSkeletalMeshEditTool::GetMeshForBodyConforming(const FIdentityModels& InIdentityModels, TSharedRef<IDNAReader> InBodyDna, TSharedPtr<IDNAReader> InHeadDna, TArray<FVector3f>& OutVertices)
{
	return UE::MetaHuman::StateOps::GetMeshForBodyConformingFromDna(InIdentityModels, InBodyDna, InHeadDna, OutVertices);
}

UMetaHumanSkeletalMeshEditTool::EImportErrorCode UMetaHumanSkeletalMeshEditTool::GetMeshForBodyConforming(const FIdentityModels& InIdentityModels, UObject* InBodyTemplateMesh, UObject* InHeadTemplateMesh, bool bInMatchVerticesByUVs, TArray<FVector3f>& OutVertices)
{
	return UE::MetaHuman::MeshOps::GetMeshForBodyConformingFromMeshes(InIdentityModels, InBodyTemplateMesh, InHeadTemplateMesh, bInMatchVerticesByUVs, OutVertices);
}

UMetaHumanSkeletalMeshEditTool::EImportErrorCode UMetaHumanSkeletalMeshEditTool::GetMeshForBodyConforming(const FIdentityModels& InIdentityModels, UObject* InBodyTemplateMesh, UObject* InHeadTemplateMesh, bool bInMatchVerticesByUVs, TArray<FVector>& OutVertices)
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

UMetaHumanSkeletalMeshEditTool::EImportErrorCode UMetaHumanSkeletalMeshEditTool::GetJointsForBodyConforming(const FIdentityModels& InIdentityModels, TSharedRef<IDNAReader> InBodyDna, TArray<FVector3f>& OutJointWorldTranslations, TArray<FVector3f>& OutJointRotations)
{
	return UE::MetaHuman::StateOps::GetJointsForBodyConformingFromDna(InIdentityModels, InBodyDna, OutJointWorldTranslations, OutJointRotations);
}

UMetaHumanSkeletalMeshEditTool::EImportErrorCode UMetaHumanSkeletalMeshEditTool::GetJointsForBodyConforming(const FIdentityModels& InIdentityModels, USkeletalMesh* InSkelMesh, TArray<FVector3f>& OutJointWorldTranslations, TArray<FVector3f>& OutJointRotations)
{
	return UE::MetaHuman::MeshOps::GetJointsForBodyConformingFromMesh(InIdentityModels, InSkelMesh, OutJointWorldTranslations, OutJointRotations);
}

UMetaHumanSkeletalMeshEditTool::EImportErrorCode UMetaHumanSkeletalMeshEditTool::GetJointsForBodyConforming(const FIdentityModels& InIdentityModels, USkeletalMesh* InSkelMesh, TArray<FVector>& OutJointWorldTranslations, TArray<FVector>& OutJointRotations)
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

TSharedPtr<IDNAReader> UMetaHumanSkeletalMeshEditTool::ApplyFaceDna(const FEditState& InEditState, const FIdentityModels& InIdentityModels, TSharedRef<IDNAReader> InFaceDna, ELodUpdateOption InLodUpdateOption, bool bInResettingToArchetypeDNA, bool& bOutFaceMeshWasUpdated, USkeletalMesh*& OutFaceMesh)
{
	// Reset outputs before validating the target and merging reader data.
	bOutFaceMeshWasUpdated = false;

	USkeletalMesh* FaceMesh = GetFaceMeshTarget();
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
	USkeletalMesh* BodyMesh = GetBodyMeshTarget();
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
				UE_LOGF(LogMetaHumanTechEditTools, Warning, "DNA vertices mismatch with the State");
			}
		}

		UE::MetaHuman::MeshOps::ApplyDnaToFaceMeshJointsOnly(FaceMesh, GetFaceDnaMap(), MergedFaceDna.ToSharedRef());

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
			AttachFaceMeshTarget(
				CreatedFaceMesh,
				MakeShareable(USkelMeshDNAUtils::CreateMapForUpdatingNeutralMesh(CreatedFaceMesh)));
			OnFaceMeshUpdated.Broadcast(/*bNeedsUpdateComponent*/ true);   // The replacement mesh requires component refresh.
			bOutFaceMeshWasUpdated = true;
		}
	}

	return MergedFaceDna;
}

TSharedPtr<IDNAReader> UMetaHumanSkeletalMeshEditTool::AlignFaceDnaWithBody(const FIdentityModels& InIdentityModels, TSharedPtr<IDNAReader> InFaceDna, TSharedPtr<IDNAReader> InBodyDna, TSharedPtr<IDNAReader> InFaceMeshReferenceDna, bool bInUpdateDescendantFaceJoints) const
{
	return UE::MetaHuman::StateOps::AlignFaceDnaWithBody(InIdentityModels, InFaceMeshReferenceDna, *BodyState, *FaceState, InFaceDna, InBodyDna, bInUpdateDescendantFaceJoints);
}

TSharedPtr<IDNAReader> UMetaHumanSkeletalMeshEditTool::GetFaceDNAFromState(TSharedPtr<IDNAReader> InBaseDna) const
{
	return UE::MetaHuman::StateOps::FaceStateToDna(*FaceState, InBaseDna);
}

TSharedPtr<IDNAReader> UMetaHumanSkeletalMeshEditTool::GetBodyDnaFromCurrentState(TSharedPtr<IDNAReader> InBaseDna) const
{
	if (!ensureMsgf(bHasBodyModel, TEXT("GetBodyDnaFromCurrentState requires a body model; this character has a fixed body mesh")))
	{
		return nullptr;
	}

	return UE::MetaHuman::StateOps::BodyStateToDna(*BodyState, InBaseDna);
}

bool UMetaHumanSkeletalMeshEditTool::UpdateBodyMeshFromDnaInPlace(TSharedRef<IDNAReader> InBodyDNAReader)
{
	USkeletalMesh* BodyMesh = GetBodyMeshTarget();
	const TSharedPtr<FDNAToSkelMeshMap> BodyDnaMap = GetBodyDnaMap();
	if (!BodyMesh || !BodyDnaMap.IsValid())
	{
		UE_LOGF(LogMetaHumanTechEditTools, Warning, "Cannot update body mesh from DNA: no solver body map is attached.");
		return false;
	}
	return UE::MetaHuman::MeshOps::UpdateBodyMeshFromDnaInPlace(BodyMesh, BodyDnaMap, InBodyDNAReader);
}

// ============================================================================
// Reconfiguration / outputs
// ============================================================================

void UMetaHumanSkeletalMeshEditTool::SetMetaHumanBodyType(EMetaHumanBodyType InBodyType, EBodyMeshUpdateMode InUpdateMode)
{
	if (!ensureMsgf(bHasBodyModel, TEXT("SetMetaHumanBodyType requires a body model; use SetMetaHumanBodyTypeWithPrebuiltMesh for a fixed body mesh")))
	{
		return;
	}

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

void UMetaHumanSkeletalMeshEditTool::SetMetaHumanBodyTypeWithPrebuiltMesh(EMetaHumanBodyType InBodyType, TNotNull<USkeletalMesh*> InPrebuiltBodyMesh, TNotNull<UObject*> InMeshOuter, USkeletalMesh*& OutBodyMesh)
{
	// Install the duplicated prebuilt body target, then reproduce the dependent face and broadcast body before face.
	//
	// The body-type mutation is solver-backed: FState::SetMetaHumanBodyType looks the type up in the state's
	// legacy-index map, which only CreateState() populates. A fixed body mesh has no solver, so the mesh swap and
	// dependent face update below are the whole operation - there is no body state to retype or persist.
	if (bHasBodyModel)
	{
		BodyState->SetMetaHumanBodyType(InBodyType);
		bBodyDirtySinceCommit = true;
	}

	OutBodyMesh = UE::MetaHuman::DuplicatePrebuiltBodyMesh(InPrebuiltBodyMesh, InMeshOuter);
	const TSharedPtr<FDNAToSkelMeshMap> BodyDnaMap =
		MakeShareable(USkelMeshDNAUtils::CreateMapForUpdatingNeutralMesh(OutBodyMesh));
	AttachBodyMeshTarget(OutBodyMesh, BodyDnaMap);   // Re-attach the duplicated prebuilt body.

	UpdateFaceFromBody(ELodUpdateOption::All, /*bInUpdateNeutral*/ false);
	OnBodyStateChanged.Broadcast();
	OnFaceStateChanged.Broadcast();   // Internal tool logic preserves the surrounding state or mesh-update invariant.
}

bool UMetaHumanSkeletalMeshEditTool::UpdateMeshesFromConformIteration(const FMetaHumanRigEvaluatedState& InBodyVerticesAndNormals, const FMetaHumanRigEvaluatedState& InFaceVerticesAndNormals, const TArray<FVector3f>& InJointTranslations, const TArray<FRotator3f>& InJointRotations, TArray<FTransform>& OutDebugBoneTransforms)
{
	USkeletalMesh* FaceMesh = GetFaceMeshTarget();
	USkeletalMesh* BodyMesh = GetBodyMeshTarget();
	if (!FaceMesh || !BodyMesh)
	{
		OutDebugBoneTransforms.Reset();
		return false;
	}
	return UE::MetaHuman::MeshOps::UpdateMeshesFromConformIteration(
		FaceMesh, BodyMesh, GetFaceDnaMap(), GetBodyDnaMap(),
		*FaceState, *BodyState,
		InBodyVerticesAndNormals, InFaceVerticesAndNormals, InJointTranslations, InJointRotations, OutDebugBoneTransforms);
}

void UMetaHumanSkeletalMeshEditTool::GetDebugBoneTransforms(TArray<FTransform>& OutDebugBoneTransforms) const
{
	USkeletalMesh* BodyMesh = GetBodyMeshTarget();
	const TSharedPtr<FDNAToSkelMeshMap> BodyDnaMap = GetBodyDnaMap();
	if (!BodyMesh || !bHasBodyModel || !BodyDnaMap.IsValid())
	{
		OutDebugBoneTransforms.Reset();
		return;
	}
	UE::MetaHuman::MeshOps::GetDebugBoneTransforms(BodyMesh, BodyDnaMap, *BodyState, OutDebugBoneTransforms);
}

USkeletalMesh* UMetaHumanSkeletalMeshEditTool::CreateCombinedFaceAndBodyMesh(const FString& InAssetPath) const
{
	USkeletalMesh* FaceMesh = GetFaceMeshTarget();
	USkeletalMesh* BodyMesh = GetBodyMeshTarget();
	if (!FaceMesh || !BodyMesh)
	{
		return nullptr;
	}
	return UE::MetaHuman::MeshOps::CreateCombinedFaceAndBodyMesh(FaceMesh, BodyMesh, InAssetPath);
}

void UMetaHumanSkeletalMeshEditTool::UpdatePhysicsAssetFromBodyState(TNotNull<UPhysicsAsset*> InOutPhysicsAsset) const
{
	// A fixed body mesh ships its own physics asset; there is no solved body state to derive one from.
	if (!bHasBodyModel)
	{
		return;
	}

	UE::MetaHuman::MeshOps::UpdatePhysicsAssetFromBodyState(InOutPhysicsAsset, *BodyState);
}

void UMetaHumanSkeletalMeshEditTool::EnableSkeletalPostProcessing(USkeletalMesh* InFaceMesh, USkeletalMesh* InBodyMesh, const FSoftObjectPath& InFaceABP, const FSoftObjectPath& InBodyABP)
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

void UMetaHumanSkeletalMeshEditTool::DisableSkeletalPostProcessing(USkeletalMesh* InFaceMesh, USkeletalMesh* InBodyMesh)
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

ELodUpdateOption UMetaHumanSkeletalMeshEditTool::GetUpdateOptionForEditing()
{
	return UE::MetaHuman::CVarMetaHumanTechToolsUpdateAllLODsOnFaceEdit.GetValueOnGameThread() ? ELodUpdateOption::All : ELodUpdateOption::LOD0Only;
}

#undef LOCTEXT_NAMESPACE
