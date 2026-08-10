// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkeletalMeshTool/SkeletalMeshToolInternal.h"

#include "MetaHumanTechMeshEditorToolsLog.h"
#include "MetaHumanSkeletalMeshUtils.h"
#include "MetaHumanCommonDataUtils.h"

#include "DNA.h"
#include "DNAUtils.h"
#include "DNAReader.h"
#include "Engine/SkeletalMesh.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "UObject/Package.h"

namespace UE::MetaHuman::Construction
{
	// ------------------------------------------------------------------------
	// Identity models. Archetype DNA readers travel with the result so later operations use the same readers.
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

		return IdentityModels;
	}

	// ------------------------------------------------------------------------
	// Static mesh-from-DNA creation. These functions do not broadcast mesh updates; the UCLASS wrappers
	// call them without broadcasting mesh-update delegates.
	// ------------------------------------------------------------------------
	USkeletalMesh* CreateFaceMeshFromDna(const FSoftObjectPath& InSkeleton, UObject* InOuter, const TSharedPtr<IDNAReader>& InDNAReader)
	{
		const FName FaceMeshName = MakeUniqueObjectName(InOuter, USkeletalMesh::StaticClass(), TEXT("FaceMesh"), EUniqueObjectNameOptions::GloballyUnique);
		const FString FullPackagePath = InOuter->GetPackage()->GetName();

		USkeletalMesh* CreatedFaceMesh = FMetaHumanSkeletalMeshUtils::GetSkeletalMeshAssetFromDNA(
			InDNAReader, FullPackagePath, FaceMeshName.ToString(), TSoftObjectPtr<USkeleton>(InSkeleton));

		if (CreatedFaceMesh)
		{
			FMetaHumanSkeletalMeshUtils::PopulateSkelMeshData(CreatedFaceMesh, InDNAReader, true /*bIsFaceMesh*/);
		}
		else
		{
			UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Failed to generate Face Skeletal Mesh from DNA. If PIE is running stop PIE and try again, otherwise check log for details."));
		}

		return CreatedFaceMesh;
	}

	USkeletalMesh* CreateBodyMeshFromDna(const FSoftObjectPath& InSkeleton, UObject* InOuter, const TSharedPtr<IDNAReader>& InDNAReader)
	{
		const FName BodyMeshName = MakeUniqueObjectName(InOuter, USkeletalMesh::StaticClass(), TEXT("BodyMesh"), EUniqueObjectNameOptions::GloballyUnique);
		const FString FullPackagePath = InOuter->GetPackage()->GetName();

		USkeletalMesh* CreatedBodyMesh = FMetaHumanSkeletalMeshUtils::GetSkeletalMeshAssetFromDNA(
			InDNAReader, FullPackagePath, BodyMeshName.ToString(), TSoftObjectPtr<USkeleton>(InSkeleton));

		if (CreatedBodyMesh)
		{
			FMetaHumanSkeletalMeshUtils::PopulateSkelMeshData(CreatedBodyMesh, InDNAReader, false /*bIsFaceMesh*/);
		}
		else
		{
			UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Failed to generate Body Skeletal Mesh from DNA"));
		}

		return CreatedBodyMesh;
	}

	// ------------------------------------------------------------------------
	// Working-mesh construction.
	// ------------------------------------------------------------------------
	void GetFaceAndBodySkeletalMeshes(const FEditState& InState, const FCreationParams& InParams, USkeletalMesh*& OutFaceMesh, USkeletalMesh*& OutBodyMesh)
	{
		const FName FaceMeshName = MakeUniqueObjectName(InParams.OuterForGeneratedAssets, USkeletalMesh::StaticClass(), TEXT("FaceMesh"), EUniqueObjectNameOptions::GloballyUnique);
		const FName BodyMeshName = MakeUniqueObjectName(InParams.OuterForGeneratedAssets, USkeletalMesh::StaticClass(), TEXT("BodyMesh"), EUniqueObjectNameOptions::GloballyUnique);
		bool bFaceMeshCreatedFromDNA = false;
		bool bBodyMeshCreatedFromDNA = false;

		// Re-create the face mesh from DNA if blendshapes are present.
		if (InState.bHasFaceDNA)
		{
			TArray<uint8> FaceDNABuffer = InState.FaceDNABuffer;
			TSharedPtr<IDNAReader> FaceDNAReader = ReadDNAFromBuffer(&FaceDNABuffer);

			if (FaceDNAReader.IsValid() && FaceDNAReader->GetBlendShapeChannelCount() > 0)
			{
				FString FullPackagePath = InParams.OuterForGeneratedAssets->GetPackage()->GetName();
				OutFaceMesh = FMetaHumanSkeletalMeshUtils::GetSkeletalMeshAssetFromDNA(FaceDNAReader, FullPackagePath, FaceMeshName.ToString(), TSoftObjectPtr<USkeleton>(InParams.FaceSkeleton));
				if (OutFaceMesh)
				{
					FMetaHumanSkeletalMeshUtils::PopulateSkelMeshData(OutFaceMesh, FaceDNAReader, true /*bIsFaceMesh*/);
					bFaceMeshCreatedFromDNA = true;
				}
				else
				{
					UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Failed to generate Face Skeletal Mesh from DNA. If PIE is running stop PIE and try again, otherwise check log for details."));
				}
			}
		}

		// Re-create the body mesh from DNA if it's a fixed body type.
		if (InState.bFixedBodyType && InState.bHasBodyDNA)
		{
			TArray<uint8> BodyDNABuffer = InState.BodyDNABuffer;
			if (TSharedPtr<IDNAReader> BodyDNAReader = ReadDNAFromBuffer(&BodyDNABuffer); BodyDNAReader.IsValid())
			{
				FString FullPackagePath = InParams.OuterForGeneratedAssets->GetPackage()->GetName();
				OutBodyMesh = FMetaHumanSkeletalMeshUtils::GetSkeletalMeshAssetFromDNA(BodyDNAReader, FullPackagePath, BodyMeshName.ToString(), TSoftObjectPtr<USkeleton>(InParams.BodySkeleton));
				if (OutBodyMesh)
				{
					FMetaHumanSkeletalMeshUtils::PopulateSkelMeshData(OutBodyMesh, BodyDNAReader, false /*bIsFaceMesh*/);
					bBodyMeshCreatedFromDNA = true;
				}
				else
				{
					UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Failed to generate Body Skeletal Mesh from DNA"));
				}
			}
		}

		if (!bFaceMeshCreatedFromDNA)
		{
			if (InParams.bCreateMeshFromDNA && InParams.bBuildArchetypeMeshesFromDna)
			{
				TSharedPtr<IDNAReader> ArchetypeDnaReader = nullptr;
				USkeletalMesh* ArchetypeMesh = FMetaHumanSkeletalMeshUtils::CreateArchetypeSkelMeshFromDNA(EMetaHumanImportDNAType::Face, ArchetypeDnaReader, TSoftObjectPtr<USkeleton>(InParams.FaceSkeleton));
				if (ArchetypeMesh)
				{
					FMetaHumanSkeletalMeshUtils::PopulateSkelMeshData(ArchetypeMesh, ArchetypeDnaReader, true /*bIsFaceMesh*/);
					OutFaceMesh = DuplicateObject(ArchetypeMesh, InParams.OuterForGeneratedAssets, FaceMeshName);
				}
				else
				{
					UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Failed to load the face archetype DNA file from plugin content"));
				}
			}
			else
			{
				OutFaceMesh = DuplicateObject(Cast<USkeletalMesh>(InParams.FaceArchetypeMeshAsset.TryLoad()), InParams.OuterForGeneratedAssets, FaceMeshName);
			}
		}

		if (!bBodyMeshCreatedFromDNA)
		{
			if (InParams.bCreateMeshFromDNA && InParams.bBuildArchetypeMeshesFromDna)
			{
				TSharedPtr<IDNAReader> ArchetypeDnaReader = nullptr;
				USkeletalMesh* ArchetypeMesh = FMetaHumanSkeletalMeshUtils::CreateArchetypeSkelMeshFromDNA(EMetaHumanImportDNAType::Body, ArchetypeDnaReader, TSoftObjectPtr<USkeleton>(InParams.BodySkeleton));
				if (ArchetypeMesh)
				{
					FMetaHumanSkeletalMeshUtils::PopulateSkelMeshData(ArchetypeMesh, ArchetypeDnaReader, false /*bIsFaceMesh*/);
					OutBodyMesh = DuplicateObject(ArchetypeMesh, InParams.OuterForGeneratedAssets, BodyMeshName);
				}
				else
				{
					UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Failed to load the body archetype DNA file from plugin content"));
				}
			}
			else
			{
				OutBodyMesh = DuplicateObject(Cast<USkeletalMesh>(InParams.BodyArchetypeMeshAsset.TryLoad()), InParams.OuterForGeneratedAssets, BodyMeshName);
			}
		}

		check(OutFaceMesh && OutBodyMesh);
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
            UE_LOG(LogMetaHumanTechMeshEditorTools, Error, TEXT("Failed to duplicate physics asset for character '%s'."), *InCharacterName);
            return nullptr;
        }

		MeshOps::UpdatePhysicsAssetFromBodyState(TNotNull<UPhysicsAsset*>(PhysicsAsset), InBodyState);
		return PhysicsAsset;
	}
}
