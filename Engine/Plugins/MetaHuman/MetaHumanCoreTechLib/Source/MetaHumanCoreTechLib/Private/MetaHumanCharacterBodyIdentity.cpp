// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterBodyIdentity.h"
#include "MetaHumanCoreTechLibGlobals.h"

#include "MetaHumanCreatorBodyAPI.h"
#include "terse/archives/binary/InputArchive.h"
#include "terse/archives/binary/OutputArchive.h"
#include <nls/math/Math.h>
#include <rig/RigGeometry.h>
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "DNAUtils.h"
#include "DNAReaderAdapter.h"
#include "Serialization/JsonSerializer.h"
#include "dna/Reader.h"
#include "MetaHumanRigEvaluatedState.h"

#include <string>
#include <vector>

struct FMetaHumanCharacterBodyIdentity::FImpl
{
	FImpl(std::shared_ptr<const TITAN_API_NAMESPACE::MetaHumanCreatorBodyAPI> InMHCBodyAPI, 
		std::shared_ptr<const TMap<EMetaHumanBodyType, int32>> InBodyTypeLegacyIndexMap,
		const TArray<int32>& InRegionIndices):
		MHCBodyAPI(InMHCBodyAPI),
		BodyTypeLegacyIndexMap(InBodyTypeLegacyIndexMap),
		RegionIndices(InRegionIndices)
	{
	}
	std::shared_ptr<const TITAN_API_NAMESPACE::MetaHumanCreatorBodyAPI> MHCBodyAPI;
	std::shared_ptr<const TMap<EMetaHumanBodyType, int32>> BodyTypeLegacyIndexMap;
	TArray<int32> RegionIndices;

	mutable FCriticalSection StateCS;
};

struct FMetaHumanCharacterBodyIdentity::FState::FImpl
{
	std::shared_ptr<const TITAN_API_NAMESPACE::MetaHumanCreatorBodyAPI> MHCBodyAPI;
	std::shared_ptr<const TITAN_API_NAMESPACE::MetaHumanCreatorBodyAPI::State> MHCBodyState;
	std::shared_ptr<const TMap<EMetaHumanBodyType, int32>> BodyTypeLegacyIndexMap;
	TArray<int32> RegionIndices;
	
	FCriticalSection* StateCS;

	EMetaHumanCharacterBodySystem BodyType = EMetaHumanCharacterBodySystem::Blendable;
	EMetaHumanBodyType LegacyBodyType = EMetaHumanBodyType::f_med_nrw;
};

FMetaHumanCharacterBodyIdentity::FMetaHumanCharacterBodyIdentity()
{

}

bool FMetaHumanCharacterBodyIdentity::Init(const FString& InModelPath, const FString& InLegacyBodiesPath)
{
#if WITH_EDITORONLY_DATA

	FString BodyPCAModelPath = InModelPath + TEXT("/body_model.dna");
	TSharedPtr<IDNAReader> PCAModelReader = ReadDNAFromFile(BodyPCAModelPath);
	FString CombinedBodyArchetypeFilename = InLegacyBodiesPath + TEXT("/f_med_nrw.dna");
	TSharedPtr<IDNAReader> CombinedBodyArchetypeReader = ReadDNAFromFile(CombinedBodyArchetypeFilename);

	FString PhysicsBodiesConfigPath = InModelPath + TEXT("/physics_bodies.json");
	FString PhysicsBodiesMaskPath = InModelPath + TEXT("/physics_bodies_mask.json");
	FString SkinningWeightGenerationConfigPath = InModelPath + TEXT("/body_joint_mapping.json");
	FString LodGenerationDataPath = InModelPath + TEXT("/combined_lod_generation.binary");
	FString RegionsLandmarksPath = InModelPath + TEXT("/region_landmarks.json");

	std::shared_ptr<TITAN_API_NAMESPACE::MetaHumanCreatorBodyAPI> MHCBodyAPI = TITAN_API_NAMESPACE::MetaHumanCreatorBodyAPI::CreateMHCBodyApi(
		PCAModelReader->Unwrap(), 
		CombinedBodyArchetypeReader->Unwrap(),
		TCHAR_TO_UTF8(*SkinningWeightGenerationConfigPath),
		TCHAR_TO_UTF8(*LodGenerationDataPath),
		TCHAR_TO_UTF8(*PhysicsBodiesConfigPath),
		TCHAR_TO_UTF8(*PhysicsBodiesMaskPath),
		TCHAR_TO_UTF8(*RegionsLandmarksPath));

	TMap<EMetaHumanBodyType, int32> BodyTypeLegacyIndexMap;

	if (!MHCBodyAPI)
	{
		UE_LOG(LogMetaHumanCoreTechLib, Error, TEXT("failed to initialize MHC body API "));
		return false;
	}

	// Get indices of regions used to create gizmos
	TArray<int32> RegionIndices;
	const std::vector<std::string>& RegionNames = MHCBodyAPI->GetRegionNames();
	for (int32 RegionIndex = 0; RegionIndex < RegionNames.size(); ++RegionIndex)
	{
		if (RegionNames[RegionIndex].substr(0, 5) != std::string("joint"))
		{
			RegionIndices.Add(RegionIndex);
		}
	}

	// Add legacy bodies
	for (uint8 BodyTypeIndex = 0; BodyTypeIndex < uint8(EMetaHumanBodyType::BlendableBody); BodyTypeIndex++)
	{
		EMetaHumanBodyType BodyType = EMetaHumanBodyType(BodyTypeIndex);
		FString BodyTypeName;
		UEnum::GetValueAsString(BodyType).Split("::", nullptr, &BodyTypeName);
		FString LegacyCombinedDNAPath = InLegacyBodiesPath + TEXT("/") + BodyTypeName + TEXT(".dna");

		TSharedPtr<IDNAReader> LegacyCombinedDNAReader = ReadDNAFromFile(LegacyCombinedDNAPath, EDNADataLayer::Geometry);

		std::string StdStringBodyTypeName(TCHAR_TO_UTF8(*BodyTypeName));
		if (LegacyCombinedDNAReader)
		{
			MHCBodyAPI->AddLegacyBody(LegacyCombinedDNAReader->Unwrap(), StdStringBodyTypeName);
			BodyTypeLegacyIndexMap.Add(BodyType, MHCBodyAPI->NumLegacyBodies() - 1);
		}
		else
		{
			UE_LOG(LogMetaHumanCoreTechLib, Warning, TEXT("failed to initialize MHC legacy body type %s"), *BodyTypeName);
		}
	}

	std::shared_ptr<const TMap<EMetaHumanBodyType, int32>> BodyTypeMap = std::make_shared<const TMap<EMetaHumanBodyType, int32>>(BodyTypeLegacyIndexMap);
	std::shared_ptr<const TITAN_API_NAMESPACE::MetaHumanCreatorBodyAPI> ConstBodyAPI = 
		std::static_pointer_cast<const TITAN_API_NAMESPACE::MetaHumanCreatorBodyAPI>(MHCBodyAPI);
	Impl = MakePimpl<FImpl>(ConstBodyAPI, BodyTypeMap, RegionIndices);

	return true;
#else
	UE_LOG(LogMetaHumanCoreTechLib, Error, TEXT("body shape editor API only works with EditorOnly Data "));
	return false;
#endif
}

FMetaHumanCharacterBodyIdentity::~FMetaHumanCharacterBodyIdentity() = default;

TSharedPtr<FMetaHumanCharacterBodyIdentity::FState> FMetaHumanCharacterBodyIdentity::CreateState() const
{
	if (!Impl->MHCBodyAPI) return nullptr;

	TSharedPtr<FState, ESPMode::ThreadSafe> State = MakeShared<FState>();
	State->Impl->MHCBodyState = Impl->MHCBodyAPI->CreateState();
	State->Impl->MHCBodyAPI = Impl->MHCBodyAPI;
	State->Impl->BodyTypeLegacyIndexMap = Impl->BodyTypeLegacyIndexMap;
	State->Impl->RegionIndices = Impl->RegionIndices;
	State->Impl->StateCS = &(Impl->StateCS);

	return State;
}

FMetaHumanCharacterBodyIdentity::FState::FState()
{
	Impl = MakePimpl<FImpl>();
}

FMetaHumanCharacterBodyIdentity::FState::~FState() = default;

FMetaHumanCharacterBodyIdentity::FState::FState(const FState& InOther)
{
	Impl = MakePimpl<FImpl>(*InOther.Impl);
}

TArray<FMetaHumanCharacterBodyConstraint> FMetaHumanCharacterBodyIdentity::FState::GetBodyConstraints()
{
	check(Impl->MHCBodyAPI);
	check(Impl->MHCBodyState);

	TArray<FMetaHumanCharacterBodyConstraint> BodyConstraints;
	
	FScopeLock lock(Impl->StateCS);

	int ConstraintsNum = Impl->MHCBodyState->GetConstraintNum();
	BodyConstraints.AddUninitialized( StaticCast<int32>(ConstraintsNum));
	av::ConstArrayView<float> Measurements =  Impl->MHCBodyState->GetMeasurements();

	std::vector<float> MinValues;
	std::vector<float> MaxValues;
	MinValues.resize(ConstraintsNum);
	MaxValues.resize(ConstraintsNum);
	Impl->MHCBodyAPI->EvaluateConstraintRange(*(Impl->MHCBodyState), MinValues, MaxValues);

	for (int ConstraintIndex = 0; ConstraintIndex < ConstraintsNum; ConstraintIndex++)
	{
		FMetaHumanCharacterBodyConstraint BodyConstraint;
		std::string StdConstraintName(Impl->MHCBodyState->GetConstraintName(ConstraintIndex));
		BodyConstraint.Name = UTF8_TO_TCHAR(StdConstraintName.c_str());

		float TargetMeasurement = 0.f;
		bool bIsActive = Impl->MHCBodyState->GetConstraintTarget(ConstraintIndex, TargetMeasurement);
		BodyConstraint.bIsActive = bIsActive;

		if (bIsActive)
		{
			BodyConstraint.TargetMeasurement = TargetMeasurement;
		}
		else
		{
			BodyConstraint.TargetMeasurement = Measurements[ConstraintIndex];
		}

		BodyConstraint.MinMeasurement = MinValues[ConstraintIndex];
		BodyConstraint.MaxMeasurement = MaxValues[ConstraintIndex];
		BodyConstraints[ConstraintIndex] = BodyConstraint;
	}

	return BodyConstraints;
}

void FMetaHumanCharacterBodyIdentity::FState::EvaluateBodyConstraints(const TArray<FMetaHumanCharacterBodyConstraint>& BodyConstraints)
{
	check(Impl->MHCBodyAPI);
	check(Impl->MHCBodyState);

	TArray<FVector3f> Out;

	std::shared_ptr<TITAN_API_NAMESPACE::MetaHumanCreatorBodyAPI::State> NewBodyShapeState;
	{
		FScopeLock lock(Impl->StateCS);
		NewBodyShapeState = Impl->MHCBodyState->Clone();
	}

	{
		for (int32 ConstraintIndex = 0; ConstraintIndex < BodyConstraints.Num(); ConstraintIndex++)
		{
			if (BodyConstraints[ConstraintIndex].bIsActive)
			{
				NewBodyShapeState->SetConstraintTarget(StaticCast<int>(ConstraintIndex), BodyConstraints[ConstraintIndex].TargetMeasurement);
			}
			else
			{
				NewBodyShapeState->RemoveConstraintTarget(StaticCast<int>(ConstraintIndex));
			}
		}
		
		Impl->MHCBodyAPI->Evaluate(*NewBodyShapeState);
	}
	
	{
		FScopeLock lock(Impl->StateCS);
		Impl->MHCBodyState = NewBodyShapeState;
	}
}

FMetaHumanRigEvaluatedState FMetaHumanCharacterBodyIdentity::FState::GetVerticesAndVertexNormals() const
{
	check(Impl->MHCBodyState);

	FMetaHumanRigEvaluatedState Out;
 	FScopeLock lock(Impl->StateCS);

	int32 NumVertices = 0;
	for (int32 Lod = 0; Lod < Impl->MHCBodyAPI->NumLODs(); ++Lod)
	{
		NumVertices += Impl->MHCBodyState->GetMesh(Lod).size() / 3;
	}
	Out.Vertices.AddUninitialized(NumVertices);
	Out.VertexNormals.AddUninitialized(NumVertices);

	// concatenate the vertices from all lods
	float* VerticesDataPtr = (float*)(Out.Vertices.GetData());
	float* VertexNormalsDataPtr = (float*)(Out.VertexNormals.GetData());
	size_t Count = 0;
	for (int Lod = 0; Lod < Impl->MHCBodyAPI->NumLODs(); ++Lod) 
	{
		av::ConstArrayView<float> CurMesh = Impl->MHCBodyState->GetMesh(Lod);
		FMemory::Memcpy(VerticesDataPtr, CurMesh.data(), CurMesh.size() * sizeof(float));
		VerticesDataPtr += CurMesh.size();
		av::ConstArrayView<float> CurMeshVertexNormals = Impl->MHCBodyState->GetMeshNormals(Lod);
		FMemory::Memcpy(VertexNormalsDataPtr, CurMeshVertexNormals.data(), CurMeshVertexNormals.size() * sizeof(float));
		VertexNormalsDataPtr += CurMeshVertexNormals.size();
	}

	return Out;
}

TArray<int32> FMetaHumanCharacterBodyIdentity::FState::GetNumVerticesPerLOD() const
{
	TArray<int32> NumVerticesPerLOD;
	check(Impl->MHCBodyAPI);
	NumVerticesPerLOD.SetNumUninitialized(Impl->MHCBodyAPI->NumLODs());

	for (int32 Lod = 0; Lod < Impl->MHCBodyAPI->NumLODs(); ++Lod)
	{
		NumVerticesPerLOD[Lod] = Impl->MHCBodyState->GetMesh(Lod).size() / 3;
	}

	return NumVerticesPerLOD;
}


FVector3f FMetaHumanCharacterBodyIdentity::FState::GetVertex(const TArray<FVector3f>& InVertices, int32 InDNAMeshIndex, int32 InDNAVertexIndex) const
{
	check(Impl->MHCBodyAPI);

	float Out[3];
	const float* DataPtr = (const float*)(InVertices.GetData());

	for (int32 Lod = 0; Lod < InDNAMeshIndex; ++Lod)
	{
		DataPtr += Impl->MHCBodyState->GetMesh(Lod).size();
	}
	ensure(Impl->MHCBodyAPI->GetVertex(InDNAMeshIndex, DataPtr, InDNAVertexIndex, Out));
	return FVector3f{ Out[0], Out[2], Out[1] };
}

TArray<FVector3f> FMetaHumanCharacterBodyIdentity::FState::GetRegionGizmos() const
{
	TArray<FVector3f> Out;
	Out.AddUninitialized(Impl->MHCBodyAPI->NumGizmos());
	ensure(Impl->MHCBodyAPI->EvaluateGizmos(*(Impl->MHCBodyState), (float*)Out.GetData()));

	for (int32 I = 0; I < Out.Num(); ++I)
	{
		Out[I] = FVector3f{ Out[I].X, Out[I].Z, Out[I].Y };
	}

	return Out;
}

static coretechlib::titan::api::MetaHumanCreatorBodyAPI::BodyAttribute UEBodyBlendOptionsToTitanBodyAttribute(EBodyBlendOptions InBodyBlendOptions)
{
	switch (InBodyBlendOptions)
	{
	case EBodyBlendOptions::Skeleton:
			return coretechlib::titan::api::MetaHumanCreatorBodyAPI::BodyAttribute::Skeleton;
	case EBodyBlendOptions::Shape:
		return coretechlib::titan::api::MetaHumanCreatorBodyAPI::BodyAttribute::Shape;
	case EBodyBlendOptions::Both:
		return coretechlib::titan::api::MetaHumanCreatorBodyAPI::BodyAttribute::Both;
	default:
		check(false);
	}

	return coretechlib::titan::api::MetaHumanCreatorBodyAPI::BodyAttribute::Both;
}

void FMetaHumanCharacterBodyIdentity::FState::BlendPresets(int32 InGizmoIndex, const TArray<TPair<float, const FState*>>& InStates, EBodyBlendOptions InBodyBlendOptions)
{
	check(Impl->MHCBodyState);

	if (InStates.Num() > 0)
	{
		std::shared_ptr<TITAN_API_NAMESPACE::MetaHumanCreatorBodyAPI::State> NewBodyShapeState = Impl->MHCBodyState->Clone();

		std::vector<std::pair<float, const TITAN_API_NAMESPACE::MetaHumanCreatorBodyAPI::State*>> InnerStates;
		for (int32 PresetIndex = 0; PresetIndex < InStates.Num(); PresetIndex++)
		{
			std::pair<float, const TITAN_API_NAMESPACE::MetaHumanCreatorBodyAPI::State*> Preset { InStates[PresetIndex].Key, InStates[PresetIndex].Value->Impl->MHCBodyState.get() };
			InnerStates.emplace_back(Preset);
		}
		int32 RegionIndex = (InGizmoIndex == INDEX_NONE) ? -1 : Impl->RegionIndices[InGizmoIndex]; 
		ensure(Impl->MHCBodyAPI->Blend(*NewBodyShapeState, RegionIndex, InnerStates,UEBodyBlendOptionsToTitanBodyAttribute(InBodyBlendOptions)));
		Impl->MHCBodyState = NewBodyShapeState;
	}
}

int32 FMetaHumanCharacterBodyIdentity::FState::GetNumberOfConstraints() const
{
	check(Impl->MHCBodyState);

	FScopeLock lock(Impl->StateCS);
	return StaticCast<int32>(Impl->MHCBodyState->GetConstraintNum());
}

float FMetaHumanCharacterBodyIdentity::FState::GetMeasurement(int32 ConstraintIndex) const
{
	check(Impl->MHCBodyState);

	FScopeLock lock(Impl->StateCS);
	return Impl->MHCBodyState->GetMeasurements()[ConstraintIndex];
}

void FMetaHumanCharacterBodyIdentity::FState::GetMeasurementsForFaceAndBody(TSharedRef<IDNAReader> InFaceDNA, TSharedRef<IDNAReader> InBodyDNA, TMap<FString, float>& OutMeasurements) const
{
	auto GetVerticesFromDNA = [](TSharedRef<IDNAReader> InDNA, uint16 InMeshIndex)
	{
		const uint32 VertexCount = InDNA->GetVertexPositionCount(InMeshIndex);
		TConstArrayView<float> Xs = InDNA->GetVertexPositionXs(InMeshIndex);
		TConstArrayView<float> Ys = InDNA->GetVertexPositionYs(InMeshIndex);
		TConstArrayView<float> Zs = InDNA->GetVertexPositionZs(InMeshIndex);

		// API expects Y up, but DNA stores Z up, so we need to reorder coordinates
		Eigen::Matrix3Xf Result(3, VertexCount);
		Result.row(0) = Eigen::Map<const Eigen::RowVectorXf>(Xs.GetData(), Xs.Num());
		Result.row(1) = Eigen::Map<const Eigen::RowVectorXf>(Zs.GetData(), Zs.Num());
		Result.row(2) = Eigen::Map<const Eigen::RowVectorXf>(Ys.GetData(), Ys.Num());

		return Result;
	};

	const uint16 MeshIndex = 0;
	const Eigen::Matrix3Xf FaceVertices = GetVerticesFromDNA(InFaceDNA, MeshIndex);
	const Eigen::Matrix3Xf BodyVertices = GetVerticesFromDNA(InBodyDNA, MeshIndex);

	Eigen::VectorXf Measurements;
	std::vector<std::string> MeasurementNames;

	FScopeLock lock(Impl->StateCS);
	Impl->MHCBodyAPI->GetMeasurements(FaceVertices, BodyVertices, Measurements, MeasurementNames);
	check(Measurements.size() == MeasurementNames.size());

	OutMeasurements.Reserve(static_cast<int32>(MeasurementNames.size()));

	for (size_t i = 0; i < MeasurementNames.size(); ++i)
	{
		OutMeasurements.Emplace(UTF8_TO_TCHAR(MeasurementNames[i].c_str()), Measurements[i]);
	}
}

TArray<FVector> FMetaHumanCharacterBodyIdentity::FState::GetContourVertices(int32 ConstraintIndex) const
{
	check(Impl->MHCBodyState);

	TArray<FVector> Out;

	FScopeLock lock(Impl->StateCS);

	const Eigen::Matrix3Xf ContourVertices = Impl->MHCBodyState->GetContourVertices(ConstraintIndex);;

	for (int32 ContourValueIndex = 0; ContourValueIndex < (int32)ContourVertices.cols(); ContourValueIndex++)
	{
		Out.Add({ ContourVertices(0, ContourValueIndex), ContourVertices(2, ContourValueIndex), ContourVertices(1, ContourValueIndex) });
	}
	
	return Out;
}

TArray<FTransform> FMetaHumanCharacterBodyIdentity::FState::CopyBindPose() const
{
	check(Impl->MHCBodyState);

	TArray<FTransform> Out;

	FScopeLock lock(Impl->StateCS);
	av::ConstArrayView<float> BindPose = Impl->MHCBodyState->GetBindPose();;
	Out.AddUninitialized(BindPose.size() / 9);
	FMemory::Memcpy((float*)Out.GetData(), BindPose.data(), BindPose.size()*sizeof(float));

	return Out;
}

void FMetaHumanCharacterBodyIdentity::FState::CopyCombinedModelVertexInfluenceWeights(TArray<TPair<int32, TArray<FFloatTriplet>>>& OutCombinedModelVertexInfluenceWeights) const
{
	check(Impl->MHCBodyState);

	FScopeLock lock(Impl->StateCS);
	std::vector<TITAN_NAMESPACE::SparseMatrix<float>> VertexInfluenceWeights;

	Impl->MHCBodyAPI->GetVertexInfluenceWeights(*Impl->MHCBodyState, VertexInfluenceWeights);
	OutCombinedModelVertexInfluenceWeights.SetNum(int32(VertexInfluenceWeights.size()));

	for (int32 Lod = 0; Lod < int32(VertexInfluenceWeights.size()); ++Lod)
	{
		OutCombinedModelVertexInfluenceWeights[Lod] = TPair<int32, TArray<FFloatTriplet>>(int32(VertexInfluenceWeights[size_t(Lod)].rows()), TArray<FFloatTriplet>());

		for (int k = 0; k < VertexInfluenceWeights[size_t(Lod)].outerSize(); ++k)
		{
			for (TITAN_NAMESPACE::SparseMatrix<float>::InnerIterator it(VertexInfluenceWeights[size_t(Lod)], k); it; ++it) 
			{
				OutCombinedModelVertexInfluenceWeights[Lod].Value.Add(FFloatTriplet(it.row(), it.col(), it.value()));
			}
		}
	}
}


void FMetaHumanCharacterBodyIdentity::FState::Reset()
{
	//check(Impl->BodyShapeAPI);

	//std::shared_ptr<TITAN_API_NAMESPACE::BodyShapeEditorAPI::State> NewBodyShapeState = Impl->BodyShapeState->Clone();
	//NewBodyShapeState->Reset();
	//Impl->BodyShapeState = NewBodyShapeState;
}

void FMetaHumanCharacterBodyIdentity::FState::SetBodyType(EMetaHumanCharacterBodySystem InBodyType)
{
	if (InBodyType != Impl->BodyType)
	{
		Impl->BodyType = InBodyType;
		
		if (InBodyType == EMetaHumanCharacterBodySystem::Blendable)
		{
			FScopeLock lock(Impl->StateCS);
			std::shared_ptr<TITAN_API_NAMESPACE::MetaHumanCreatorBodyAPI::State> NewBodyShapeState = Impl->MHCBodyState->Clone();
			Impl->MHCBodyAPI->Evaluate(*NewBodyShapeState);
			Impl->MHCBodyState = NewBodyShapeState;
		}
	}
}

EMetaHumanCharacterBodySystem FMetaHumanCharacterBodyIdentity::FState::GetBodyType() const
{
	return Impl->BodyType;
}

void FMetaHumanCharacterBodyIdentity::FState::SetLegacyBodyType(EMetaHumanBodyType InBodyType)
{
	Impl->LegacyBodyType = InBodyType;

	if (const int32* LegacyBodyTypeIndex = Impl->BodyTypeLegacyIndexMap->Find(InBodyType))
	{
		FScopeLock lock(Impl->StateCS);
		std::shared_ptr<TITAN_API_NAMESPACE::MetaHumanCreatorBodyAPI::State> NewBodyShapeState = Impl->MHCBodyState->Clone();

		Impl->MHCBodyAPI->SelectLegacyBody(*NewBodyShapeState, static_cast<int>(*LegacyBodyTypeIndex));
		Impl->MHCBodyState = NewBodyShapeState;
	}
	else
	{
		FString BodyTypeName;
		UEnum::GetValueAsString(InBodyType).Split("::", nullptr, &BodyTypeName);
		UE_LOG(LogMetaHumanCoreTechLib, Warning, TEXT("failed to set legacy combined dna body type %s"), *BodyTypeName);
	}
}

EMetaHumanBodyType FMetaHumanCharacterBodyIdentity::FState::GetLegacyBodyType() const
{
	return Impl->LegacyBodyType;
}

bool FMetaHumanCharacterBodyIdentity::FState::FitToBodyDna(TSharedRef<class IDNAReader> InBodyDna, EMetaHumanCharacterBodyFitOptions InBodyFitOptions)
{
	check(Impl->MHCBodyState);

	TITAN_API_NAMESPACE::MetaHumanCreatorBodyAPI::FitToTargetOptions FitToTargetOptions;
	FitToTargetOptions.fitSkeleton = InBodyFitOptions != EMetaHumanCharacterBodyFitOptions::FitFromMeshToFixedSkeleton;
	bool bUseDnaSkeleton = InBodyFitOptions == EMetaHumanCharacterBodyFitOptions::FitFromMeshAndSkeleton;

	std::shared_ptr<TITAN_API_NAMESPACE::MetaHumanCreatorBodyAPI::State> NewBodyState = Impl->MHCBodyState->Clone();

	if (!Impl->MHCBodyAPI->FitToTarget(*NewBodyState, FitToTargetOptions, bUseDnaSkeleton, InBodyDna->Unwrap()))
	{
		return false;
	}

	Impl->MHCBodyState = NewBodyState;

	return true;
}

bool FMetaHumanCharacterBodyIdentity::FState::FitToTarget(const TArray<FVector3f>& InVertices, const TArray<FVector3f>& InComponentJointTranslations, EMetaHumanCharacterBodyFitOptions InBodyFitOptions)
{
	check(Impl->MHCBodyState);

	TITAN_API_NAMESPACE::MetaHumanCreatorBodyAPI::FitToTargetOptions FitToTargetOptions;
	FitToTargetOptions.fitSkeleton = InBodyFitOptions != EMetaHumanCharacterBodyFitOptions::FitFromMeshToFixedSkeleton;

	TArray<FVector3f> VerticesDNASpace;
	VerticesDNASpace.AddUninitialized(InVertices.Num());
	for (int32 I = 0; I < InVertices.Num(); ++I)
	{
		VerticesDNASpace[I] = FVector3f{ InVertices[I].X, InVertices[I].Z, InVertices[I].Y };
	}
	const Eigen::Map<const Eigen::Matrix<float, 3, -1>> VerticesEigen((const float*)VerticesDNASpace.GetData(), 3, VerticesDNASpace.Num());

	TArray<FVector3f> JointTranslationsDNASpace;
	// Fill joint translations if fitting from skeleton
	if (InBodyFitOptions == EMetaHumanCharacterBodyFitOptions::FitFromMeshAndSkeleton)
	{
		JointTranslationsDNASpace.AddUninitialized(InComponentJointTranslations.Num());
		for (int32 I = 0; I < InComponentJointTranslations.Num(); ++I)
		{
			JointTranslationsDNASpace[I] = FVector3f{ InComponentJointTranslations[I].X, InComponentJointTranslations[I].Z, InComponentJointTranslations[I].Y };
		}
	}
	const Eigen::Map<const Eigen::Matrix<float, 3, -1>> JointsEigen((const float*)JointTranslationsDNASpace.GetData(), 3, JointTranslationsDNASpace.Num());

	std::shared_ptr<TITAN_API_NAMESPACE::MetaHumanCreatorBodyAPI::State> NewBodyState = Impl->MHCBodyState->Clone();
	if (!Impl->MHCBodyAPI->FitToTarget(*NewBodyState, FitToTargetOptions, VerticesEigen, JointsEigen))
	{
		return false;
	}

	Impl->MHCBodyState = NewBodyState;

	return true;
}

bool FMetaHumanCharacterBodyIdentity::FState::Serialize(FSharedBuffer& OutArchive) const
{
	check(Impl->MHCBodyState);

	pma::ScopedPtr<dna::MemoryStream> MemStream = pma::makeScoped<dna::MemoryStream>();
	Impl->MHCBodyAPI->DumpState(*(Impl->MHCBodyState), MemStream.get());
	terse::BinaryOutputArchive<trio::BoundedIOStream> archive{MemStream.get()};
	archive(static_cast<uint8>(Impl->BodyType));
	archive(static_cast<uint8>(Impl->LegacyBodyType));

	MemStream->seek(0);

	FUniqueBuffer UniqueBuffer = FUniqueBuffer::Alloc(MemStream->size());
	MemStream->read((char*)UniqueBuffer.GetData(), MemStream->size());
	OutArchive = UniqueBuffer.MoveToShared();

	return true;
}

bool FMetaHumanCharacterBodyIdentity::FState::Deserialize(const FSharedBuffer& InArchive)
{
	check(Impl->MHCBodyState);

	if (!InArchive.IsNull())
	{
		pma::ScopedPtr<dna::MemoryStream> MemStream = pma::makeScoped<dna::MemoryStream>();
		MemStream->write((char*)InArchive.GetData(), InArchive.GetSize());
		MemStream->seek(0);

		std::shared_ptr<TITAN_API_NAMESPACE::MetaHumanCreatorBodyAPI::State> NewBodyShapeState = Impl->MHCBodyAPI->CreateState();
		if (Impl->MHCBodyAPI->RestoreState(MemStream.get(), NewBodyShapeState))
		{
			terse::BinaryInputArchive<trio::BoundedIOStream> archive{MemStream.get()};
			uint8 BodyType = 0;
			uint8 LegacyBodyType = 0;
			archive(BodyType);
			archive(LegacyBodyType);

			Impl->MHCBodyState = NewBodyShapeState;
			Impl->BodyType = static_cast<EMetaHumanCharacterBodySystem>(BodyType);
			Impl->LegacyBodyType = static_cast<EMetaHumanBodyType>(LegacyBodyType);

			if (Impl->BodyType == EMetaHumanCharacterBodySystem::Legacy)
			{
				SetLegacyBodyType(Impl->LegacyBodyType);
			}

			return true;
		}
	}

	return false;
}

TSharedRef<IDNAReader> FMetaHumanCharacterBodyIdentity::FState::StateToDna(dna::Reader* InDnaReader) const
{
	check(Impl->MHCBodyState);

	pma::ScopedPtr<dna::MemoryStream> OutputStream = pma::makeScoped<dna::MemoryStream>();
	pma::ScopedPtr<dna::BinaryStreamWriter> DnaWriter = pma::makeScoped<dna::BinaryStreamWriter>(OutputStream.get());
	DnaWriter.get()->setFrom(InDnaReader);

	Impl->MHCBodyAPI->StateToDna(*(Impl->MHCBodyState), DnaWriter.get());
	DnaWriter->write();

	pma::ScopedPtr<dna::BinaryStreamReader> StateDnaReader = pma::makeScoped<dna::BinaryStreamReader>(OutputStream.get());
	StateDnaReader->read();

	return MakeShared<FDNAReader<dna::BinaryStreamReader>>(StateDnaReader.release());
}

TSharedRef<IDNAReader> FMetaHumanCharacterBodyIdentity::FState::StateToDna(UDNAAsset* InBodyDna) const
{
	pma::ScopedPtr<dna::MemoryStream> MemoryStream = pma::makeScoped<dna::MemoryStream>();
	pma::ScopedPtr<dna::BinaryStreamWriter> DnaWriter = pma::makeScoped<dna::BinaryStreamWriter>(MemoryStream.get());

	DnaWriter->setFrom(InBodyDna->GetBehaviorReader()->Unwrap(), dna::DataLayer::All);
#if WITH_EDITORONLY_DATA
	DnaWriter->setFrom(InBodyDna->GetGeometryReader()->Unwrap(), dna::DataLayer::Geometry);
#endif
	DnaWriter->write();

	pma::ScopedPtr<dna::BinaryStreamReader> BinaryDnaReader = pma::makeScoped<dna::BinaryStreamReader>(MemoryStream.get());
	BinaryDnaReader->read();

	return StateToDna(BinaryDnaReader.get());
}

TArray<PhysicsBodyVolume> FMetaHumanCharacterBodyIdentity::FState::GetPhysicsBodyVolumes(const FName& InJointName) const
{
	TArray<PhysicsBodyVolume> OutPhysicsBodyVolumes;

	TArray<TArray<FVector3f>> BoneShapesVertexPositions;
	std::string jointName = TCHAR_TO_UTF8(*InJointName.ToString());
	BoneShapesVertexPositions.SetNum(Impl->MHCBodyAPI->NumPhysicsBodyVolumes(jointName));

	for (int VolumeIndex = 0; VolumeIndex < BoneShapesVertexPositions.Num(); VolumeIndex++)
	{
		Eigen::Vector3f BoundingBoxCenter;
		Eigen::Vector3f BoundingBoxExtents;
		Impl->MHCBodyAPI->GetPhysicsBodyBoundingBox(*Impl->MHCBodyState, jointName, VolumeIndex, BoundingBoxCenter, BoundingBoxExtents);

		// Extract transform and extents in UE coordinates
		PhysicsBodyVolume OutPhysicsVolume;
		OutPhysicsVolume.Center = {BoundingBoxCenter[0], BoundingBoxCenter[2], BoundingBoxCenter[1]};
		OutPhysicsVolume.Extent = {BoundingBoxExtents[0], BoundingBoxExtents[2], BoundingBoxExtents[1]};

		OutPhysicsBodyVolumes.Add(OutPhysicsVolume);
	}

	return OutPhysicsBodyVolumes;
}