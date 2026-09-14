// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanSkeletalMeshEditToolConfig.h"

#include "Algo/Find.h"
#include "MetaHumanCharacterIdentity.h"
#include "MetaHumanCharacterBodyIdentity.h"
#include "MetaHumanTechEditToolsLog.h"

#include "DNA.h"
#include "DNAReader.h"

#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanSkeletalMeshEditToolConfig)

namespace UE::MetaHuman::Private
{
	/** Loads a soft DNA reference and returns its reader, or null when unset or unloadable. */
	static TSharedPtr<IDNAReader> LoadDnaReader(const TSoftObjectPtr<UDNA>& InDna)
	{
		if (InDna.IsNull())
		{
			return nullptr;
		}

		// Not const: UDNA::GetDNAReader() is a non-const accessor.
		UDNA* Dna = InDna.LoadSynchronous();
		if (!Dna)
		{
			return nullptr;
		}

		return Dna->GetDNAReader();
	}

	/**
	 * Loads the archetype's skeleton path, or warns and returns empty for unset/unloadable meshes or missing skeletons.
	 * Warnings identify the face/body InLabel and owning InConfigName.
	 */
	static FSoftObjectPath GetArchetypeSkeletonPath(const TSoftObjectPtr<USkeletalMesh>& InArchetype, const TCHAR* InLabel, const FString& InConfigName)
	{
		// Load the archetype mesh to read its skeleton.
		USkeletalMesh* ArchetypeMesh = InArchetype.LoadSynchronous();
		USkeleton* Skeleton = ArchetypeMesh ? ArchetypeMesh->GetSkeleton() : nullptr;
		if (!Skeleton)
		{
			UE_LOGF(LogMetaHumanTechEditTools, Warning,
				"Identity config '%ls': cannot derive the %ls archetype skeleton - the %ls archetype mesh %ls",
				*InConfigName, InLabel, InLabel, ArchetypeMesh ? TEXT("has no skeleton assigned") : TEXT("is unset or failed to load"));
			return FSoftObjectPath();
		}

		return FSoftObjectPath(Skeleton);
	}
}

TArray<FName> UMetaHumanSkeletalMeshEditToolConfig::GetBodyMeshSetNames() const
{
	TArray<FName> Names;
	Names.Reserve(BodyMeshSet.Num());
	for (const FMetaHumanIdentityBodyMesh& Body : BodyMeshSet)
	{
		Names.Add(Body.Name);
	}
	return Names;
}

const FMetaHumanIdentityBodyMesh* UMetaHumanSkeletalMeshEditToolConfig::FindBodyMesh(FName InName) const
{
	return Algo::FindBy(BodyMeshSet, InName, &FMetaHumanIdentityBodyMesh::Name);
}

const FMetaHumanIdentityBodyMesh* UMetaHumanSkeletalMeshEditToolConfig::FindDefaultBodyMesh() const
{
	return FindBodyMesh(DefaultBodyMesh);
}

USkeletalMesh* UMetaHumanSkeletalMeshEditToolConfig::LoadDefaultBodyCombinedMesh() const
{
	if (const FMetaHumanIdentityBodyMesh* DefaultBody = FindDefaultBodyMesh())
	{
		return DefaultBody->CombinedMesh.LoadSynchronous();
	}

	return nullptr;
}

TSharedPtr<IDNAReader> UMetaHumanSkeletalMeshEditToolConfig::LoadCombinedBodyDnaReader() const
{
	return UE::MetaHuman::Private::LoadDnaReader(CombinedBodyDna);
}

FSoftObjectPath UMetaHumanSkeletalMeshEditToolConfig::GetFaceArchetypeSkeletonPath() const
{
	return UE::MetaHuman::Private::GetArchetypeSkeletonPath(FaceArchetypeMesh, TEXT("face"), GetName());
}

FSoftObjectPath UMetaHumanSkeletalMeshEditToolConfig::GetBodyArchetypeSkeletonPath() const
{
	return UE::MetaHuman::Private::GetArchetypeSkeletonPath(BodyArchetypeMesh, TEXT("body"), GetName());
}

FString UMetaHumanSkeletalMeshEditToolConfig::ResolveDirectory(const FDirectoryPath& InDirectory) const
{
	return ResolvePath(InDirectory.Path);
}

FString UMetaHumanSkeletalMeshEditToolConfig::ResolvePath(const FString& InPath) const
{
	// Absolute paths are used as-is (load the model from anywhere on disk).
	if (!InPath.IsEmpty() && !FPaths::IsRelative(InPath))
	{
		return InPath;
	}

	// Relative (or empty): resolve against the content dir of the plugin that owns this config asset.
	const FName MountPoint = FPackageName::GetPackageMountPoint(GetOutermost()->GetName());
	if (!MountPoint.IsNone())
	{
		if (const TSharedPtr<IPlugin> OwningPlugin = IPluginManager::Get().FindPlugin(MountPoint.ToString()))
		{
			return OwningPlugin->GetContentDir() / InPath;
		}
	}

	return FPaths::ProjectContentDir() / InPath;
}

TSharedPtr<UMetaHumanSkeletalMeshEditTool::FIdentityModels> UMetaHumanSkeletalMeshEditToolConfig::GetOrBuildIdentityModels() const
{
	// Shares cached models while the asset is loaded; later calls retry failed builds.
	if (!CachedIdentityModels.IsValid() || !CachedIdentityModels->Face.IsValid())
	{
		BuildIdentityModels();
	}

	return CachedIdentityModels;
}

void UMetaHumanSkeletalMeshEditToolConfig::BuildIdentityModels() const
{
	using namespace UE::MetaHuman::Private;

	// Start null; only publish fully-built models on success so a partial failure leaves the cache invalid.
	CachedIdentityModels.Reset();

	// Loads DNA assets and reports config errors instead of using CreateIdentityModels' file paths and checks.
	const TSharedPtr<IDNAReader> FaceArchetypeReader = LoadDnaReader(FaceArchetypeDna);
	const TSharedPtr<IDNAReader> CombinedBodyReader = LoadDnaReader(CombinedBodyDna);
	if (!FaceArchetypeReader.IsValid() || !CombinedBodyReader.IsValid())
	{
		UE_LOGF(LogMetaHumanTechEditTools, Error,
			"Identity config '%ls': failed to build identity - a required DNA is unset or failed to load "
			"(FaceArchetypeDna: %ls, CombinedBodyDna: %ls)",
			*GetName(),
			FaceArchetypeReader.IsValid() ? TEXT("loaded") : TEXT("null"),
			CombinedBodyReader.IsValid() ? TEXT("loaded") : TEXT("null"));
		return;
	}

	const FString FaceModelPath = ResolveDirectory(FaceIdentityModelDir);

	// The config authors orientation on its own reflected enum (so it can be set on the data asset); convert
	// back to the engine's (non-reflected) identity orientation here.
	const EMetaHumanCharacterOrientation Orientation = HeadOrientation == EMetaHumanIdentityHeadOrientation::Z_UP
		? EMetaHumanCharacterOrientation::Z_UP
		: EMetaHumanCharacterOrientation::Y_UP;

	const TSharedPtr<FMetaHumanCharacterIdentity> Face = MakeShared<FMetaHumanCharacterIdentity>();
	if (!Face->Init(FaceModelPath, CombinedBodyReader->Unwrap(), FaceArchetypeReader->Unwrap(), Orientation))
	{
		UE_LOGF(LogMetaHumanTechEditTools, Error,
			"Identity config '%ls': failed to build identity - the face solver failed to initialize "
			"(face model dir '%ls')",
			*GetName(), *FaceModelPath);
		return;
	}

	// Fixed bodies need no solver/model directories; a null FIdentityModels::Body skips body solver restoration and updates.
	TSharedPtr<FMetaHumanCharacterBodyIdentity> Body;

	// Load BodyArchetypeDna only in parametric mode; EditConditionHides does not clear saved values.
	TSharedPtr<IDNAReader> BodyArchetypeReader;
	if (BodyMode == EMetaHumanIdentityBodyMode::ParametricModel)
	{
		const FString BodyModelPath = ResolveDirectory(BodyIdentityModelDir);
		const FString LegacyBodiesPath = ResolveDirectory(LegacyBodiesDir);

		Body = MakeShared<FMetaHumanCharacterBodyIdentity>();
		if (!Body->Init(BodyModelPath, LegacyBodiesPath, Face))
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error,
				"Identity config '%ls': failed to build identity - the body solver failed to initialize "
				"(body model dir '%ls', legacy bodies dir '%ls')",
				*GetName(), *BodyModelPath, *LegacyBodiesPath);
			return;
		}

		// Check the soft pointer to distinguish absent DNA from a failed load, which must report an error.
		
		if (!BodyArchetypeDna.IsNull())
		{
			BodyArchetypeReader = LoadDnaReader(BodyArchetypeDna);
			if (!BodyArchetypeReader)
			{
				UE_LOGF(LogMetaHumanTechEditTools, Error,
					"Identity config '%ls': failed to build identity - body archetype DNA '%ls' is authored but could "
					"not be loaded",
					*GetName(), *BodyArchetypeDna.ToString());
				return;
			}
		}
	}

	// Publish complete models with their archetype readers so later calls do not reload the assets.
	CachedIdentityModels = MakeShared<UMetaHumanSkeletalMeshEditTool::FIdentityModels>();
	CachedIdentityModels->Face = Face;
	CachedIdentityModels->Body = Body;
	CachedIdentityModels->FaceArchetypeDna = FaceArchetypeReader;
	CachedIdentityModels->BodyArchetypeDna = BodyArchetypeReader;
	CachedIdentityModels->CombinedArchetypeDna = CombinedBodyReader;
}