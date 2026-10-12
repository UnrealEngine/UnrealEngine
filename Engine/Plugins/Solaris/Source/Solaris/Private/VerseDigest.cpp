// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseDigest.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "ISolarisModule.h"
#include "ISolarisRuntime.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/ObjectEditorOptionalSupport.h"
#include "UObject/ObjectSaveContext.h"
#include "VerseVM/VVMPackageName.h"
#include "VerseVM/VVMVerse.h"

#if WITH_EDITOR
#include "Interfaces/ITargetPlatform.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogVerseDigest, Log, All);

namespace
{
// NOTE: (yiliang.siew) The size is on purpose to maintain compatibility with the previous version of the archive layout
// for easier debugging purposes.
enum class EVerseDigestDataPayload : int64
{
	None = 0,
	EditorOnly = 1,
	Normal = 2,
};

static bool ShouldWriteToEditorOnlyData(const FArchive& Ar)
{
	bool bShouldWriteDigestToEditorOnlyData = false;
#if WITH_EDITOR
	const ITargetPlatform* CookTarget = Ar.CookingTarget();
	bShouldWriteDigestToEditorOnlyData = CookTarget && !CookTarget->IsServerOnly();
#endif	  // WITH_EDITOR

#if !WITH_EDITORONLY_DATA
	bShouldWriteDigestToEditorOnlyData = false;
#endif	  // !WITH_EDITORONLY_DATA
	return bShouldWriteDigestToEditorOnlyData;
}
	
static bool ShouldWriteToEditorOnlyData(const FObjectPreSaveContext& ObjectSaveContext)
{
	bool bShouldWriteDigestToEditorOnlyData = false;
#if WITH_EDITOR
	const ITargetPlatform* CookTarget = ObjectSaveContext.GetTargetPlatform();
	bShouldWriteDigestToEditorOnlyData = CookTarget && !CookTarget->IsServerOnly();
#endif	  // WITH_EDITOR

#if !WITH_EDITORONLY_DATA
	bShouldWriteDigestToEditorOnlyData = false;
#endif	  // !WITH_EDITORONLY_DATA
	return bShouldWriteDigestToEditorOnlyData;
}	

void LoadDigestPayload(UVerseDigest& Digest, FArchive& Ar)
{
	Ar << Digest.DigestCode;
	Ar << Digest.ManifestCode;

	int32 NumDependencyPackages = 0;
	Ar << NumDependencyPackages;
	Digest.DependencyPackages.SetNum(NumDependencyPackages);
	for (FManifestDependency& DependencyPackage : Digest.DependencyPackages)
	{
		Ar << DependencyPackage.Dependency;
	}

	Ar << Digest.ClassImports;
	Ar << Digest.DigestDependencyPackageNames;

	int32 NumPreloadableAssetSets = 0;
	Ar << NumPreloadableAssetSets;
	Digest.PreloadableAssets.SetNum(NumPreloadableAssetSets);
	for (FPreloadAssetSet& PreloadableAssetSet : Digest.PreloadableAssets)
	{
		Ar << PreloadableAssetSet.VersePath;
		Ar << PreloadableAssetSet.PreloadAssets;
	}
}

void SaveDigestPayload(UVerseDigest& Digest, FArchive& Ar)
{
	Ar << Digest.DigestCode;
	Ar << Digest.ManifestCode;

	int32 NumDependencyPackages = Digest.DependencyPackages.Num();
	Ar << NumDependencyPackages;
	for (FManifestDependency& DependencyPackage : Digest.DependencyPackages)
	{
		Ar << DependencyPackage.Dependency;
	}

	Ar << Digest.ClassImports;
	Ar << Digest.DigestDependencyPackageNames;

	int32 NumPreloadableAssetSets = Digest.PreloadableAssets.Num();
	Ar << NumPreloadableAssetSets;
	for (FPreloadAssetSet& PreloadableAssetSet : Digest.PreloadableAssets)
	{
		Ar << PreloadableAssetSet.VersePath;
		Ar << PreloadableAssetSet.PreloadAssets;
	}
}
}	 // namespace

void UVerseDigest::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	if (Ar.IsLoading())
	{
		int64 PayloadType = 0;
		Ar << PayloadType;

		if (PayloadType < 0)
		{
			UE_LOGF(LogVerseDigest, Error, "Invalid payload type during loading: %lld for Verse digest for: %ls!", PayloadType, *GetPathName());
			Ar.SetError();
			return;
		}

		switch (static_cast<EVerseDigestDataPayload>(PayloadType))
		{
			case EVerseDigestDataPayload::None:
				[[fallthrough]];
			case EVerseDigestDataPayload::EditorOnly:
			{
				// NOTE: (yiliang.siew) Gets handled by `UVerseDigestEditorOptionalData::Serialize` itself.
				return;
			}
			case EVerseDigestDataPayload::Normal:
				[[fallthrough]];
			default: // NOTE: (yiliang.siew) Accounts for previous digest layout.
			{
				LoadDigestPayload(*this, Ar);
				return;
			}
		}
	}
	else if (Ar.IsSaving())
	{
		bool bWriteToEditorOnlyData = ShouldWriteToEditorOnlyData(Ar);
#if WITH_EDITORONLY_DATA
		bWriteToEditorOnlyData = bWriteToEditorOnlyData && EditorOnlyPayload != nullptr;
#endif	  // WITH_EDITORONLY_DATA

		const EVerseDigestDataPayload Payload = bWriteToEditorOnlyData ? EVerseDigestDataPayload::EditorOnly : EVerseDigestDataPayload::Normal;

		int64 PayloadTypeValue = static_cast<int64>(Payload);
		Ar << PayloadTypeValue;

		// NOTE: (yiliang.siew) Save the full payload as per-normal without editor-only data - if there is editor-only data
		// then the `UVerseDigestEditorOptionalData::Serialize` will handle it.
		switch (Payload)
		{
			case EVerseDigestDataPayload::Normal:
			{
				SaveDigestPayload(*this, Ar);
				return;
			}
			case EVerseDigestDataPayload::EditorOnly:
			{
				// NOTE: (yiliang.siew) Gets handled by `UVerseDigestEditorOptionalData::Serialize` itself.
				return;
			}
			case EVerseDigestDataPayload::None:
				[[fallthrough]];
			default:
			{
				UE_LOGF(LogVerseDigest, Error, "Invalid payload type during saving: %lld for Verse digest for: %ls!", PayloadTypeValue, *GetPathName());
				Ar.SetError();
				return;
			}
		}
	}
}

void UVerseDigest::PreSave(FObjectPreSaveContext ObjectSaveContext)
{
	Super::PreSave(ObjectSaveContext);

	// The cooker has waited for the AssetRegistry by now, so the preload set no longer depends on compile timing.
	if (ObjectSaveContext.IsCooking() && !PreloadableAssetObjectPaths.IsEmpty())
	{
		RefreshPreloadableAssets();
	}

#if WITH_EDITORONLY_DATA
	if (!EditorOnlyPayload
		&& ObjectSaveContext.IsCooking() // NOTE: (yiliang.siew) If we're just saving in the editor, no need for this machinery.
		&& ShouldWriteToEditorOnlyData(ObjectSaveContext))
	{
		EditorOnlyPayload = UE::EditorOptional::CreateEditorOptionalObject<UVerseDigestEditorOptionalData>(this);
	}
#endif	  // WITH_EDITORONLY_DATA
}

void UVerseDigest::RefreshPreloadableAssets()
{
	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();

	PreloadableAssets.Reset();
	for (const TPair<FString, TSet<FSoftObjectPath>>& Entry : PreloadableAssetObjectPaths)
	{
		TSet<FPrimaryAssetId> PreloadAssets;
		for (const FSoftObjectPath& ObjectPath : Entry.Value)
		{
			FAssetData AssetData = AssetRegistry.GetAssetByObjectPath(ObjectPath);
			if (!AssetData.IsValid() && AssetRegistry.IsGathering())
			{
				// Content of a plugin mounted after the initial scan may still be gathering
				AssetRegistry.WaitForPackage(ObjectPath.GetLongPackageName());
				AssetData = AssetRegistry.GetAssetByObjectPath(ObjectPath);
			}

			if (const FPrimaryAssetId PreloadId = AssetData.GetPrimaryAssetId(); PreloadId.IsValid())
			{
				PreloadAssets.Add(PreloadId);
			}
			else
			{
				UE_LOGF(LogVerseDigest, Log, "Preload asset `%ls` for `%ls` has no primary asset id in the AssetRegistry; skipped in %ls.", *ObjectPath.ToString(), *Entry.Key, *GetPathName());
			}
		}

		if (!PreloadAssets.IsEmpty())
		{
			FPreloadAssetSet PreloadSet;
			PreloadSet.VersePath = Entry.Key;
			PreloadSet.PreloadAssets = MoveTemp(PreloadAssets);
			PreloadableAssets.Emplace(MoveTemp(PreloadSet));
		}
	}
}

void UVerseDigest::PostLoad()
{
	Super::PostLoad();

#if WITH_VERSE_COMPILER && !WITH_EDITORONLY_DATA
	// Verse Hot Reload's recompile needs this digests cooked asset manifest after asset packages have been unloaded 
	// so pin the manifest into the compiled package registry which survives the unload
	if (HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject)
		|| Variant != EVerseDigestVariant::PublicOnly
		|| ManifestCode.IsEmpty())
	{
		return;
	}

	EVersePackageType PackageType;
	const FName VersePackageName = Verse::FPackageName::GetVersePackageNameFromUPackagePath(GetPackage()->GetFName(), &PackageType);
	if (VersePackageName == NAME_None || PackageType != EVersePackageType::Assets)
	{
		return;
	}

	ISolarisModule::Get().GetRuntime()->CacheManifestFromDigest(VersePackageName, this);
#endif // WITH_VERSE_COMPILER && !WITH_EDITORONLY_DATA
}

void UVerseDigest::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	Super::GetAssetRegistryTags(Context);

#if WITH_EDITOR
	Context.AddTag(FAssetRegistryTag(Verse::InternalCodegenAssetRegistryTagName, TEXT("True"), FAssetRegistryTag::TT_Hidden));
#endif
}

void UVerseDigestEditorOptionalData::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	// The CDO is outered to the script package, not a digest, and has no payload to carry.
	if (HasAnyFlags(RF_ClassDefaultObject) || GetOuter()->HasAnyFlags(RF_ClassDefaultObject))
	{
		return;
	}

	UVerseDigest* Digest = CastChecked<UVerseDigest>(GetOuter());
	if (Ar.IsLoading())
	{
		LoadDigestPayload(*Digest, Ar);
		UE_LOGF(LogVerseDigest, Verbose, "Loaded Verse digest %ls: from editor-optional data", *Digest->GetPathName());
	}
	else if (Ar.IsSaving())
	{
		SaveDigestPayload(*Digest, Ar);
		UE_LOGF(LogVerseDigest, Verbose, "Saved Verse digest %ls: to editor-optional data", *Digest->GetPathName());
	}
}
