// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkeletalMeshTool/SkeletalMeshToolInternal.h"

#include "MetaHumanTechEditToolsLog.h"
#include "MetaHumanSkeletalMeshUtils.h"
#include "MetaHumanCommonDataUtils.h"

#include "Animation/Skeleton.h"
#include "DNA.h"
#include "DNAUtils.h"
#include "DNAReader.h"
#include "Engine/SkeletalMesh.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "UObject/Package.h"

namespace UE::MetaHuman::Construction
{
	// ------------------------------------------------------------------------
	// Identity models retain archetype DNA readers for later operations.
	// ------------------------------------------------------------------------
	FIdentityModels CreateIdentityModels(const FIdentityModelInitParams& InParams)
	{
		FIdentityModels IdentityModels;

		UDNA* FaceArchetypeDNA = ReadDNAAssetFromFile(InParams.FaceArchetypeDnaPath, GetTransientPackage());
		check(FaceArchetypeDNA);
		IdentityModels.FaceArchetypeDna = FaceArchetypeDNA->GetDNAReader();

		IdentityModels.Face = MakeShared<FMetaHumanCharacterIdentity>();
		const bool bFaceInitialized = IdentityModels.Face->Init(
			InParams.FaceModelPath,
			InParams.CombinedBodyDnaPath,
			FaceArchetypeDNA->GetDNAReader()->Unwrap(),
			InParams.HeadOrientation);
		check(bFaceInitialized);

		IdentityModels.Body = MakeShared<FMetaHumanCharacterBodyIdentity>();
		const bool bBodyInitialized = IdentityModels.Body->Init(
			InParams.BodyModelPath,
			InParams.LegacyBodiesPath,
			IdentityModels.Face);
		check(bBodyInitialized);

		if (!InParams.BodyArchetypeDnaPath.IsEmpty())
		{
			if (UDNA* BodyArchetypeDNA = ReadDNAAssetFromFile(InParams.BodyArchetypeDnaPath, GetTransientPackage()))
			{
				IdentityModels.BodyArchetypeDna = BodyArchetypeDNA->GetDNAReader();
			}
		}
		if (!InParams.CombinedBodyDnaPath.IsEmpty())
		{
			if (UDNA* CombinedArchetypeDNA = ReadDNAAssetFromFile(InParams.CombinedBodyDnaPath, GetTransientPackage()))
			{
				IdentityModels.CombinedArchetypeDna = CombinedArchetypeDNA->GetDNAReader();
			}
		}

		IdentityModels.HeadFitPartMeshIndices = InParams.HeadFitPartMeshIndices;

		return IdentityModels;
	}

	// ------------------------------------------------------------------------
	// Mesh creation from DNA. Neither these functions nor their tool wrappers broadcast mesh updates.
	// ------------------------------------------------------------------------
	USkeletalMesh* CreateFaceMeshFromDna(USkeleton* InSkeleton, TNotNull<UObject*> InOuter, const TSharedPtr<IDNAReader>& InDNAReader)
	{
		const FName FaceMeshName = MakeUniqueObjectName(InOuter, USkeletalMesh::StaticClass(), TEXT("FaceMesh"), EUniqueObjectNameOptions::GloballyUnique);
		const FString FullPackagePath = InOuter->GetPackage()->GetName();

		USkeletalMesh* CreatedFaceMesh = FMetaHumanSkeletalMeshUtils::GetSkeletalMeshAssetFromDNA(
			InDNAReader, FullPackagePath, FaceMeshName.ToString(), InSkeleton);

		if (CreatedFaceMesh)
		{
			FMetaHumanSkeletalMeshUtils::PopulateSkelMeshData(CreatedFaceMesh, InDNAReader, true /*bIsFaceMesh*/);
		}
		else
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to generate Face Skeletal Mesh from DNA. If PIE is running stop PIE and try again, otherwise check log for details.");
		}

		return CreatedFaceMesh;
	}

	USkeletalMesh* CreateBodyMeshFromDna(USkeleton* InSkeleton, TNotNull<UObject*> InOuter, const TSharedPtr<IDNAReader>& InDNAReader)
	{
		const FName BodyMeshName = MakeUniqueObjectName(InOuter, USkeletalMesh::StaticClass(), TEXT("BodyMesh"), EUniqueObjectNameOptions::GloballyUnique);
		const FString FullPackagePath = InOuter->GetPackage()->GetName();

		USkeletalMesh* CreatedBodyMesh = FMetaHumanSkeletalMeshUtils::GetSkeletalMeshAssetFromDNA(
			InDNAReader, FullPackagePath, BodyMeshName.ToString(), InSkeleton);

		if (CreatedBodyMesh)
		{
			FMetaHumanSkeletalMeshUtils::PopulateSkelMeshData(CreatedBodyMesh, InDNAReader, false /*bIsFaceMesh*/);
		}
		else
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to generate Body Skeletal Mesh from DNA");
		}

		return CreatedBodyMesh;
	}

	// ------------------------------------------------------------------------
	// Working-mesh construction.
	// ------------------------------------------------------------------------
	FName MakeGeneratedDNAName(const FString& InPrefix, const TCHAR* InPart)
	{
		return InPrefix.IsEmpty() ? FName(NAME_None) : FName(FString::Printf(TEXT("DNA_%s_%s"), *InPrefix, InPart));
	}

	USkeletalMesh* GenerateFaceSKMFromStateDNAOrArchetype(const FEditState& InState, const FCreationParams& InParams)
	{
		const FName FaceMeshName = MakeUniqueObjectName(InParams.OuterForGeneratedAssets, USkeletalMesh::StaticClass(), TEXT("FaceMesh"), EUniqueObjectNameOptions::GloballyUnique);
		USkeletalMesh* FaceMesh = nullptr;
		bool bFaceMeshCreatedFromDNA = false;
		if (InState.bHasFaceDNA)
		{
			TArray<uint8> FaceDNABuffer = InState.FaceDNABuffer;
			TSharedPtr<IDNAReader> FaceDNAReader = ReadDNAFromBuffer(&FaceDNABuffer);
			if (FaceDNAReader.IsValid() && FaceDNAReader->GetBlendShapeChannelCount() > 0)
			{
				const FString FullPackagePath = InParams.OuterForGeneratedAssets->GetPackage()->GetName();
				FaceMesh = FMetaHumanSkeletalMeshUtils::GetSkeletalMeshAssetFromDNA(FaceDNAReader, FullPackagePath, FaceMeshName.ToString(), InParams.FaceSkeleton);
				if (FaceMesh)
				{
					FMetaHumanSkeletalMeshUtils::PopulateSkelMeshData(FaceMesh, FaceDNAReader, true /*bIsFaceMesh*/);
					bFaceMeshCreatedFromDNA = true;
				}
				else
				{
					UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to generate Face Skeletal Mesh from DNA. If PIE is running stop PIE and try again, otherwise check log for details.");
				}
			}
		}

		if (!bFaceMeshCreatedFromDNA)
		{
			if (InParams.bCreateMeshFromDNA && InParams.bBuildArchetypeMeshesFromDna)
			{
				TSharedPtr<IDNAReader> ArchetypeDnaReader = nullptr;
				USkeletalMesh* ArchetypeMesh = FMetaHumanSkeletalMeshUtils::CreateArchetypeSkelMeshFromDNA(EMetaHumanImportDNAType::Face, ArchetypeDnaReader, InParams.FaceSkeleton);
				if (ArchetypeMesh)
				{
					FMetaHumanSkeletalMeshUtils::PopulateSkelMeshData(ArchetypeMesh, ArchetypeDnaReader, true /*bIsFaceMesh*/);
					FaceMesh = DuplicateObject(ArchetypeMesh, InParams.OuterForGeneratedAssets, FaceMeshName);
				}
				else
				{
					UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to load the face archetype DNA file from plugin content");
				}
			}
			else
			{
				FaceMesh = DuplicateObject(Cast<USkeletalMesh>(InParams.FaceArchetypeMeshAsset.TryLoad()), InParams.OuterForGeneratedAssets, FaceMeshName);
			}

			if (FaceMesh)
			{
				FMetaHumanSkeletalMeshUtils::DuplicateDNAIntoMesh(FaceMesh, MakeGeneratedDNAName(InParams.GeneratedAssetNamePrefix, TEXT("Face")));
			}
		}

		if (!FaceMesh)
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to generate Face Skeletal Mesh");
		}
		return FaceMesh;
	}

	USkeletalMesh* GenerateBodySKMFromStateDNAOrArchetype(const FEditState& InState, const FCreationParams& InParams)
	{
		const FName BodyMeshName = MakeUniqueObjectName(InParams.OuterForGeneratedAssets, USkeletalMesh::StaticClass(), TEXT("BodyMesh"), EUniqueObjectNameOptions::GloballyUnique);
		USkeletalMesh* BodyMesh = nullptr;
		bool bBodyMeshCreatedFromDNA = false;
		if (InState.bHasBodyDNA)
		{
			TArray<uint8> BodyDNABuffer = InState.BodyDNABuffer;
			if (TSharedPtr<IDNAReader> BodyDNAReader = ReadDNAFromBuffer(&BodyDNABuffer); BodyDNAReader.IsValid())
			{
				const FString FullPackagePath = InParams.OuterForGeneratedAssets->GetPackage()->GetName();
				BodyMesh = FMetaHumanSkeletalMeshUtils::GetSkeletalMeshAssetFromDNA(BodyDNAReader, FullPackagePath, BodyMeshName.ToString(), InParams.BodySkeleton);
				if (BodyMesh)
				{
					FMetaHumanSkeletalMeshUtils::PopulateSkelMeshData(BodyMesh, BodyDNAReader, false /*bIsFaceMesh*/);
					bBodyMeshCreatedFromDNA = true;
				}
				else
				{
					UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to generate Body Skeletal Mesh from DNA");
				}
			}
		}

		if (!bBodyMeshCreatedFromDNA)
		{
			if (InParams.bCreateMeshFromDNA && InParams.bBuildArchetypeMeshesFromDna)
			{
				TSharedPtr<IDNAReader> ArchetypeDnaReader = nullptr;
				USkeletalMesh* ArchetypeMesh = FMetaHumanSkeletalMeshUtils::CreateArchetypeSkelMeshFromDNA(EMetaHumanImportDNAType::Body, ArchetypeDnaReader, InParams.BodySkeleton);
				if (ArchetypeMesh)
				{
					FMetaHumanSkeletalMeshUtils::PopulateSkelMeshData(ArchetypeMesh, ArchetypeDnaReader, false /*bIsFaceMesh*/);
					BodyMesh = DuplicateObject(ArchetypeMesh, InParams.OuterForGeneratedAssets, BodyMeshName);
				}
				else
				{
					UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to load the body archetype DNA file from plugin content");
				}
			}
			else
			{
				BodyMesh = DuplicateObject(Cast<USkeletalMesh>(InParams.BodyArchetypeMeshAsset.TryLoad()), InParams.OuterForGeneratedAssets, BodyMeshName);
			}

			if (BodyMesh)
			{
				FMetaHumanSkeletalMeshUtils::DuplicateDNAIntoMesh(BodyMesh, MakeGeneratedDNAName(InParams.GeneratedAssetNamePrefix, TEXT("Body")));
			}
		}

		if (!BodyMesh)
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to generate Body Skeletal Mesh");
		}

		return BodyMesh;
	}

	// ------------------------------------------------------------------------
	// Physics asset construction.
	// ------------------------------------------------------------------------
	UPhysicsAsset* CreatePhysicsAssetForCharacter(TNotNull<UPhysicsAsset*> InArchetype, const FString& InCharacterName, TNotNull<UObject*> InOuter, const FBodyState& InBodyState)
	{
		const FString CandidateName = FString::Format(TEXT("{0}_Physics"), { InCharacterName });
		const FName AssetName = MakeUniqueObjectName(InOuter, UPhysicsAsset::StaticClass(), FName{ CandidateName }, EUniqueObjectNameOptions::GloballyUnique);

		UPhysicsAsset* PhysicsAsset = DuplicateObject(static_cast<UPhysicsAsset*>(InArchetype), InOuter, AssetName);
        if (!PhysicsAsset)
        {
            UE_LOGF(LogMetaHumanTechEditTools, Error, "Failed to duplicate physics asset for character '%ls'.", *InCharacterName);
            return nullptr;
        }

		MeshOps::UpdatePhysicsAssetFromBodyState(TNotNull<UPhysicsAsset*>(PhysicsAsset), InBodyState);
		return PhysicsAsset;
	}
}
