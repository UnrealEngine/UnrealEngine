// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanSkeletalMeshEditToolConfig.h"

#include "Algo/Find.h"
#include "MetaHumanCharacterIdentity.h"
#include "MetaHumanCharacterBodyIdentity.h"
#include "MetaHumanTechEditToolsLog.h"

#include "DNA.h"
#include "DNAReader.h"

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
	// Build-once, cache for the asset's loaded lifetime. A failed build leaves the cache null, so a later call
	// retries (and re-logs); a successful build is shared by every character referencing this asset.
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

	// The models are built here rather than through UMetaHumanSkeletalMeshEditTool::CreateIdentityModels because
	// that entry point takes loose .dna filesystem paths, while this config authors DNA as assets. It also
	// check()s on solver-init failure, whereas a misauthored config should report an error, not crash.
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

	// The body solver is built ONLY in parametric mode. A fixed mesh-set body is a prebuilt asset with no
	// editable shape, so it needs no solver - and building one would demand body model directories that a
	// fixed-body config has no reason to author. Consumers must therefore treat FIdentityModels::Body as
	// optional; the tool skips body hydration, serialization and reproduction when it is null.
	TSharedPtr<FMetaHumanCharacterBodyIdentity> Body;
	// BodyArchetypeDna is EditConditionHides-gated to parametric mode (EditConditionHides only hides the
	// property in the UI; it does not clear a previously authored value), so it is only loaded here, inside
	// the parametric branch - matching the documented invariant that FixedMeshSet leaves it null.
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

		// BodyArchetypeDna is optional, and LoadDnaReader returns null both for "unset" and for "set but failed to
		// load" - so test the soft pointer to tell them apart. Leaving them conflated would let a broken asset
		// reference publish as the documented "no body archetype" case with no diagnostic.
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

	// Success - publish the fully-built models. The archetype readers travel with the result so later
	// operations reuse these same readers rather than reloading the assets.
	CachedIdentityModels = MakeShared<UMetaHumanSkeletalMeshEditTool::FIdentityModels>();
	CachedIdentityModels->Face = Face;
	CachedIdentityModels->Body = Body;
	CachedIdentityModels->FaceArchetypeDna = FaceArchetypeReader;
	CachedIdentityModels->BodyArchetypeDna = BodyArchetypeReader;
	CachedIdentityModels->CombinedArchetypeDna = CombinedBodyReader;
}