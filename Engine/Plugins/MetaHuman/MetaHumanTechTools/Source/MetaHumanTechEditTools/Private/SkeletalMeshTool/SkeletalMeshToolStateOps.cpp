// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	// Migration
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

	// ------------------------------------------------------------------------
	// DNA
	// ------------------------------------------------------------------------
	TSharedPtr<IDNAReader> BuildMergedFaceDna(const FIdentityModels& InIdentityModels, const FBodyState& InBodyState, const FFaceState& InFaceState, TSharedPtr<IDNAReader> InBodyDna, TSharedPtr<IDNAReader> InFaceDna, bool bInUpdateDescendentFaceJoints)
	{
		// Direct callers can bypass AlignFaceDnaWithBody, so validate both readers here too.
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
		// Converts body state using read-only InBaseDna into an independently owned reader; an absent base returns nullptr.
		if (InBaseDna)
		{
			return InBodyState.StateToDna(InBaseDna->Unwrap());
		}
		return nullptr;
	}

	// ------------------------------------------------------------------------
	// Identity-model vertex queries
	// ------------------------------------------------------------------------
	int32 GetNumFaceLOD0MeshVertices(const FIdentityModels& InIdentityModels, FName InPartName)
	{
		const int32* MeshIndex = InIdentityModels.HeadFitPartMeshIndices.Find(InPartName);
		return MeshIndex ? InIdentityModels.Face->GetNumLOD0MeshVertices(*MeshIndex) : -1;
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
		TMap<FString, float> BodyMeasurements;

		TArray<FVector3f> FaceRawVertices;
		if (!InIdentityModels.FaceArchetypeDna.IsValid())
		{
			// Report missing face data so callers know these measurements include only the body.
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

		// The model defines the table size. Reject short tables to avoid out-of-bounds writes.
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
		// With no variants, there is no valid clamp range. Leave the state unchanged.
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
	TSharedPtr<FFaceState> FitFaceToTargetVertices(const FFaceState& InState, const FIdentityModels& InIdentityModels, const TMap<FName, TArray<FVector3f>>& InTargetVertices, const FFitToTargetOptions& InOptions)
	{
		// Fits a copied state to target vertices without applying the result to a live state.
		if (!InTargetVertices.Find(UE::MetaHuman::Private::HeadFitPartNames::Head))
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Target vertices must contain a conformed head mesh to fit");
			return nullptr;
		}

		// Resolve and validate in one pass. A part the character does not declare is rejected rather than fit
		// against whatever mesh sits at a guessed index.
		TMap<int32, TArray<FVector3f>> TargetMeshVertices;
		for (const TPair<FName, TArray<FVector3f>>& PartMesh : InTargetVertices)
		{
			const int32* MeshIndex = InIdentityModels.HeadFitPartMeshIndices.Find(PartMesh.Key);
			if (!MeshIndex)
			{
				UE_LOGF(LogMetaHumanTechEditTools, Error, "This character declares no DNA mesh for face part '%ls'", *PartMesh.Key.ToString());
				return nullptr;
			}

			const int32 ExpectedVertexCount = InIdentityModels.Face->GetNumLOD0MeshVertices(*MeshIndex);
			if (ExpectedVertexCount <= 0 || PartMesh.Value.Num() != ExpectedVertexCount)
			{
				UE_LOGF(LogMetaHumanTechEditTools, Error, "Target vertices for face part '%ls' have %i vertices, expected %i", *PartMesh.Key.ToString(), PartMesh.Value.Num(), ExpectedVertexCount);
				return nullptr;
			}

			TargetMeshVertices.Add(*MeshIndex, PartMesh.Value);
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
		// The solver checks topology. Report an empty target here to identify the missing input.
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

		// Discard the copy on either setter failure; leave the caller's state unchanged.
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
		// Return a state only when fitting succeeds.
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
		// Copies body joints, vertices, and normals into a new face state for installation before mesh updates.
		TSharedRef<FFaceState> FaceState = MakeShared<FFaceState>(InFaceState);
		const FMetaHumanRigEvaluatedState VerticesAndVertexNormals = InBodyState.GetVerticesAndVertexNormals();
		FaceState->SetBodyJointsAndBodyFaceVertices(InBodyState.CopyComponentPose(), VerticesAndVertexNormals.Vertices);
		FaceState->SetBodyVertexNormals(VerticesAndVertexNormals.VertexNormals, InBodyState.GetNumVerticesPerLOD());
		return FaceState;
	}

	// ------------------------------------------------------------------------
	// Conforming extraction that needs only DNA and identity models
	// ------------------------------------------------------------------------

	// UDNA readers are UE-space.
	static TArray<FVector3f> PackDnaVertexPositions(TArrayView<const float> Xs, TArrayView<const float> Ys, TArrayView<const float> Zs)
	{
		TArray<FVector3f> Out;
		Out.SetNumUninitialized(FMath::Min(Xs.Num(), FMath::Min(Ys.Num(), Zs.Num())));
		for (int32 Index = 0; Index < Out.Num(); ++Index)
		{
			Out[Index] = FVector3f(Xs[Index], Ys[Index], Zs[Index]);
		}
		return Out;
	}

	EImportErrorCode GetMeshForHeadConformingFromDna(const FIdentityModels& InIdentityModels, TSharedRef<IDNAReader> InHeadDna, const TSet<FName>& InPartsToFit, TMap<FName, TArray<FVector3f>>& OutVertices)
	{
		OutVertices.Reset();

		if (!InIdentityModels.Face.IsValid())
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error,
				"Cannot conform a head from DNA: the identity models carry no face solver");
			return EImportErrorCode::GeneralError;
		}

		const int32* HeadMeshIndex = InIdentityModels.HeadFitPartMeshIndices.Find(UE::MetaHuman::Private::HeadFitPartNames::Head);
		if (!HeadMeshIndex)
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Cannot conform a head from DNA: the archetype has no head mesh");
			return EImportErrorCode::NoHeadMeshPresent;
		}

		TMap<FName, TArray<FVector3f>> Result;

		auto ExtractPart = [&](FName PartName, int32 MeshIndex, EImportErrorCode MismatchCode) -> EImportErrorCode
		{
			if (MeshIndex < 0 || MeshIndex >= static_cast<int32>(InHeadDna->GetMeshCount()))
			{
				UE_LOGF(LogMetaHumanTechEditTools, Error,
					"Head DNA has %i meshes; part '%ls' is mapped to index %i",
					InHeadDna->GetMeshCount(), *PartName.ToString(), MeshIndex);
				return MismatchCode;
			}

			const int32 ExpectedVertexCount = InIdentityModels.Face->GetNumLOD0MeshVertices(MeshIndex);
			const int32 DnaVertexCount = static_cast<int32>(InHeadDna->GetVertexPositionCount(static_cast<uint16>(MeshIndex)));
			if (ExpectedVertexCount <= 0 || DnaVertexCount != ExpectedVertexCount)
			{
				UE_LOGF(LogMetaHumanTechEditTools, Error,
					"Head DNA mesh %i for part '%ls' has %i vertices, expected %i",
					MeshIndex, *PartName.ToString(), DnaVertexCount, ExpectedVertexCount);
				return MismatchCode;
			}

			TArray<FVector3f> PartVertices = PackDnaVertexPositions(
				InHeadDna->GetVertexPositionXs(static_cast<uint16>(MeshIndex)),
				InHeadDna->GetVertexPositionYs(static_cast<uint16>(MeshIndex)),
				InHeadDna->GetVertexPositionZs(static_cast<uint16>(MeshIndex)));
			if (PartVertices.Num() != ExpectedVertexCount)
			{
				UE_LOGF(LogMetaHumanTechEditTools, Error,
					"Head DNA mesh %i for part '%ls' has incomplete coordinate data",
					MeshIndex, *PartName.ToString());
				return MismatchCode;
			}

			Result.Add(PartName, MoveTemp(PartVertices));
			return EImportErrorCode::Success;
		};

		const EImportErrorCode HeadStatus = ExtractPart(UE::MetaHuman::Private::HeadFitPartNames::Head, *HeadMeshIndex, EImportErrorCode::InvalidHeadMesh);
		if (HeadStatus != EImportErrorCode::Success)
		{
			return HeadStatus;
		}

		for (const FName PartName : InPartsToFit)
		{
			if (PartName == UE::MetaHuman::Private::HeadFitPartNames::Head)
			{
				continue;
			}

			const int32* MeshIndex = InIdentityModels.HeadFitPartMeshIndices.Find(PartName);
			if (!MeshIndex)
			{
				continue;
			}

			const EImportErrorCode PartStatus = ExtractPart(PartName, *MeshIndex, EImportErrorCode::InvalidPartMesh);
			if (PartStatus != EImportErrorCode::Success)
			{
				return PartStatus;
			}
		}

		OutVertices = MoveTemp(Result);
		return EImportErrorCode::Success;
	}

	EImportErrorCode GetHeadVerticesForBodyConformingFromDna(const FIdentityModels& InIdentityModels, TSharedRef<IDNAReader> InHeadDna, TArray<FVector3f>& OutHeadVertices)
	{
		OutHeadVertices.Reset();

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

		OutHeadVertices = PackDnaVertexPositions(InHeadDna->GetVertexPositionXs(0), InHeadDna->GetVertexPositionYs(0), InHeadDna->GetVertexPositionZs(0));
		if (OutHeadVertices.Num() != HeadArchetypeReader->GetVertexPositionCount(0))
		{
			OutHeadVertices.Reset();
			return EImportErrorCode::InvalidHeadMesh;
		}

		return EImportErrorCode::Success;
	}

	EImportErrorCode CombineHeadAndBodyVerticesForConforming(const FIdentityModels& InIdentityModels, const TArray<FVector3f>& InHeadVertices, TArray<FVector3f>& InOutBodyVertices)
	{
		if (!InIdentityModels.Body.IsValid())
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error,
				"Cannot combine head and body vertices: the identity models carry no body solver (fixed body-mesh identity)");
			InOutBodyVertices.Reset();
			return EImportErrorCode::GeneralError;
		}

		const TArray<int32> Mapping = GetBodyToCombinedMapping(InIdentityModels);
		if (Mapping.Num() != InOutBodyVertices.Num())
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error,
				"Body-to-combined mapping has %i entries for %i body vertices", Mapping.Num(), InOutBodyVertices.Num());
			InOutBodyVertices.Reset();
			return EImportErrorCode::GeneralError;
		}

		TSharedPtr<IDNAReader> HeadArchetypeReader = InIdentityModels.FaceArchetypeDna;
		if (!HeadArchetypeReader)
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Face archetype DNA reader missing from identity models");
			InOutBodyVertices.Reset();
			return EImportErrorCode::GeneralError;
		}

		const int32 ExpectedHeadVertexCount = static_cast<int32>(HeadArchetypeReader->GetVertexPositionCount(0));
		if (ExpectedHeadVertexCount <= 0 || InHeadVertices.Num() != ExpectedHeadVertexCount)
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error,
				"Head block for body conforming has %i vertices, expected %i",
				InHeadVertices.Num(), ExpectedHeadVertexCount);
			InOutBodyVertices.Reset();
			return EImportErrorCode::InvalidHeadMesh;
		}

		TArray<FVector3f> CombinedVertices = InHeadVertices;
		CombinedVertices.SetNumZeroed(GetNumBodyLOD0MeshVertices(InIdentityModels, true));

		for (int32 BodyVertexIndex = 0; BodyVertexIndex < Mapping.Num(); ++BodyVertexIndex)
		{
			const int32 CombinedVertexIndex = Mapping[BodyVertexIndex];
			if (!CombinedVertices.IsValidIndex(CombinedVertexIndex))
			{
				UE_LOGF(LogMetaHumanTechEditTools, Error,
					"Body-to-combined mapping entry %i is out of range for a combined mesh of %i vertices",
					CombinedVertexIndex, CombinedVertices.Num());
				InOutBodyVertices.Reset();
				return EImportErrorCode::GeneralError;
			}
			CombinedVertices[CombinedVertexIndex] = InOutBodyVertices[BodyVertexIndex];
		}

		InOutBodyVertices = MoveTemp(CombinedVertices);
		return EImportErrorCode::Success;
	}

	EImportErrorCode GetMeshForBodyConformingFromDna(const FIdentityModels& InIdentityModels, TSharedRef<IDNAReader> InBodyDna, TSharedPtr<IDNAReader> InHeadDna, TArray<FVector3f>& OutVertices)
	{
		// Vertex-count guards reject a well-formed reader that does not fit this call.

		// Keep results local until success so failures leave OutVertices empty.
		OutVertices.Reset();

		// Fixed bodies have no solver. Reject them before querying solver vertex counts and mappings.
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
		TArray<FVector3f> BodyVertices = PackDnaVertexPositions(InBodyDna->GetVertexPositionXs(0), InBodyDna->GetVertexPositionYs(0), InBodyDna->GetVertexPositionZs(0));
		if (BodyVertices.Num() != GetNumBodyLOD0MeshVertices(InIdentityModels, false))
		{
			return EImportErrorCode::InvalidInputData;
		}

		if (InHeadDna.IsValid())
		{
			TArray<FVector3f> HeadVertices;
			const EImportErrorCode HeadStatus = GetHeadVerticesForBodyConformingFromDna(InIdentityModels, InHeadDna.ToSharedRef(), HeadVertices);
			if (HeadStatus != EImportErrorCode::Success)
			{
				return HeadStatus;
			}

			const EImportErrorCode CombineStatus = CombineHeadAndBodyVerticesForConforming(InIdentityModels, HeadVertices, BodyVertices);
			if (CombineStatus != EImportErrorCode::Success)
			{
				return CombineStatus;
			}
		}

		OutVertices = MoveTemp(BodyVertices);
		return EImportErrorCode::Success;
	}

	EImportErrorCode GetJointsForBodyConformingFromDna(const FIdentityModels& InIdentityModels, TSharedRef<IDNAReader> InBodyDna, TArray<FVector3f>& OutJointWorldTranslations, TArray<FVector3f>& OutJointRotations)
	{
		// Both outputs are cleared on entry and on mismatched result counts, so every failure return leaves them empty.
		OutJointRotations.Empty();
		OutJointWorldTranslations.Empty();

		// This module is editor-only, so joint extraction needs no WITH_EDITOR guard.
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
		// Allocate rotations only; the translation array is replaced below.
		OutJointRotations.SetNumUninitialized(InBodyDna->GetJointCount());
		for (int i = 0; i < OutJointRotations.Num(); ++i)
		{
			FVector DnaRotation = InBodyDna->GetNeutralJointRotation(i);
			// Remap axes because the DNA wrapper returns values in a different coordinate space.
			OutJointRotations[i] = FVector3f(FMath::DegreesToRadians(DnaRotation.Z), FMath::DegreesToRadians(DnaRotation.X), FMath::DegreesToRadians(DnaRotation.Y));
		}
		OutJointWorldTranslations = UE::MetaHuman::GetJointWorldTranslations(InBodyDna);

		// Return matching translation/rotation arrays; SetBodyJointsState requires one of each per joint.
		// Reject mismatched counts before the caller passes them to the solver.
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
