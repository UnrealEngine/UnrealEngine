// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkeletalMeshTool/SkeletalMeshToolInternal.h"

#include "MetaHumanTechEditToolsLog.h"
#include "MetaHumanSkeletalMeshUtils.h"
#include "MetaHumanCoreTechMeshUtils.h"

#include "DNAReader.h"

namespace UE::MetaHuman::StateOps
{
	// Maps a texture high-frequency index to a state high-frequency index.
	static int32 MapTextureHFToStateHFIndex(const FFaceState& InFaceState, int32 InTextureHFIndex)
	{
		if (InTextureHFIndex >= InFaceState.GetNumHighFrequencyVariants())
		{
			UE_LOGF(LogMetaHumanTechEditTools, Warning, "Number of character Identity variants %i less than input texture index %i, max variant will be used", InFaceState.GetNumHighFrequencyVariants(), InTextureHFIndex);
			return InFaceState.GetNumHighFrequencyVariants() - 1;
		}
		return InTextureHFIndex;
	}

	// ------------------------------------------------------------------------
	// Hydration
	// ------------------------------------------------------------------------
	bool MigrateLegacyV1States(const FIdentityModels& InIdentityModels, FFaceState& InOutFaceState, FBodyState& InOutBodyState)
	{
		// Converts version-one states in place: the face is re-derived from the body slice, converted head vertices are
		// written back into the body mesh, and the face is refitted to the parts derived from that mesh. Both states
		// are mutated. Failure can occur at different points with partial mutation; callers discard both states.
		FMetaHumanCharacterIdentity::FSettings MHCISettings = InOutFaceState.GetSettings();
		MHCISettings.SetCompatibilityEvaluation(true);
		InOutFaceState.SetSettings(MHCISettings);
		InOutFaceState.SetBodyJointsAndBodyFaceVertices(InOutBodyState.CopyBindPose(), InOutBodyState.GetVerticesAndVertexNormals().Vertices);

		const TArray<int32> NumVerticesPerLOD = InOutBodyState.GetNumVerticesPerLOD();
		if (NumVerticesPerLOD.IsEmpty())
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Body state reports no LODs; cannot migrate a legacy face state");
			return false;
		}

		FMetaHumanRigEvaluatedState BodyVertices = InOutBodyState.GetVerticesAndVertexNormals();
		BodyVertices.Vertices.SetNum(NumVerticesPerLOD[0]);
		FMetaHumanRigEvaluatedState FaceVertices = InOutFaceState.Evaluate();

		const TMap<EHeadFitToTargetMeshes, int32> PartMeshMapping =
		{
			{ EHeadFitToTargetMeshes::Head, 0 },
			{ EHeadFitToTargetMeshes::LeftEye, 3 },
			{ EHeadFitToTargetMeshes::RightEye, 4 },
			{ EHeadFitToTargetMeshes::Teeth, 1 }
		};
		TMap<int32, TArray<FVector3f>> FacePartsVertices;
		for (const TPair<EHeadFitToTargetMeshes, int32>& MeshMapping : PartMeshMapping)
		{
			const EHeadFitToTargetMeshes MeshType = MeshMapping.Key;
			const int32 DNAMeshIndex = MeshMapping.Value;
			const int32 NumVertices = InIdentityModels.Face->GetNumLOD0MeshVertices(MeshType);
			if (NumVertices <= 0)
			{
				UE_LOGF(LogMetaHumanTechEditTools, Error, "Face model reports %i vertices for part %i; cannot migrate a legacy face state", NumVertices, (int32)MeshType);
				return false;
			}
			TArray<FVector3f>& PartVerts = FacePartsVertices.FindOrAdd(DNAMeshIndex);
			PartVerts.SetNumUninitialized(NumVertices);
			for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
			{
				PartVerts[VertexIndex] = InOutFaceState.GetVertex(FaceVertices.Vertices, DNAMeshIndex, VertexIndex);
			}
		}

		// The head part replaces the leading body vertices; the remaining body vertices keep their own
		// positions with Y/Z swapped into UE space.
		for (int32 VertexIndex = 0; VertexIndex < BodyVertices.Vertices.Num(); VertexIndex++)
		{
			FVector3f BodyVertex;
			if (VertexIndex < FacePartsVertices[0].Num())
			{
				FVector3f FaceVertex = FacePartsVertices[0][VertexIndex];
				BodyVertex = FaceVertex;
			}
			else
			{
				BodyVertex = BodyVertices.Vertices[VertexIndex];
				BodyVertex.Z = BodyVertices.Vertices[VertexIndex].Y;
				BodyVertex.Y = BodyVertices.Vertices[VertexIndex].Z;
			}
			BodyVertices.Vertices[VertexIndex] = BodyVertex;
		}

		TArray<FFloatTriplet> BodySkinning;
		InOutBodyState.GetCombinedModelVertexInfluenceWeightsLOD0(BodySkinning);
		if (!InOutBodyState.SetMesh(BodyVertices.Vertices, /*bRepositionHelperJoints*/ false))
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to write the migrated mesh into the body state");
			return false;
		}
		InOutBodyState.SetCombinedModelVertexInfluenceWeightsLOD0(BodySkinning);

		MHCISettings.SetCompatibilityEvaluation(false);
		InOutFaceState.SetSettings(MHCISettings);
		InOutFaceState.SetBodyJointsAndBodyFaceVertices(InOutBodyState.CopyBindPose(), InOutBodyState.GetVerticesAndVertexNormals().Vertices);

		FFitToTargetOptions Options;
		Options.AlignmentOptions = EAlignmentOptions::None;
		if (!InOutFaceState.FitToTarget(FacePartsVertices, Options))
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to fit the migrated face state to the body-derived parts");
			return false;
		}

		return true;
	}

	bool HydrateStates(const FEditState& InState, const FIdentityModels& InIdentityModels, TSharedPtr<FFaceState>& OutFaceState, TSharedPtr<FBodyState>& OutBodyState)
	{
		const FIdentityModels& IdentityModels = InIdentityModels;

		// Transactional out-params: hydration works on local states and publishes them only after every
		// step has succeeded, so a false return leaves the caller's states exactly as they were.

		// The face solver is required in every mode, so an invalid one is a caller error rather than a supported
		// configuration. It is checked (not assumed) because FIdentityModels arrives by reference from any caller,
		// not only from UMetaHumanSkeletalMeshEditToolConfig - which does guarantee a valid Face on a published result.
		if (!IdentityModels.Face.IsValid())
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Cannot hydrate states: the identity models carry no face solver");
			return false;
		}

		// A fixed body-mesh character has no body solver (see UMetaHumanSkeletalMeshEditToolConfig: it builds one only
		// in parametric mode). BodyState is a non-nullable TSharedRef everywhere the tool holds it, so BodyState
		// gets a plain solver-less state rather than null; every solver-backed step below is skipped for it.
		const bool bHasBodySolver = IdentityModels.Body.IsValid();

		TSharedPtr<FFaceState> FaceState = IdentityModels.Face->CreateState();
		TSharedPtr<FBodyState> BodyState = bHasBodySolver ? IdentityModels.Body->CreateState() : MakeShared<FBodyState>();

		if (!FaceState.IsValid())
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Identity model failed to create face state");
			return false;
		}

		if (bHasBodySolver && !BodyState.IsValid())
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Identity model failed to create body state");
			return false;
		}

		FMetaHumanCharacterIdentity::FSettings FaceStateSettings = FaceState->GetSettings();
		FaceStateSettings.SetGlobalVertexDeltaScale(InState.FaceEvaluationSettings.GlobalDelta);
		FaceStateSettings.SetGlobalHighFrequencyScale(InState.FaceEvaluationSettings.HighFrequencyDelta);
		FaceState->SetSettings(FaceStateSettings);

		// An EMPTY payload means this character has never committed a state (it was just registered), not that the
		// state is corrupt. FState::Deserialize rejects an empty buffer outright, so hydrating one would report
		// failure for what is really the first-run case; keep the freshly created archetype state instead. A
		// NON-empty buffer that fails to deserialize is still a genuine error and still fails here.
		const bool bHasCommittedFaceState = InState.FaceStateData.GetSize() > 0;
		if (bHasCommittedFaceState && !FaceState->Deserialize(InState.FaceStateData))
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to deserialize face state data");
			return false;
		}

		FaceState->SetHighFrequencyVariant(InState.FaceTextureIndex);
		FaceState->SetFaceScale(InState.FaceEvaluationSettings.HeadScale);

		// Body hydration is solver-backed: FState::Deserialize check()s its solver state, so it must not run
		// without one. Commit skips writing BodyStateData in the same case, keeping the two halves symmetric.
		if (bHasBodySolver)
		{
			// Same first-run rule as the face above: an empty payload keeps the archetype state.
			if (InState.BodyStateData.GetSize() > 0 && !BodyState->Deserialize(InState.BodyStateData))
			{
				UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to deserialize body state data");
				return false;
			}

			// Applied to the archetype state too, so a first-run character resolves its body type the same way a
			// restored one does.
			if (InState.BlendableBodyFallback.IsSet() &&
				BodyState->GetMetaHumanBodyType() == EMetaHumanBodyType::BlendableBody)
			{
				BodyState->SetMetaHumanBodyType(InState.BlendableBodyFallback.GetValue());
			}
		}

		// A version-one face state is converted before hydration succeeds; a failed conversion mutates only the
		// unpublished local states. Only a restored state can be legacy - a freshly created archetype is
		// always current - so this cannot trigger on the first-run path above.
		if (FaceState->GetInternalSerializationVersion() == 1)
		{
			// Migration derives the face from the body slice, so it reads the body's bind pose and vertices - both
			// solver-backed. A legacy face state alongside a fixed (solver-less) body cannot be migrated.
			if (!bHasBodySolver)
			{
				UE_LOGF(LogMetaHumanTechEditTools, Error,
					"Cannot migrate a legacy version-1 face state without a body model; the character's face state "
					"predates the current format but its body is a fixed mesh with no solver to migrate against");
				return false;
			}

			if (!MigrateLegacyV1States(IdentityModels, *FaceState, *BodyState))
			{
				UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to migrate legacy version-1 identity states");
				return false;
			}
		}

		// Publish only after full success.
		OutFaceState = MoveTemp(FaceState);
		OutBodyState = MoveTemp(BodyState);
		return true;
	}

	// ------------------------------------------------------------------------
	// DNA
	// ------------------------------------------------------------------------
	TSharedPtr<IDNAReader> BuildMergedFaceDna(const FIdentityModels& InIdentityModels, const FBodyState& InBodyState, const FFaceState& InFaceState, TSharedPtr<IDNAReader> InBodyDna, TSharedPtr<IDNAReader> InFaceDna, bool bInUpdateDescendentFaceJoints)
	{
		// Both readers are dereferenced immediately below. AlignFaceDnaWithBody guards them, but this
		// function is also reachable directly, so it validates rather than trusting the caller.
		if (!InFaceDna.IsValid() || !InBodyDna.IsValid())
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Cannot merge face DNA: face DNA valid=%d, body DNA valid=%d", InFaceDna.IsValid(), InBodyDna.IsValid());
			return nullptr;
		}

		// Copy the body joint bind poses into the face DNA.
		TSharedPtr<IDNAReader> Dna = InIdentityModels.Face->CopyBodyJointsToFace(InBodyDna->Unwrap(), InFaceDna->Unwrap(), bInUpdateDescendentFaceJoints);

		// Copy the vertex influence weights from the combined body model.
		TArray<TPair<int32, TArray<FFloatTriplet>>> CombinedModelVertexInfluenceWeights;
		InBodyState.CopyCombinedModelVertexInfluenceWeights(CombinedModelVertexInfluenceWeights);
		if (!Dna.IsValid())
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to copy body joints into face DNA");
			return nullptr;
		}

		Dna = InIdentityModels.Face->UpdateFaceSkinWeightsFromBodyAndVertexNormals(CombinedModelVertexInfluenceWeights, Dna->Unwrap(), InFaceState);
		if (!Dna.IsValid())
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to update face skin weights from body");
			return nullptr;
		}

		return Dna;
	}

	TSharedPtr<IDNAReader> AlignFaceDnaWithBody(const FIdentityModels& InIdentityModels, TSharedPtr<IDNAReader> InFaceMeshReferenceDna, const FBodyState& InBodyState, const FFaceState& InFaceState, TSharedPtr<IDNAReader> InFaceDna, TSharedPtr<IDNAReader> InBodyDna, bool bInUpdateDescendentFaceJoints)
	{
		if (!InFaceDna.IsValid())
		{
			return nullptr;
		}

		if (!FMetaHumanSkeletalMeshUtils::CheckDNACompatibility(InFaceMeshReferenceDna.Get(), InFaceDna.Get()))
		{
			// An incompatible face/reference Dna pair returns the input face Dna unchanged.
			return InFaceDna;
		}

		if (!InBodyDna.IsValid())
		{
			// Invalid or null body Dna returns the input face Dna unchanged.
			return InFaceDna;
		}

		return BuildMergedFaceDna(InIdentityModels, InBodyState, InFaceState, InBodyDna, InFaceDna, bInUpdateDescendentFaceJoints);
	}

	TSharedPtr<IDNAReader> FaceStateToDna(const FFaceState& InFaceState, TSharedPtr<IDNAReader> InBaseDna)
	{
		// Converts the current face state using the caller-supplied base Dna reader; serialization may return no reader.
		if (InBaseDna)
		{
			return InFaceState.StateToDna(InBaseDna->Unwrap());
		}
		return nullptr;
	}

	TSharedPtr<IDNAReader> BodyStateToDna(const FBodyState& InBodyState, TSharedPtr<IDNAReader> InBaseDna)
	{
		// Converts the current body state using the caller-supplied base Dna reader; serialization may return no reader.
		if (InBaseDna)
		{
			return InBodyState.StateToDna(InBaseDna->Unwrap());
		}
		return nullptr;
	}

	// ------------------------------------------------------------------------
	// Identity-model vertex queries
	// ------------------------------------------------------------------------
	int32 GetNumFaceLOD0MeshVertices(const FIdentityModels& InIdentityModels, EHeadFitToTargetMeshes InMeshType)
	{
		return InIdentityModels.Face->GetNumLOD0MeshVertices(InMeshType);
	}

	int32 GetNumBodyLOD0MeshVertices(const FIdentityModels& InIdentityModels, bool bInCombined)
	{
		return InIdentityModels.Body->GetNumLOD0MeshVertices(bInCombined);
	}

	TArray<int32> GetBodyToCombinedMapping(const FIdentityModels& InIdentityModels)
	{
		return InIdentityModels.Body->GetBodyToCombinedMapping();
	}

	// ------------------------------------------------------------------------
	// State queries
	// ------------------------------------------------------------------------
	TArray<FVector3f> EvaluateFaceGizmos(const FFaceState& InFaceState)
	{
		return InFaceState.EvaluateGizmos(InFaceState.Evaluate().Vertices);
	}

	TArray<FVector3f> EvaluateFaceGizmosFromVertices(const FFaceState& InFaceState, const TArray<FVector3f>& InVertices)
	{
		return InFaceState.EvaluateGizmos(InVertices);
	}

	TArray<FVector3f> EvaluateFaceLandmarks(const FFaceState& InFaceState)
	{
		return InFaceState.EvaluateLandmarks(InFaceState.Evaluate().Vertices);
	}

	TArray<FVector3f> EvaluateFaceLandmarksFromVertices(const FFaceState& InFaceState, const TArray<FVector3f>& InVertices)
	{
		return InFaceState.EvaluateLandmarks(InVertices);
	}

	void GetFaceModelCoefficients(const FFaceState& InFaceState, TArray<float>& OutCoefficients)
	{
		InFaceState.GetFaceModelCoefficients(OutCoefficients);
	}

	int32 SelectFaceVertex(FFaceState& InOutFaceState, const FRay& InRay, FVector& OutHitVertex, FVector& OutHitNormal)
	{
		FVector3f HitVertex;
		FVector3f HitNormal;
		FVector3f RayOrigin{ (float)InRay.Origin.X, (float)InRay.Origin.Y, (float)InRay.Origin.Z };
		FVector3f RayDirection{ (float)InRay.Direction.X, (float)InRay.Direction.Y, (float)InRay.Direction.Z };
		int32 HitVertexIndex = InOutFaceState.SelectFaceVertex(RayOrigin, RayDirection, HitVertex, HitNormal);
		if (HitVertexIndex != INDEX_NONE)
		{
			OutHitVertex = FVector{ HitVertex.X, HitVertex.Y, HitVertex.Z };
			OutHitNormal = FVector{ HitNormal.X, HitNormal.Y, HitNormal.Z };
		}
		return HitVertexIndex;
	}

	TArray<FVector3f> GetBodyGizmos(const FBodyState& InBodyState)
	{
		return InBodyState.GetRegionGizmos();
	}

	int32 SelectBodyVertex(const FBodyState& InBodyState, const FRay& InRay, FVector& OutHitVertex, FVector& OutHitNormal)
	{
		FVector3f HitVertex;
		FVector3f HitNormal;
		FVector3f RayOrigin(InRay.Origin);
		FVector3f RayDirection(InRay.Direction);
		int32 HitVertexIndex = InBodyState.SelectVertex(RayOrigin, RayDirection, HitVertex, HitNormal);
		if (HitVertexIndex != INDEX_NONE)
		{
			OutHitVertex = FVector(HitVertex);
			OutHitNormal = FVector(HitNormal);
		}
		return HitVertexIndex;
	}

	TArray<FMetaHumanCharacterBodyConstraint> GetBodyConstraints(const FBodyState& InBodyState, bool bInScaleWithHeight)
	{
		return InBodyState.GetBodyConstraints(bInScaleWithHeight);
	}

	float GetBodyGlobalDeltaScale(const FBodyState& InBodyState)
	{
		return InBodyState.GetGlobalDeltaScale();
	}

	TMap<FString, float> GetFaceAndBodyMeasurements(const FIdentityModels& InIdentityModels, const FFaceState& InFaceState, const FBodyState& InBodyState)
	{
		// The archetype Dna reader travels on the identity models, replacing the face archetype reader source.
		TMap<FString, float> BodyMeasurements;

		TArray<FVector3f> FaceRawVertices;
		if (!InIdentityModels.FaceArchetypeDna.IsValid())
		{
			// Body-only measurements are a legitimate degraded result, but it is worth knowing that the face
			// contribution was skipped rather than silently measuring zero head vertices.
			UE_LOGF(LogMetaHumanTechEditTools, Warning, "Face archetype DNA reader missing from identity models; returning body-only measurements");
		}

		if (TSharedPtr<IDNAReader> ArchetypeDNAReader = InIdentityModels.FaceArchetypeDna)
		{
			constexpr uint16 DNAHeadMeshIndex = 0;
			const int32 NumHeadMeshVertices = ArchetypeDNAReader->GetVertexPositionCount(DNAHeadMeshIndex);
			FaceRawVertices.Reserve(NumHeadMeshVertices);

			FMetaHumanRigEvaluatedState VerticesAndNormals = InFaceState.Evaluate();
			for (int32 VertexIndex = 0; VertexIndex < NumHeadMeshVertices; VertexIndex++)
			{
				FaceRawVertices.Add(InFaceState.GetRawVertex(VerticesAndNormals.Vertices, DNAHeadMeshIndex, VertexIndex));
			}
		}

		InBodyState.GetMeasurementsForFaceAndBody(FaceRawVertices, BodyMeasurements);

		return BodyMeasurements;
	}

	// ------------------------------------------------------------------------
	// Face mutation cores. Input is const; output a new mutated state.
	// ------------------------------------------------------------------------
	TSharedRef<FFaceState> SetGizmoPositionCore(const FFaceState& InState, int32 InGizmoIndex, const FVector3f& InPosition, bool bInSymmetric, bool bInEnforceBounds)
	{
		TSharedRef<FFaceState> NewState = MakeShared<FFaceState>(InState);
		NewState->SetGizmoPosition(InGizmoIndex, InPosition, bInSymmetric, bInEnforceBounds);
		return NewState;
	}

	TSharedRef<FFaceState> SetGizmoRotationCore(const FFaceState& InState, int32 InGizmoIndex, const FVector3f& InRotation, bool bInSymmetric, bool bInEnforceBounds)
	{
		TSharedRef<FFaceState> NewState = MakeShared<FFaceState>(InState);
		NewState->SetGizmoRotation(InGizmoIndex, InRotation, bInSymmetric, bInEnforceBounds);
		return NewState;
	}

	TSharedRef<FFaceState> SetGizmoScaleCore(const FFaceState& InState, int32 InGizmoIndex, float InScale, bool bInSymmetric, bool bInEnforceBounds)
	{
		TSharedRef<FFaceState> NewState = MakeShared<FFaceState>(InState);
		NewState->SetGizmoScale(InGizmoIndex, InScale, bInSymmetric, bInEnforceBounds);
		return NewState;
	}

	TSharedRef<FFaceState> TranslateLandmarkCore(const FFaceState& InState, int32 InLandmarkIndex, const FVector3f& InDelta, bool bInSymmetric)
	{
		TSharedRef<FFaceState> NewState = MakeShared<FFaceState>(InState);
		NewState->TranslateLandmark(InLandmarkIndex, InDelta, bInSymmetric);
		return NewState;
	}

	TSharedPtr<FFaceState> BlendFaceRegionCore(const FFaceState& InStartState, int32 InRegionIndex, const TArray<TSharedPtr<const FFaceState>>& InPresetStates, TConstArrayView<float> InPresetWeights, EBlendOptions InBlendOptions, bool bInBlendSymmetrically)
	{
		// The outer preset array must be non-empty and no larger than the weights; null preset entries are skipped.
		// An all-null non-empty array may produce a no-op blended copy, and the start state is not mutated.
		if (InPresetStates.IsEmpty() || InPresetStates.Num() > InPresetWeights.Num())
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Face region blend rejected: %i preset states, %i weights", InPresetStates.Num(), InPresetWeights.Num());
			return nullptr;
		}

		TArray<TPair<float, const FFaceState*>> PresetStateWeights;
		for (int32 PresetIndex = 0; PresetIndex < InPresetStates.Num(); PresetIndex++)
		{
			if (InPresetStates[PresetIndex])
			{
				PresetStateWeights.Add({ InPresetWeights[PresetIndex], InPresetStates[PresetIndex].Get() });
			}
		}

		TSharedRef<FFaceState> NewState = MakeShared<FFaceState>(InStartState);
		NewState->BlendPresets(InRegionIndex, PresetStateWeights, InBlendOptions, bInBlendSymmetrically);
		return NewState;
	}

	// ------------------------------------------------------------------------
	// Body mutation cores
	// ------------------------------------------------------------------------
	TSharedPtr<FBodyState> BlendBodyRegionCore(const FBodyState& InStartState, int32 InRegionIndex, EBodyBlendOptions InBodyBlendOptions, const TArray<TSharedPtr<const FBodyState>>& InPresetStates, TConstArrayView<float> InPresetWeights)
	{
		// The outer preset array must be non-empty and no larger than the weights; null preset entries are skipped.
		// An all-null non-empty array may produce a no-op blended copy, and the start state is not mutated.
		if (InPresetStates.IsEmpty() || InPresetStates.Num() > InPresetWeights.Num())
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Body region blend rejected: %i preset states, %i weights", InPresetStates.Num(), InPresetWeights.Num());
			return nullptr;
		}

		TArray<TPair<float, const FBodyState*>> PresetStateWeights;
		for (int32 PresetIndex = 0; PresetIndex < InPresetStates.Num(); PresetIndex++)
		{
			if (InPresetStates[PresetIndex].Get())
			{
				PresetStateWeights.Add({ InPresetWeights[PresetIndex], InPresetStates[PresetIndex].Get() });
			}
		}

		TSharedRef<FBodyState> NewState = MakeShared<FBodyState>(InStartState);
		NewState->BlendPresets(InRegionIndex, PresetStateWeights, InBodyBlendOptions);
		return NewState;
	}

	// ------------------------------------------------------------------------
	// Face variant / evaluation setters (mutate a caller-supplied state)
	// ------------------------------------------------------------------------
	void ApplyFaceEvaluationSettings(FFaceState& InOutFaceState, const FMetaHumanSkelMeshToolFaceEvaluationSettings& InSettings)
	{
		// Applies face evaluation settings without updating a mesh.
		FMetaHumanCharacterIdentity::FSettings Settings = InOutFaceState.GetSettings();
		Settings.SetGlobalVertexDeltaScale(InSettings.GlobalDelta);
		Settings.SetGlobalHighFrequencyScale(InSettings.HighFrequencyDelta);
		InOutFaceState.SetSettings(Settings);
		InOutFaceState.SetFaceScale(InSettings.HeadScale);
	}

	void SetEyelashesVariant(FFaceState& InOutFaceState, int32 InVariantIndex)
	{
		// INDEX_NONE clears all weights.
		TArray<float> EyelashesVariantsWeights;
		EyelashesVariantsWeights.SetNumZeroed(InOutFaceState.GetVariantsCount(TEXT("eyelashes")));
		if (InVariantIndex > INDEX_NONE && InVariantIndex < EyelashesVariantsWeights.Num())
		{
			EyelashesVariantsWeights[InVariantIndex] = 1.0f;
		}
		InOutFaceState.SetVariant(TEXT("eyelashes"), EyelashesVariantsWeights);
	}

	void SetTeethExpressionActivations(FFaceState& InOutFaceState, const FTeethVariantParams& InTeethParams)
	{
		// Sets the expression activations used by the teeth properties.
		TMap<FString, float> ExpressionActivations;
		if (InTeethParams.bShowTeethExpression)
		{
			ExpressionActivations.Add(TEXT("jaw_open"), InTeethParams.JawOpen);
			ExpressionActivations.Add(TEXT("McornerPull_Mstretch_MupperLipRaise_MlowerLipDepress_tgt"), 1.0f);
		}
		else
		{
			ExpressionActivations.Add(TEXT("jaw_open"), 0.0f);
			ExpressionActivations.Add(TEXT("McornerPull_Mstretch_MupperLipRaise_MlowerLipDepress_tgt"), 0.0f);
		}
		InOutFaceState.SetExpressionActivations(ExpressionActivations);
	}

	void SetTeethVariant(FFaceState& InOutFaceState, const FTeethVariantParams& InTeethParams)
	{
		// Encodes the teeth variant weight table.
		const int32 VariationsStartIndex = 15;
		const int32 TeethCharacterCount = 8;
		const int32 RequiredVariantCount = VariationsStartIndex + TeethCharacterCount;

		// The table length comes from the MODEL, not from these constants. A face model with a shorter teeth
		// variant set would be written out of bounds below, so bail instead of corrupting memory or writing a
		// partially populated weight table.
		const int32 VariantCount = InOutFaceState.GetVariantsCount(TEXT("teeth"));
		if (VariantCount < RequiredVariantCount)
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Face model reports %i teeth variants but %i are required; teeth variant not applied", VariantCount, RequiredVariantCount);
			return;
		}

		TArray<float> TeethVariantsWeights;
		TeethVariantsWeights.SetNumZeroed(VariantCount);

		// Include the default (archetype) character, since it has valid teeth data.
		float Value = InTeethParams.Variation * TeethCharacterCount;
		float MinValue = FMath::Floor(Value);
		float MaxValue = MinValue + 1.0f;

		float HighValue = FMath::GetRangePct(MinValue, MaxValue, Value);
		float LowValue = 1.0f - HighValue;

		// HigherIndex is out of range at Variation==1.0 and LowerIndex is not a teeth variation at
		// Variation==0.0, so neither is used for array access directly.
		int32 LowerIndex = (int32)MinValue + VariationsStartIndex - 1;
		int32 HigherIndex = LowerIndex + 1;

		for (int32 CharIndex = VariationsStartIndex; CharIndex < VariationsStartIndex + TeethCharacterCount; CharIndex++)
		{
			if (CharIndex == LowerIndex && !FMath::IsNearlyZero(LowValue))
			{
				TeethVariantsWeights[CharIndex] = LowValue;
			}
			else if (CharIndex == HigherIndex && !FMath::IsNearlyZero(HighValue))
			{
				TeethVariantsWeights[CharIndex] = HighValue;
			}
			else
			{
				TeethVariantsWeights[CharIndex] = 0.0f;
			}
		}

		const int32 ShortOption = 0;
		const int32 LongOption = 1;
		const int32 CrowdedOption = 2;
		const int32 SpacedOption = 3;
		const int32 UpperShiftRightOption = 4;
		const int32 UpperShiftLeftOption = 5;
		const int32 LowerShiftRightOption = 6;
		const int32 LowerShiftLeftOption = 7;
		const int32 UnderbiteOption = 8;
		const int32 OverbiteOption = 9;
		const int32 OverjetOption = 10;
		const int32 WornDownOption = 11;
		const int32 PolycanineOption = 12;
		const int32 RecedingGumsOption = 13;
		const int32 NarrowOption = 14;
		TeethVariantsWeights[ShortOption] = FMath::Clamp(-InTeethParams.ToothLength, 0.0f, 1.0f);
		TeethVariantsWeights[LongOption] = FMath::Clamp(InTeethParams.ToothLength, 0.0f, 1.0f);
		TeethVariantsWeights[CrowdedOption] = FMath::Clamp(-InTeethParams.ToothSpacing, 0.0f, 1.0f);
		TeethVariantsWeights[SpacedOption] = FMath::Clamp(InTeethParams.ToothSpacing, 0.0f, 1.0f);
		TeethVariantsWeights[UpperShiftRightOption] = FMath::Clamp(-InTeethParams.UpperShift, 0.0f, 1.0f);
		TeethVariantsWeights[UpperShiftLeftOption] = FMath::Clamp(InTeethParams.UpperShift, 0.0f, 1.0f);
		TeethVariantsWeights[LowerShiftRightOption] = FMath::Clamp(-InTeethParams.LowerShift, 0.0f, 1.0f);
		TeethVariantsWeights[LowerShiftLeftOption] = FMath::Clamp(InTeethParams.LowerShift, 0.0f, 1.0f);
		TeethVariantsWeights[UnderbiteOption] = FMath::Clamp(-InTeethParams.Overbite, 0.0f, 1.0f);
		TeethVariantsWeights[OverbiteOption] = FMath::Clamp(InTeethParams.Overbite, 0.0f, 1.0f);
		TeethVariantsWeights[OverjetOption] = InTeethParams.Overjet;
		TeethVariantsWeights[WornDownOption] = InTeethParams.WornDown;
		TeethVariantsWeights[PolycanineOption] = InTeethParams.Polycanine;
		TeethVariantsWeights[RecedingGumsOption] = InTeethParams.RecedingGums;
		TeethVariantsWeights[NarrowOption] = InTeethParams.Narrowness;

		InOutFaceState.SetVariant(TEXT("teeth"), TeethVariantsWeights);
	}

	void SetHighFrequencyVariantFromTextureIndex(FFaceState& InOutFaceState, int32 InFaceTextureIndex)
	{
		// Maps the texture index to a high-frequency variant.
		// A model with no high-frequency variants would make the clamp range [0, -1]: the clamp yields 0, and
		// MapTextureHFToStateHFIndex then returns -1 with a misleading "variants less than input index" warning.
		// -1 happens to be the state's own "no variant" value, so the outcome is harmless, but the warning is
		// noise and the two-step derivation obscures that. Handled explicitly instead.
		if (InOutFaceState.GetNumHighFrequencyVariants() <= 0)
		{
			return;
		}

		const int32 HighFrequencyIndex = FMath::Clamp(InFaceTextureIndex, 0, InOutFaceState.GetNumHighFrequencyVariants() - 1);
		InOutFaceState.SetHighFrequencyVariant(MapTextureHFToStateHFIndex(InOutFaceState, HighFrequencyIndex));
	}

	// ------------------------------------------------------------------------
	// Fit / conform solver cores. Return the fitted state, or nullptr on failure.
	// ------------------------------------------------------------------------
	TSharedPtr<FFaceState> FitFaceToTargetVertices(const FFaceState& InState, const FIdentityModels& InIdentityModels, const TMap<EHeadFitToTargetMeshes, TArray<FVector3f>>& InTargetVertices, const FFitToTargetOptions& InOptions)
	{
		// Fits a copied state to target vertices without applying the result to a live state.
		if (!InTargetVertices.Find(EHeadFitToTargetMeshes::Head))
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Target vertices must contain a conformed head mesh to fit");
			return nullptr;
		}

		// Each supplied part must match the model's LOD0 vertex count. The solver has no way to report a
		// mis-sized target, so an empty or wrong-length array would otherwise produce a silently bogus fit.
		for (const TPair<EHeadFitToTargetMeshes, TArray<FVector3f>>& PartMesh : InTargetVertices)
		{
			const int32 ExpectedVertexCount = GetNumFaceLOD0MeshVertices(InIdentityModels, PartMesh.Key);
			if (ExpectedVertexCount <= 0 || PartMesh.Value.Num() != ExpectedVertexCount)
			{
				UE_LOGF(LogMetaHumanTechEditTools, Error, "Target vertices for face part %i have %i vertices, expected %i", (int32)PartMesh.Key, PartMesh.Value.Num(), ExpectedVertexCount);
				return nullptr;
			}
		}

		const TMap<EHeadFitToTargetMeshes, int32> PartMeshMapping =
		{
			{ EHeadFitToTargetMeshes::Head, 0 },
			{ EHeadFitToTargetMeshes::LeftEye, 3 },
			{ EHeadFitToTargetMeshes::RightEye, 4 },
			{ EHeadFitToTargetMeshes::Teeth, 1 }
		};

		TMap<int32, TArray<FVector3f>> TargetMeshVertices;
		for (const TPair<EHeadFitToTargetMeshes, TArray<FVector3f>>& PartMesh : InTargetVertices)
		{
			TargetMeshVertices.Add(PartMeshMapping[PartMesh.Key], PartMesh.Value);
		}

		TSharedRef<FFaceState> FaceState = MakeShared<FFaceState>(InState);
		if (FaceState->FitToTarget(TargetMeshVertices, InOptions))
		{
			return FaceState;
		}
		return nullptr;
	}

	TSharedPtr<FFaceState> FitFaceToDna(const FFaceState& InState, TSharedRef<IDNAReader> InFaceDna, const FFitToTargetOptions& InOptions, bool bInResetNeckRegion)
	{
		// Fits a copied state to face DNA without applying the result to a live state.
		TSharedRef<FFaceState> FaceState = MakeShared<FFaceState>(InState);
		if (!FaceState->FitToFaceDna(InFaceDna, InOptions))
		{
			return nullptr;
		}
		if (bInResetNeckRegion)
		{
			FaceState->ResetNeckRegion();
		}
		return FaceState;
	}

	TSharedPtr<FBodyState> ConformBodyState(const FBodyState& InState, const TArray<FVector3f>& InVertices, const TArray<FVector3f>& InJointRotations, bool bInRepose, bool bInEstimateJointsFromMesh)
	{
		// Vertex count validation stays with the solver (it owns the topology contract),
		// but an empty target is rejected here so the failure is attributable.
		if (InVertices.IsEmpty())
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Cannot conform body state: no target vertices supplied");
			return nullptr;
		}

		TSharedRef<FBodyState> BodyState = MakeShared<FBodyState>(InState);
		if (BodyState->Conform(InVertices, InJointRotations, bInRepose, bInEstimateJointsFromMesh))
		{
			return BodyState;
		}
		return nullptr;
	}

	TSharedPtr<FBodyState> SetBodyJointsState(const FBodyState& InState, const TArray<FVector3f>& InTranslations, const TArray<FVector3f>& InRotations, bool bInImportHelperJoints)
	{
		// Translations and rotations are parallel per-joint arrays.
		if (InTranslations.IsEmpty() || InTranslations.Num() != InRotations.Num())
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Cannot set body joints: %i translations, %i rotations", InTranslations.Num(), InRotations.Num());
			return nullptr;
		}

		// A half-applied working copy is discarded rather than returned; the caller's state is never touched.
		TSharedRef<FBodyState> BodyState = MakeShared<FBodyState>(InState);
		if (!BodyState->SetJointTranslations(InTranslations, bInImportHelperJoints))
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to set body joint translations");
			return nullptr;
		}
		if (!BodyState->SetJointRotations(InRotations, bInImportHelperJoints))
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to set body joint rotations");
			return nullptr;
		}
		return BodyState;
	}

	TSharedPtr<FBodyState> SetBodyMeshState(const FBodyState& InState, const TArray<FVector3f>& InVertices, bool bInRepositionHelperJoints)
	{
		// Sets the mesh on a copied body state.
		if (InVertices.IsEmpty())
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Cannot set body mesh: no vertices supplied");
			return nullptr;
		}

		TSharedRef<FBodyState> BodyState = MakeShared<FBodyState>(InState);
		if (BodyState->SetMesh(InVertices, bInRepositionHelperJoints))
		{
			return BodyState;
		}
		return nullptr;
	}

	TSharedPtr<FBodyState> FitBodyToDna(const FBodyState& InState, TSharedRef<IDNAReader> InBodyDna, EMetaHumanCharacterBodyFitOptions InOptions)
	{
		// Returns nullptr when editor-only fitting is unavailable, including non-editor builds, or when fitting fails.
		TSharedRef<FBodyState> BodyState = MakeShared<FBodyState>(InState);
#if WITH_EDITORONLY_DATA
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		const bool bFitted = BodyState->FitToBodyDna(InBodyDna, InOptions);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
		if (bFitted)
		{
			return BodyState;
		}
#endif
		return nullptr;
	}

	TSharedPtr<FBodyState> DeserializePosedBodyState(const FBodyState& InBaseState, const FSharedBuffer& InPosedBodyStateBuffer)
	{
		// The returned copy has pose evaluation forced on regardless of the base state's prior flag; deserialization failure returns null.
		TSharedRef<FBodyState> PosedBodyState = MakeShared<FBodyState>(InBaseState);
		if (PosedBodyState->Deserialize(InPosedBodyStateBuffer))
		{
			PosedBodyState->SetEvaluatePose(true);
			return PosedBodyState;
		}
		return nullptr;
	}

	TSharedPtr<FFaceState> FitFaceFromBodyVertices(const FFaceState& InFaceState, const TArray<FVector3f>& InBodyVertices)
	{
		// The solver result is reported: an unfitted state must
		// never masquerade as a fitted one.
		if (InBodyVertices.IsEmpty())
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Cannot fit face from body: no body vertices supplied");
			return nullptr;
		}

		TSharedRef<FFaceState> FaceState = MakeShared<FFaceState>(InFaceState);
		FFitToTargetOptions Options;
		Options.AlignmentOptions = EAlignmentOptions::None;
		if (!FaceState->FitFromBodyVertices(InBodyVertices, Options))
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to fit face state from body vertices");
			return nullptr;
		}
		return FaceState;
	}

	TSharedRef<FFaceState> FaceFromBodyCore(const FFaceState& InFaceState, const FBodyState& InBodyState)
	{
		// State-driven face-from-body. Returns a new face state with body joints, vertices, and normals
		// installed; the UCLASS installs it into LiveState and MeshOps reproduces the mesh.
		TSharedRef<FFaceState> FaceState = MakeShared<FFaceState>(InFaceState);
		const FMetaHumanRigEvaluatedState VerticesAndVertexNormals = InBodyState.GetVerticesAndVertexNormals();
		FaceState->SetBodyJointsAndBodyFaceVertices(InBodyState.CopyComponentPose(), VerticesAndVertexNormals.Vertices);
		FaceState->SetBodyVertexNormals(VerticesAndVertexNormals.VertexNormals, InBodyState.GetNumVerticesPerLOD());
		return FaceState;
	}

	// ------------------------------------------------------------------------
	// Conforming extraction that needs only DNA and identity models
	// ------------------------------------------------------------------------
	EImportErrorCode GetMeshForBodyConformingFromDna(const FIdentityModels& InIdentityModels, TSharedRef<IDNAReader> InBodyDna, TSharedPtr<IDNAReader> InHeadDna, TArray<FVector3f>& OutVertices)
	{
		// Corrupt Dna coordinate arrays trigger the hard check below rather than an error return; vertex-count guards
		// reject a well-formed reader that does not fit this call.
		auto PackToVectorView = [](TArrayView<const float> xs, TArrayView<const float> ys, TArrayView<const float> zs)
		{
			check(xs.Num() == ys.Num() && ys.Num() == zs.Num());
			TArray<FVector3f> Out;
			Out.SetNumUninitialized(xs.Num());
			for (int32 i = 0; i < Out.Num(); ++i)
			{
				Out[i] = FVector3f(xs[i], ys[i], zs[i]);
			}
			return Out;
		};

		// Every non-Success return clears OutVertices; the result is built into a local and only published
		// on success, so a caller that ignores the error code cannot pick up a half-built vertex array.
		OutVertices.Reset();

		// The vertex-count and mapping queries below are solver-backed. A fixed body-mesh identity has no body
		// solver (see UMetaHumanSkeletalMeshEditToolConfig: it builds one only in parametric mode) and conforming a
		// body has no meaning without one, so this is rejected here rather than dereferencing a null model.
		if (!InIdentityModels.Body.IsValid())
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error,
				"Cannot conform a body from DNA: the identity models carry no body solver (fixed body-mesh identity)");
			return EImportErrorCode::GeneralError;
		}

		if (InBodyDna->GetVertexPositionCount(0) != GetNumBodyLOD0MeshVertices(InIdentityModels, false))
		{
			return EImportErrorCode::InvalidInputData;
		}
		TArray<FVector3f> BodyVertices = PackToVectorView(InBodyDna->GetVertexPositionXs(0), InBodyDna->GetVertexPositionYs(0), InBodyDna->GetVertexPositionZs(0));

		if (InHeadDna.IsValid())
		{
			TSharedPtr<IDNAReader> HeadArchetypeReader = InIdentityModels.FaceArchetypeDna;
			if (!HeadArchetypeReader)
			{
				UE_LOGF(LogMetaHumanTechEditTools, Error, "Face archetype DNA reader missing from identity models");
				return EImportErrorCode::GeneralError;
			}
			if (InHeadDna->GetVertexPositionCount(0) != HeadArchetypeReader->GetVertexPositionCount(0))
			{
				return EImportErrorCode::InvalidHeadMesh;
			}

			// The combined array starts as the HEAD vertices, is grown to the combined size, and then has the body
			// vertices scattered into it through the mapping. Between the head prefix and the mapping's entries every
			// index is EXPECTED to be covered -- but nothing in this function establishes that, it is a property of
			// the body model's mapping table. An index missed by both used to be uninitialised memory passed to the
			// conform solver, which surfaces as wrong geometry rather than a crash, so the array is zeroed instead:
			// an uncovered index then produces a deterministic, debuggable origin vertex.
				// The two guards below cover what the zeroing cannot: a mapping that does not line up with the body
			// vertices (read past the end) or that addresses outside the combined array (write past the end).
			TArray<FVector3f> CombinedVertices = PackToVectorView(InHeadDna->GetVertexPositionXs(0), InHeadDna->GetVertexPositionYs(0), InHeadDna->GetVertexPositionZs(0));
			const TArray<int32> Mapping = GetBodyToCombinedMapping(InIdentityModels);

			if (Mapping.Num() != BodyVertices.Num())
			{
				UE_LOGF(LogMetaHumanTechEditTools, Error, "Body-to-combined mapping has %i entries for %i body vertices", Mapping.Num(), BodyVertices.Num());
				return EImportErrorCode::GeneralError;
			}

			CombinedVertices.SetNumZeroed(GetNumBodyLOD0MeshVertices(InIdentityModels, true));

			for (int32 BodyVertexIndex = 0; BodyVertexIndex < Mapping.Num(); ++BodyVertexIndex)
			{
				const int32 CombinedVertexIndex = Mapping[BodyVertexIndex];
				if (!CombinedVertices.IsValidIndex(CombinedVertexIndex))
				{
					UE_LOGF(LogMetaHumanTechEditTools, Error, "Body-to-combined mapping entry %i is out of range for a combined mesh of %i vertices", CombinedVertexIndex, CombinedVertices.Num());
					return EImportErrorCode::GeneralError;
				}
				CombinedVertices[CombinedVertexIndex] = BodyVertices[BodyVertexIndex];
			}

			BodyVertices = MoveTemp(CombinedVertices);
		}

		OutVertices = MoveTemp(BodyVertices);
		return EImportErrorCode::Success;
	}

	EImportErrorCode GetJointsForBodyConformingFromDna(const FIdentityModels& InIdentityModels, TSharedRef<IDNAReader> InBodyDna, TArray<FVector3f>& OutJointWorldTranslations, TArray<FVector3f>& OutJointRotations)
	{
		// Both outputs are cleared on entry and on mismatched result counts, so every failure return leaves them empty.
		OutJointRotations.Empty();
		OutJointWorldTranslations.Empty();

		// No WITH_EDITOR guard: this module is editor-only, and the alternate build path returned Success with EMPTY
		// outputs — a failure that reported success.
		TSharedPtr<IDNAReader> ArchetypeDnaReader = InIdentityModels.BodyArchetypeDna;
		if (!ArchetypeDnaReader)
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Body archetype DNA reader missing from identity models");
			return EImportErrorCode::GeneralError;
		}
		if (ArchetypeDnaReader->GetJointCount() != InBodyDna->GetJointCount())
		{
			return EImportErrorCode::InvalidInputBones;
		}
		// Only the rotations are sized here: the translations are ASSIGNED wholesale below, so pre-sizing them
		// would be immediately discarded.
		OutJointRotations.SetNumUninitialized(InBodyDna->GetJointCount());
		for (int i = 0; i < OutJointRotations.Num(); ++i)
		{
			FVector DnaRotation = InBodyDna->GetNeutralJointRotation(i);
			// Remap axes because the DNA wrapper returns values in a different coordinate space.
			OutJointRotations[i] = FVector3f(FMath::DegreesToRadians(DnaRotation.Z), FMath::DegreesToRadians(DnaRotation.X), FMath::DegreesToRadians(DnaRotation.Y));
		}
		OutJointWorldTranslations = UE::MetaHuman::GetJointWorldTranslations(InBodyDna);

		// The two arrays are consumed in lockstep by ConformBodyState / SetBodyJointsState, so a translation
		// count that disagrees with the joint count is a failure even though every guard above passed --
		// reporting Success here would hand the solver two arrays of different lengths.
		if (OutJointWorldTranslations.Num() != OutJointRotations.Num())
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Body DNA yielded %i joint translations for %i joints", OutJointWorldTranslations.Num(), OutJointRotations.Num());
			OutJointWorldTranslations.Empty();
			OutJointRotations.Empty();
			return EImportErrorCode::GeneralError;
		}

		return EImportErrorCode::Success;
	}
}
