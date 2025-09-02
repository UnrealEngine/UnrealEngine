// Copyright Epic Games, Inc. All Rights Reserved.

#include "NaniteAssemblyStaticMeshBuilder.h"
#include "NaniteAssemblyEditorUtilsModule.h"
#include "AssetToolsModule.h"
#include "PackageTools.h"
#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"

UNaniteAssemblyStaticMeshBuilder::UNaniteAssemblyStaticMeshBuilder(const FObjectInitializer& Initializer)
	: Super(Initializer)
{
}

UNaniteAssemblyStaticMeshBuilder* UNaniteAssemblyStaticMeshBuilder::BeginNewStaticMeshAssemblyBuild(
	const FNaniteAssemblyCreateNewParameters& Parameters
)
{
	FString DesiredPackageName = Parameters.TargetDirectory.Path / Parameters.AssetName;
	FString PackageName;
	FString AssetName;
	if (Parameters.bOverwriteExisting)
	{
		PackageName = UPackageTools::SanitizePackageName(DesiredPackageName);
		AssetName = FPaths::GetBaseFilename(PackageName);
	}
	else
	{
		static const FString Suffix = TEXT("");
		const FAssetToolsModule& AssetToolsModule = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools"));
		AssetToolsModule.Get().CreateUniqueAssetName(
			DesiredPackageName,
			Suffix,
			PackageName,
			AssetName
		);
	}

	UPackage* Package = CreatePackage(*PackageName);
	if (!Package)
	{
		UE_LOG(LogNaniteAssemblyBuilder, Error,
			TEXT("[BeginNewStaticMeshAssemblyBuild] Failed to create new package for Nanite Assembly asset: %s"),
			*PackageName);
		return nullptr;
	}

	Package->FullyLoad();

	// Create the new mesh
	UStaticMesh* TargetMesh = NewObject<UStaticMesh>(
		Package,
		FName(*AssetName),
		EObjectFlags::RF_Public | EObjectFlags::RF_Standalone
	);

	if (TargetMesh == nullptr)
	{
		UE_LOG(LogNaniteAssemblyBuilder, Error,
			TEXT("[BeginNewStaticMeshAssemblyBuild] Failed to create new Static Mesh for Nanite Assembly asset: %s"),
			*AssetName);
		return nullptr;
	}
	
	return BeginEditStaticMeshAssemblyBuild(TargetMesh);
}

UNaniteAssemblyStaticMeshBuilder* UNaniteAssemblyStaticMeshBuilder::BeginEditStaticMeshAssemblyBuild(UStaticMesh* TargetMesh)
{
	if (TargetMesh == nullptr)
	{
		UE_LOG(LogNaniteAssemblyBuilder, Error,
			TEXT("[BeginEditStaticMeshAssemblyBuild] Target Static Mesh is not valid."));
		return nullptr;
	}

	UNaniteAssemblyStaticMeshBuilder* Builder = NewObject<UNaniteAssemblyStaticMeshBuilder>();
	if (!Builder->BeginAssemblyBuild(TargetMesh))
	{
		return nullptr;
	}

	return Builder;
}

bool UNaniteAssemblyStaticMeshBuilder::BeginAssemblyBuild(UStaticMesh* InTargetMesh)
{
	check(InTargetMesh != nullptr);

	if (TargetMesh != nullptr)
	{
		UE_LOG(LogNaniteAssemblyBuilder, Error,
			TEXT("[BeginAssemblyBuild] Currently already building StaticMesh %s."),
			*TargetMesh->GetPathName());
		return false;
	}

	TargetMesh = InTargetMesh;

	// Add any materials on the target mesh to the default slot group
	for (const auto& Material : TargetMesh->GetStaticMaterials())
	{
		AddMaterialSlot(Material.MaterialInterface.Get(), 0, Material.MaterialSlotName);
	}

	return true;
}

bool UNaniteAssemblyStaticMeshBuilder::FinishAssemblyBuild(UStaticMesh*& OutStaticMesh)
{
	OutStaticMesh = TargetMesh;
	if (TargetMesh == nullptr)
	{
		UE_LOG(LogNaniteAssemblyBuilder, Display,
			TEXT("[FinishAssemblyBuild] Not currently building an assembly."));
		return false;
	}

	UStaticMesh::FCommitMeshDescriptionParams Params;
	Params.bMarkPackageDirty = true;
	if (!Builder.ApplyToStaticMesh(*TargetMesh, Params))
	{
		UE_LOG(LogNaniteAssemblyBuilder, Display,
			TEXT("[FinishAssemblyBuild] Assembly build failed. No assembly parts were added."),
			*TargetMesh->GetPathName());
		return false;
	}

	TargetMesh->GetNaniteSettings().bEnabled = true;
	TargetMesh->PostEditChange();
	
	TargetMesh = nullptr;
	Reset();

	return true;
}

void UNaniteAssemblyStaticMeshBuilder::AddAssemblyParts(
	const UStaticMesh* PartMesh,
	TArrayView<const FTransform> LocalTransforms,
	ENaniteAssemblyPartMaterialMerge MergeOption,
	int32 MaterialSlotGroup
)
{
	if (!ValidateCandidatePartMesh(PartMesh))
	{
		return;
	}

	auto [PartIndex, FirstNodeIndex, bNewPart] = AddParts(
		FSoftObjectPath(PartMesh),
		MaterialSlotGroup,
		LocalTransforms
	);

	if (bNewPart)
	{
		// We need to merge and remap this part mesh's materials
		int32 SourceMaterialIndex = 0;
		for (const auto& Material : PartMesh->GetStaticMaterials())
		{
			const FNaniteAssemblyDataBuilder::FMaterialSlot NewSlot(
				Material.MaterialInterface,
				Material.MaterialSlotName,
				MaterialSlotGroup
			);
			const int32 MaterialIndex = MergeMaterialSlot(SourceMaterialIndex, NewSlot, MergeOption);
			Builder.RemapPartMaterial(PartIndex, SourceMaterialIndex, MaterialIndex);

			++SourceMaterialIndex;
		}
	}
}

void UNaniteAssemblyStaticMeshBuilder::AddAssemblyPartsFromComponent(
	const UStaticMeshComponent* PartComponent,
	const FTransform& OriginTransform,
	const USceneComponent* OriginObject,
	ENaniteAssemblyPartMaterialMerge MergeOption,
	int32 MaterialSlotGroup
)
{
	UStaticMesh* PartMesh = PartComponent->GetStaticMesh();
	if (!ValidateCandidatePartMesh(PartMesh))
	{
		return;
	}

	TArray<FTransform, TInlineAllocator<1>> LocalTransforms;
	if (const UInstancedStaticMeshComponent* ISM = Cast<UInstancedStaticMeshComponent>(PartComponent))
	{
		for (int32 i = 0; i < ISM->GetInstanceCount(); ++i)
		{
			ISM->GetInstanceTransform(i, LocalTransforms.AddDefaulted_GetRef(), true);
		}
	}
	else
	{
		LocalTransforms.Add(PartComponent->GetComponentToWorld());
	}

	FTransform ParentTransform = OriginTransform;
	if (OriginObject)
	{
		ParentTransform *= OriginObject->GetComponentToWorld();
	}

	for (auto& Transform : LocalTransforms)
	{
		Transform.SetToRelativeTransform(ParentTransform);
	}

	auto [PartIndex, FirstNodeIndex, bNewPart] = AddParts(
		FSoftObjectPath(PartMesh),
		MaterialSlotGroup,
		LocalTransforms
	);

	if (bNewPart)
	{
		// We need to merge and remap this part mesh's materials, but use the component's overrides
		TArray<UMaterialInterface*> Materials = PartComponent->GetMaterials();
		TArray<FName> MaterialSlotNames = PartComponent->GetMaterialSlotNames();
		for (int32 SourceMaterialIndex = 0; SourceMaterialIndex < Materials.Num(); ++SourceMaterialIndex)
		{
			const FNaniteAssemblyDataBuilder::FMaterialSlot NewSlot(
				Materials[SourceMaterialIndex],
				MaterialSlotNames[SourceMaterialIndex],
				MaterialSlotGroup
			);
			const int32 MaterialIndex = MergeMaterialSlot(SourceMaterialIndex, NewSlot, MergeOption);
			Builder.RemapPartMaterial(PartIndex, SourceMaterialIndex, MaterialIndex);
		}
	}
}

bool UNaniteAssemblyStaticMeshBuilder::ValidateCandidatePartMesh(const UStaticMesh* PartMesh)
{
	if (TargetMesh == nullptr)
	{
		UE_LOG(LogNaniteAssemblyBuilder, Display,
			TEXT("[AddAssemblyParts] Not currently building an assembly."));
		return false;
	}	

	if (PartMesh == nullptr)
	{
		UE_LOG(LogNaniteAssemblyBuilder, Error,
			TEXT("[AddAssemblyParts] Part mesh is not valid."));
		return false;
	}

	if (PartMesh == TargetMesh)
	{
		UE_LOG(LogNaniteAssemblyBuilder, Error,
			TEXT("[AddAssemblyParts] Adding target mesh as a part not supported."));
		return false;
	}

	if (PartMesh->IsNaniteAssembly())
	{
		UE_LOG(LogNaniteAssemblyBuilder, Error,
			TEXT("[AddAssemblyParts] Adding Nanite Assembly mesh as a part not currently supported. Part Mesh: %s"),
			*PartMesh->GetPathName());
		return false;
	}

	return true;
}