// Copyright Epic Games, Inc. All Rights Reserved.

#include "Verification/VerifyMetaHumanSkeletalClothing.h"

#include "MetaHumanAssetReport.h"
#include "ProjectUtilities/MetaHumanAssetManager.h"

#include "Animation/Skeleton.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture2D.h"
#include "Misc/Paths.h"
#include "Misc/RuntimeErrors.h"

#define LOCTEXT_NAMESPACE "VerifyMetaHumanClothing"

void UVerifyMetaHumanSkeletalClothing::Verify_Implementation(const UObject* ToVerify, UMetaHumanAssetReport* Report, const FMetaHumansVerificationOptions& Options) const
{
	if (!ensureAsRuntimeWarning(ToVerify) || !ensureAsRuntimeWarning(Report))
	{
		return;
	}

	const UPackage* RootPackage = ToVerify->GetPackage();
	FString RootPath = FPaths::GetPath(RootPackage->GetName());


	const IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	FARFilter AssetFilter;
	TArray<FAssetData> Assets;
	AssetFilter.PackagePaths.Add(FName(RootPath));
	AssetFilter.bRecursivePaths = true;
	AssetFilter.ClassPaths.Add(USkeletalMesh::StaticClass()->GetClassPathName());
	AssetFilter.bRecursiveClasses = true;
	AssetRegistry.GetAssets(AssetFilter, Assets);

	FFormatNamedArguments Args;
	for (const auto& AssetData : Assets)
	{
		USkeletalMesh* SkelMesh = Cast<USkeletalMesh>(AssetData.GetSoftObjectPath().TryLoad());
		check(SkelMesh);
		Args.Add(TEXT("SkelMeshName"), FText::FromName(SkelMesh->GetFName()));

		// 2000 Missing face culling map - blocked pending discussion with tech artists

		// 2001 LODS Incomplete:
		if (SkelMesh->GetLODNum() < 3)
		{
			Report->AddError({FText::Format(LOCTEXT("MissingLods", "{SkelMeshName} does not have at least 4 levels of detail set up"), Args), SkelMesh});
		}

		// 2002 Contains correct skeleton
		if (USkeleton* TargetSkeleton = SkelMesh->GetSkeleton())
		{
			Args.Add(TEXT("SkeletonName"), FText::FromName(TargetSkeleton->GetFName()));
			if (!UMetaHumanAssetManager::IsMetaHumanBodyCompatibleSkeleton(TargetSkeleton))
			{
				Report->AddError({FText::Format(LOCTEXT("SkeletonMissmatch", "The Skeleton {SkeletonName} used by {SkelMeshName} is not compatible with the MetaHuman Body Skeleton"), Args), SkelMesh});
			}
		}
		else
		{
			Report->AddError({FText::Format(LOCTEXT("SkeletonMissing", "The SkelMesh {SkelMeshName} does not have a skeleton correctly set up"), Args), SkelMesh});
		}

		// 2003 Fixed or Parametric - not sure what this is testing

		// 2004-6 Contains appropriate vertex count
		if (SkelMesh->GetMeshDescription(0)->Vertices().Num() > 12500)
		{
			Report->AddWarning({FText::Format(LOCTEXT("VertexCountHigh", "{SkelMeshName} has more than 12500 vertices"), Args), SkelMesh});
		}

		// 2007 Is it using MetaHuman Clothing material (we don't have this finalized yet)

		// 2008 Missing Clothing Mask (mask to separate out sections for color changing)- this is not in the test asset separately yet, it's in the _mask texture


		// 2010 Has Materials
		if (!SkelMesh->GetMaterials().Num())
		{
			Report->AddError({FText::Format(LOCTEXT("MissingMaterials", "{SkelMeshName} has not got any Materials set up"), Args), SkelMesh});
		}
	}


	// 2009 Texture map resolution too high
	AssetFilter.ClassPaths = {UTexture2D::StaticClass()->GetClassPathName()};
	Assets.Reset();
	AssetRegistry.GetAssets(AssetFilter, Assets);
	for (const auto& AssetData : Assets)
	{
		static const int32 MaxDim = 4096;
		UTexture2D* Texture = Cast<UTexture2D>(AssetData.GetSoftObjectPath().TryLoad());
		check(Texture);
		Args.Add(TEXT("TextureName"), FText::FromName(Texture->GetFName()));

		if (Texture->GetSizeX() > MaxDim || Texture->GetSizeY() > MaxDim)
		{
			Args.Add(TEXT("MaxDim"), MaxDim);
			Args.Add(TEXT("SizeX"), Texture->GetSizeX());
			Args.Add(TEXT("SizeY"), Texture->GetSizeY());
			Report->AddWarning({FText::Format(LOCTEXT("TextureSizeHigh", "{TextureName} has a dimension greater than {MaxDim} ({SizeX} x {SizeY})"), Args), Texture});
		}
	}
}

#undef LOCTEXT_NAMESPACE
