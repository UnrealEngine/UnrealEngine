// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TattooBuilder/CharacterTattooBuilderEditorServices.h"

#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Misc/PackageName.h"
#include "Misc/SecureHash.h"
#include "TattooBuilder/SurfaceData/CharacterTattooBuilderSurfaceDataBuilder.h"
#include "TattooBuilder/SurfaceData/CharacterTattooBuilderSurfaceGeometryBuilder.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "CharacterTattooBuilderConfigSurfaceData"

DEFINE_LOG_CATEGORY_STATIC(LogCharacterTattooBuilderConfigSurfaceData, Log, All);

namespace UE::CharacterEditToolsEditor::Tattoo::Private
{
	/** Part of every source key: bump it when the builder's output changes for the same inputs, so saved data gets rebuilt. */
	const TCHAR* const SurfaceDataBuilderVersion = TEXT("2");

	/**
	 * Path and content hash of an asset's package file (no load). The asset registry's saved hash is not used: it is unset for packages
	 * whose registry data came from a cache or a premade registry, so it can't tell an edited mesh from an unchanged one.
	 */
	FString MakeAssetKey(const FSoftObjectPath& InPath)
	{
		if (InPath.IsNull())
		{
			return TEXT("none");
		}
		FString Filename;
		const FMD5Hash Hash = FPackageName::DoesPackageExist(InPath.GetLongPackageName(), &Filename) ? FMD5Hash::HashFile(*Filename) : FMD5Hash();
		return InPath.ToString() + TEXT("@") + (Hash.IsValid() ? LexToString(Hash) : FString(TEXT("missing")));
	}

	/** Identity of everything the surface data of InBodyId is built from. */
	FString MakeSourceKey(const FCharacterTattooBuilderSurfaceConfig& InSurface, FName InBodyId)
	{
		const bool bTransfer = InSurface.UVMode == ECharacterTattooBuilderUVMode::Transfer;
		FString Key = FString::Printf(TEXT("v%s|%s|section=%d|body=%s|mesh=%s"), SurfaceDataBuilderVersion, bTransfer ? TEXT("transfer") : TEXT("native"),
			InSurface.SourceMaterialSection, *InBodyId.ToString(), *MakeAssetKey(InSurface.SourceMeshByBody.FindRef(InBodyId).ToSoftObjectPath()));
		if (bTransfer)
		{
			Key += FString::Printf(TEXT("|reference=%s|canonical=%s"), *MakeAssetKey(InSurface.TransferReferenceMesh.ToSoftObjectPath()),
				*MakeAssetKey(InSurface.SourceMeshByBody.FindRef(InSurface.CanonicalBody).ToSoftObjectPath()));
		}
		return Key;
	}

	/** Moves replaced data out of the config so it isn't saved with it (it stays alive while a tool still references it). */
	void DiscardSurfaceData(UCharacterTattooBuilderSurfaceData* InData)
	{
		if (InData)
		{
			InData->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
		}
	}

	/** Object name of the surface data of InBodyId in the config (unique). */
	FName MakeSurfaceDataName(TNotNull<UCharacterTattooBuilderConfig*> InConfig, const FCharacterTattooBuilderSurfaceConfig& InSurface, FName InBodyId)
	{
		const FString BaseName = FString::Printf(TEXT("SurfaceData_%s_%s"), *InSurface.Name.ToString(), InBodyId.IsNone() ? TEXT("Any") : *InBodyId.ToString());
		return MakeUniqueObjectName(InConfig, UCharacterTattooBuilderSurfaceData::StaticClass(), FName(*BaseName));
	}
}

/**
 * An entry is rebuilt when its source key (meshes, their saved package hashes and the build settings) changed, or always when bInForce.
 * A rebuild that only reorders the existing skin geometry (another DDC producer's render order) keeps the existing geometry, since
 * recipe and anchor keys include its revisions. Standalone surface data assets of older configs are adopted as the existing data.
 */
bool FCharacterTattooBuilderEditorServices::UpdateSurfaceData(TNotNull<UCharacterTattooBuilderConfig*> InConfig, bool bInForce, FText& OutError) const
{
	using namespace UE::CharacterEditToolsEditor::Tattoo;
	using namespace UE::CharacterEditToolsEditor::Tattoo::Private;

	bool bModified = false;
	const auto ModifyConfig = [InConfig, &bModified]()
	{
		if (!bModified)
		{
			// Saving dirties nothing: the package being saved gets the change anyway.
			InConfig->Modify(!UE::IsSavingPackage(InConfig));
			bModified = true;
		}
	};

	for (FCharacterTattooBuilderSurfaceConfig& Surface : InConfig->Surfaces)
	{
		const bool bTransfer = Surface.UVMode == ECharacterTattooBuilderUVMode::Transfer;
		const FText SurfaceName = FText::FromName(Surface.Name);

		// The source meshes are authoritative: bodies without one have no data.
		for (auto It = Surface.SurfaceData.CreateIterator(); It; ++It)
		{
			if (!Surface.SourceMeshByBody.Contains(It.Key()))
			{
				ModifyConfig();
				DiscardSurfaceData(It.Value());
				It.RemoveCurrent();
			}
		}

		for (const TPair<FName, TSoftObjectPtr<USkeletalMesh>>& Source : Surface.SourceMeshByBody)
		{
			const FName BodyId = Source.Key;
			const FText BodyName = FText::FromName(BodyId);
			const FString SourceKey = MakeSourceKey(Surface, BodyId);
			UCharacterTattooBuilderSurfaceData* Current = Surface.SurfaceData.FindRef(BodyId);
			if (!bInForce && Current && Current->SourceKey == SourceKey)
			{
				continue;
			}
			UE_LOGF(LogCharacterTattooBuilderConfigSurfaceData, Display, "%ls: surface '%ls', body '%ls': %ls.", *InConfig->GetPathName(), *Surface.Name.ToString(),
				*BodyId.ToString(), bInForce ? TEXT("forced rebuild") : !Current ? TEXT("no surface data yet") : *FString::Printf(TEXT("source changed (%ls -> %ls)"), *Current->SourceKey, *SourceKey));
			const UCharacterTattooBuilderSurfaceData* Existing = Current;

			FCharacterTattooBuilderSurfaceDataBuildOptions Options;
			Options.Body = Source.Value.LoadSynchronous();
			Options.BodyId = BodyId;
			Options.bTransfer = bTransfer;
			Options.bGeometry = true;
			Options.Section = Surface.SourceMaterialSection;
			if (!Options.Body)
			{
				OutError = FText::Format(LOCTEXT("NoSourceMesh", "Surface '{0}', body '{1}': the source mesh '{2}' can't be loaded."), SurfaceName, BodyName,
					FText::FromString(Source.Value.ToString()));
				return false;
			}
			if (bTransfer)
			{
				Options.Reference = Surface.TransferReferenceMesh.LoadSynchronous();
				Options.Canonical = Surface.SourceMeshByBody.FindRef(Surface.CanonicalBody).LoadSynchronous();
				if (!Options.Reference || !Options.Canonical)
				{
					OutError = FText::Format(LOCTEXT("NoTransferSource", "Surface '{0}': Transfer needs a loadable transfer reference mesh and canonical body ('{1}')."),
						SurfaceName, FText::FromName(Surface.CanonicalBody));
					return false;
				}
			}

			UCharacterTattooBuilderSurfaceData* Built = NewObject<UCharacterTattooBuilderSurfaceData>(InConfig, MakeSurfaceDataName(InConfig, Surface, BodyId), RF_Transactional);
			FCharacterTattooBuilderSurfaceDataBuildReport Report;
			FText Error;
			if (!FCharacterTattooBuilderSurfaceDataBuilder::Build(Options, Built, Report, Error))
			{
				DiscardSurfaceData(Built);
				OutError = FText::Format(LOCTEXT("BuildFailed", "Surface '{0}', body '{1}': {2}"), SurfaceName, BodyName, Error);
				return false;
			}

			UCharacterTattooBuilderSurfaceData* Final = Built;
			if (Existing && Existing->HasGeometry())
			{
				// These revisions hash render order, which differs between DDC producers of the same mesh; recipe and anchor keys use
				// the existing values, so a pure reorder keeps the existing geometry.
				const FCharacterTattooBuilderSurfaceGeometryBuilder::FContentComparison Comparison = FCharacterTattooBuilderSurfaceGeometryBuilder::CompareContent(Existing, Built);
				if (Comparison.bEquivalent && !Comparison.bSameOrder)
				{
					DiscardSurfaceData(Built);
					Final = DuplicateObject<UCharacterTattooBuilderSurfaceData>(Existing, InConfig, MakeSurfaceDataName(InConfig, Surface, BodyId));
					Final->ClearFlags(RF_Public | RF_Standalone);
					Final->SetFlags(RF_Transactional);
					if (bTransfer)
					{
						Options.bGeometry = false;
						if (!FCharacterTattooBuilderSurfaceDataBuilder::Build(Options, Final, Report, Error))
						{
							DiscardSurfaceData(Final);
							OutError = FText::Format(LOCTEXT("BuildFailed", "Surface '{0}', body '{1}': {2}"), SurfaceName, BodyName, Error);
							return false;
						}
					}
					UE_LOGF(LogCharacterTattooBuilderConfigSurfaceData, Display, "%ls: surface '%ls', body '%ls': render order differs from the existing data (DDC producer); kept its geometry (%d vertices remapped, offline revision %ls).",
						*InConfig->GetPathName(), *Surface.Name.ToString(), *BodyId.ToString(), Comparison.RemappedVertices, *Existing->PrototypeRevision);
				}
				else if (!Comparison.bEquivalent)
				{
					UE_LOGF(LogCharacterTattooBuilderConfigSurfaceData, Display, "%ls: surface '%ls', body '%ls': the skin geometry changed: %ls",
						*InConfig->GetPathName(), *Surface.Name.ToString(), *BodyId.ToString(), *Comparison.Reason);
				}
			}

			ModifyConfig();
			Final->SourceKey = SourceKey;
			if (Current != Final)
			{
				DiscardSurfaceData(Current);
			}
			Surface.SurfaceData.Add(BodyId, Final);
			UE_LOGF(LogCharacterTattooBuilderConfigSurfaceData, Display, "%ls: built surface '%ls', body '%ls' from '%ls': %ls",
				*InConfig->GetPathName(), *Surface.Name.ToString(), *BodyId.ToString(), *Source.Value.ToString(), *Report.ToString());
		}
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
