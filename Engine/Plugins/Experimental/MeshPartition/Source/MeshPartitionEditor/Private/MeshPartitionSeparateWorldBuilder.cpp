// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionSeparateWorldBuilder.h"
#include "MeshPartition.h"
#include "MeshPartitionEditorModule.h"
#include "MeshPartitionEditorSubsystem.h"
#include "MeshPartitionCompiledSection.h"
#include "MeshPartitionEditorComponent.h"
#include "MeshPartitionModifierComponent.h"
#include "MeshPartitionDescriptorCache.h"
#include "WorldPartition/WorldPartitionSubsystem.h"
#include "WorldPartition/WorldPartitionHandle.h"
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/WorldPartitionHelpers.h"
#include "MeshPartitionWorldPartitionHelpers.h"
#include "EditorWorldUtils.h"
#include "EngineUtils.h"
#include "MaterialCache/MaterialCache.h"
#include "UObject/Package.h"

namespace UE::MeshPartition
{
void FSeparateWorldBuilder::InitializeToBuildOutOfWorldPackage(const FString& InWorldPackageName)
{
	// unload existing world if necessary
	if (World != nullptr)
	{
		FString ExistingWorldPackageName = World->GetPackage()->GetPathName();
		if (ExistingWorldPackageName != InWorldPackageName)
		{
			UE_LOG(LogMegaMeshEditor, Verbose, TEXT("InitializeToBuildOutOfWorldPackage: Changing Worlds '%s' ==> '%s'"), *ExistingWorldPackageName, *InWorldPackageName);

			// delete existing world
			World->MarkObjectsPendingKill();
			World->DestroyWorld(false);
			World->RemoveFromRoot();
			World = nullptr;

			// ensure it will be garbage collected when we are done...
			// TODO: we might want to run our own GC as by default GC only runs at PIE transition / save / load in editor
			check(!BuilderPackage->HasAllFlags(EObjectFlags::RF_MarkAsRootSet));
		}
		else
		{
			UE_LOG(LogMegaMeshEditor, Verbose, TEXT("InitializeToBuildOutOfWorldPackage: Using Existing World '%s' == '%s'"), *ExistingWorldPackageName, *InWorldPackageName);
		}
	}
	else
	{
		UE_LOG(LogMegaMeshEditor, Verbose, TEXT("InitializeToBuildOutOfWorldPackage: Loading New World '%s'"), *InWorldPackageName);
	}

	if (BuilderPackage == nullptr)
	{
		BuilderPackage = CreatePackage(TEXT("/Temp/MeshPartitionBuilderPackage"));
	}
	ensure(BuilderPackage);

	if (World == nullptr)
	{
		const TCHAR* LongPackageName = *InWorldPackageName;
		ELoadFlags LoadFlags = (ELoadFlags)
				( ELoadFlags::LOAD_None
				| ELoadFlags::LOAD_NoWarn
				| ELoadFlags::LOAD_EditorOnly
				| ELoadFlags::LOAD_DisableCompileOnLoad);
		FArchive* ReaderArchive = nullptr;
		FLinkerInstancingContext* LinkerInstancingContext = nullptr;
		UPackage* MapPackage = LoadPackage(BuilderPackage, LongPackageName, LoadFlags, ReaderArchive, LinkerInstancingContext);
		check(MapPackage);

		World = UWorld::FindWorldInPackage(MapPackage);
		check(!World->IsPlayInEditor());
	}
	ensure(World);
}

void FSeparateWorldBuilder::BuildCompiledSectionMesh(MeshPartition::ACompiledSection* CompiledSection, FName BuildVariantName)
{
	// NOTE: the compiled section is the actor we need to build the mesh for
	// however, the compiled section does NOT belong to our World (our World is a temp world loaded just for building)
	check(CompiledSection);
	UWorld* CompiledSectionWorld = CompiledSection->GetWorld();

	MeshPartition::FCompiledSectionBuildInfo BuildInfo = CompiledSection->GetBuildInfo();

	// Get the mesh partition definition.  Note that the compiled section is in a streaming cell, and it's parent mesh partition may not be loaded
	// So instead we make sure to grab the definition from the path stored on the buildinfo
	FSoftObjectPath MeshPartitionDefinitionPath(BuildInfo.MegaMeshDefinitionPath);
	TSoftObjectPtr<UMeshPartitionDefinition> MeshPartitionDefinition(MeshPartitionDefinitionPath);
	UMeshPartitionDefinition* Definition = MeshPartitionDefinition.Get();
	if (Definition == nullptr)
	{
		Definition = UMeshPartitionDefinition::StaticClass()->GetDefaultObject<UMeshPartitionDefinition>();
	}

	const MeshPartition::FCompiledSectionBuildVariant& BuildVariant = Definition->GetCompiledSectionBuildVariantByName(BuildVariantName);

	if (MeshPartition::FMeshBuilder* Builder = UMeshPartitionEditorSubsystem::GetMeshBuilder())
	{
		MeshPartition::FModifierDescriptorCache* DescriptorCache = UMeshPartitionEditorSubsystem::GetDescriptorCache();
		check(DescriptorCache);

		// We search by GUID because the path can be modified by PIE
		TSharedPtr<const MeshPartition::FCachedDescriptors> Descriptors = DescriptorCache->GetCachedDescriptorsByGuid(BuildInfo.MegaMeshGUID);

		FSoftObjectPath MeshPartitionActorPath = Descriptors->GetMeshPartitionPath();

		// build the section group that corresponds to these base modifiers (after first fixing the PIE path names..)
		MeshPartition::EditorUtils::FPIEPathFixer& PIEPathFixer = UMeshPartitionEditorSubsystem::GetPIEPathFixer();
		for (FSoftObjectPath& ModifierPath : BuildInfo.BaseModifierPaths)
		{
			PIEPathFixer.FixInPlace(ModifierPath);
		}
		MeshPartition::FModifierGroup ModifierGroup = Descriptors->BuildModifierGroupForBaseModifierPaths(BuildInfo.BaseModifierPaths);

		// find the mesh partition actor by GUID (NOTE: we can't find it by path, unless we use the PIE world path, otherwise it will get the mesh partition actor in the main editor world)
		FGuid MeshPartitionActorGUID = Descriptors->GetMeshPartitionGUID();
		const AMeshPartition* MeshPartitionActor = nullptr;
		for (AMeshPartition* MeshPartition : TActorRange<AMeshPartition>(CompiledSectionWorld))
		{
			if (MeshPartition && (MeshPartition->GetActorGuid() == MeshPartitionActorGUID))
			{
				MeshPartitionActor = MeshPartition;
				break;
			}
		}

		if (MeshPartitionActor == nullptr)
		{
			UE_LOG(LogMegaMeshEditor, Warning, TEXT("Failed to build compiled section: could not find parent MeshPartition actor %s in World %s"), *MeshPartitionActorGUID.ToString(), *CompiledSectionWorld->GetName());
			return;
		}

		UMeshPartitionEditorComponent* MeshPartitionEditorComponent = Cast<UMeshPartitionEditorComponent>(MeshPartitionActor->GetMeshPartitionComponent());
		check(MeshPartitionEditorComponent);
		check(MeshPartitionEditorComponent->GetWorld() == CompiledSectionWorld);

		auto OnActorLoaded = [](AActor* Actor, bool bIsInLevelInstance)
			{
				// In the commandlet build path we just record the actor refs to ensure they are not GCed while we are working.
				// As this path is synchronous currently, it's not necessary,
			};

		auto OnModifierLoaded = [](MeshPartition::UModifierComponent* Modifier, bool bIsInLevelInstance)
			{
				Modifier->InitializeModifier();
			};

		TSet<FWorldPartitionReference> ActorRefs;
		WorldPartitionHelpers::LoadAllRelevantMegaMeshActors(ModifierGroup, MeshPartitionActor, ActorRefs, OnActorLoaded, OnModifierLoaded);

		FGuid GroupHash = ModifierGroup.UpdateAndComputeModifierGroupHash();
		BuildInfo.ModifiersHash = GroupHash;

		MeshPartition::FBuilderSettings BuilderSettings;
		{
			BuilderSettings.BuildType = MeshPartition::EBuildType::CompiledSection;
			BuilderSettings.Transform = FTransform::Identity;
			
			// Fill out modifiers to process
			static bool bFillModifiersToProcess = true;
			BuilderSettings.ModifiersToProcess.Empty();
			
			if (bFillModifiersToProcess)
			{
				ModifierGroup.ForAllModifiers([&BuilderSettings](MeshPartition::UModifierComponent* ModifierComponent)
				{
					if (ensure(ModifierComponent != nullptr))
					{
						BuilderSettings.ModifiersToProcess.Add(ModifierComponent);
					}

					return true;
				});
			}

			BuilderSettings.TypePriorities = Definition->GetModifierTypePriorities();
			// BuilderSettings.FilterBounds = ;				// optional bounds
			// BuilderSettings.ModifierFilter = ...;		// Optional filter function for the list of modifiers to process.
			BuilderSettings.MaxSectionComplexity = BuildVariant.MaxSectionComplexity;
			BuilderSettings.bRecomputeNormals = false;
			BuilderSettings.bRecomputeTangents = false;		// not yet supported
			BuilderSettings.bCacheResult = true;
			BuilderSettings.bBuildSpatial = false;
			BuilderSettings.bAllowDDCRead = true;			// Should builds with these settings be allowed to use the DDC cache to avoid processing.
			BuilderSettings.bAllowDDCWrite = true;			// Should builds produced with these settings be allowed to store their results in DDC.
			BuilderSettings.TexcoordGenerationOptions = FChannelCollectionUVLayoutOptions::GetFromDefinition(Definition);
			// Choose the higher quality layout method for compiled sections
			BuilderSettings.TexcoordGenerationOptions->UVLayoutMethod = EChannelCollectionUVLayoutMethod::ReferenceBoxProject;

			MeshPartition::FBuilderSettings::FChannelRenderSettings ChannelRenderSettings;
			ChannelRenderSettings.ChannelMap = Definition->GetChannelMap();
			ChannelRenderSettings.TexelSize = Definition->GetChannelTexelSize();
			BuilderSettings.ChannelRenderSettings.Emplace(MoveTemp(ChannelRenderSettings));
		}

		const bool bAllowDDC = false;
		MeshPartition::FBuildTaskHandle TaskHandle = Builder->Build(BuilderSettings, ModifierGroup, bAllowDDC);

		//TaskHandles.Add(TaskHandle);
		TaskHandle.Wait();
		check(TaskHandle.IsCompleted());

		TSharedPtr<const MeshPartition::FSectionChannels> SectionChannel = TaskHandle.GetTask()->GetSectionChannels();

		const bool bUseStaticMobility = true;
		CompiledSection = MeshPartitionEditorComponent->PrepareMegaMeshCompiledSection(BuildInfo, BuildVariant, CompiledSection, bUseStaticMobility);

		CompiledSection->SetChannelTexture(SectionChannel->Texture.Get());
		CompiledSection->SetChannelTexcoordDesc(SectionChannel->TexcoordMetrics);
		CompiledSection->SetChannelTable(SectionChannel->Table);
		
		if (SectionChannel->Domain.AreaUV > 0)
		{
			CompiledSection->SetMaterialCacheTileCount(GetMaterialCacheTileCount(
				SectionChannel->Domain.Area3D / SectionChannel->Domain.AreaUV,
				Definition->GetMaterialCacheTexelSize()
			));
		
			CompiledSection->RecreateMaterialCacheTextures();
		}

		TArray<TWeakObjectPtr<MeshPartition::UModifierComponent>> ModifierPtrs = ModifierGroup.AllResolvedModifierPtrs();

		TSharedPtr<const FMeshData> ProcessedMesh = TaskHandle.GetTask()->GetMesh();
		const FMeshData* ProcessedMeshPtr = ProcessedMesh.Get();

		if (ensure(ProcessedMeshPtr != nullptr))
		{
			MeshPartitionEditorComponent->PostBuildSectionMesh(CompiledSection, *ProcessedMeshPtr, ModifierPtrs);

			const int32 Vertices = ProcessedMesh->VertexCount();
			const int32 Tris = ProcessedMesh->TriangleCount();

			// TODO: this can be moved async (if we track intermediate state, and ensure GC doesn't reclaim our stuff)

			MeshPartition::FTransformerUnit InitialUnit;

			InitialUnit.Section = CompiledSection;
			InitialUnit.MeshData = ProcessedMesh;
			InitialUnit.bShouldRecomputeNormals = true;
			InitialUnit.bShouldRecomputeTangents = true;

			TUniquePtr<MeshPartition::FTransformerContext> TransformerContext = MeshPartitionEditorComponent->LaunchTransformers(MoveTemp(InitialUnit), Definition, BuildVariant);
			
			if (TransformerContext.IsValid() && TransformerContext->JoinTask.IsValid() && !TransformerContext->JoinTask.IsCompleted())
			{
				WaitOnGameThread(*TransformerContext);
			}

			MeshPartitionEditorComponent->PostProcessSection(CompiledSection, ModifierPtrs);
		
			CompiledSection->SetIsPlaceholder(false);

			UE_LOG(LogMegaMeshEditor, Verbose, TEXT("Built Compiled Section: %p %s (%d bases, %d vertices, %d tris)"), CompiledSection, *CompiledSection->GetActorNameOrLabel(), BuildInfo.BaseModifierPaths.Num(), Vertices, Tris);
		}
	}
}

void FSeparateWorldBuilder::RequestCompiledSectionBuild(MeshPartition::ACompiledSection* CompiledSection)
{
	if (ensure(CompiledSection->IsPlaceholder()))
	{
		check(IsInGameThread());
		CompiledSectionsToBuild.Add(CompiledSection);
	}
}

void FSeparateWorldBuilder::Tick()
{
	check(IsInGameThread());
	int32 SectionIndex = 0;
	MeshPartition::EditorUtils::FPIEPathFixer& PIEPathFixer = UMeshPartitionEditorSubsystem::GetPIEPathFixer();
	for (TWeakObjectPtr<MeshPartition::ACompiledSection> CompiledSectionPtr : CompiledSectionsToBuild)
	{
		UE_LOG(LogMegaMeshEditor, Verbose, TEXT("Building Placeholder Compiled Section (%d/%d) ..."), SectionIndex, CompiledSectionsToBuild.Num());

		if (MeshPartition::ACompiledSection* CompiledSection = CompiledSectionPtr.Get())
		{
			if (CompiledSection->IsPlaceholder())
			{
				FSoftObjectPath MeshPartitionPath = CompiledSection->GetBuildInfo().MegaMeshPath;
				check(MeshPartitionPath.IsValid());

				// MeshPartition path may be a PIE path -- we need to fix it to get the NonPIE package name
				PIEPathFixer.FixInPlace(MeshPartitionPath);
				
				// TODO: we should ideally sort requests to avoid changing worlds as much as possible..
				// this could be terrible if requests are coming from multiple worlds simultaneously.
				// For now it should be ok as we generally work on one world at a time.
				InitializeToBuildOutOfWorldPackage(MeshPartitionPath.GetAssetPath().ToString());

				FName BuildVariantName = CompiledSection->GetBuildInfo().BuildVariantName;
				BuildCompiledSectionMesh(CompiledSection, BuildVariantName);
			}
		}

		UE_LOG(LogMegaMeshEditor, Verbose, TEXT("BUILT Placeholder Compiled Section (%d/%d)"), SectionIndex, CompiledSectionsToBuild.Num());
		SectionIndex++;
	}
	CompiledSectionsToBuild.Empty();
}

FSeparateWorldBuilder::~FSeparateWorldBuilder()
{
}
} // namespace UE::MeshPartition