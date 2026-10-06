// Copyright Epic Games, Inc. All Rights Reserved.

#include "CrossRig/RigMapperAuthoringSetupResolver.h"

#include "Animation/AnimBlueprint.h"
#include "Animation/AnimInstance.h"
#include "Animation/PoseAsset.h"
#include "Animation/PreviewAssetAttachComponent.h"
#include "Animation/Skeleton.h"
#include "Editor.h"
#include "Engine/SkeletalMesh.h"
#include "Subsystems/ImportSubsystem.h"
#include "UObject/UnrealType.h"

namespace UE::RigMapper::PoseAuthoring
{
	struct FMeshDefaultsCacheEntry
	{
		FRigMapperAuthoringMeshDefaults Defaults;
		uint32 Fingerprint = 0;
	};

	static TMap<FString, FMeshDefaultsCacheEntry> GMeshDefaultsCache;

	static void InvalidateMeshDefaultsCache(const FSoftObjectPath& InMeshPath)
	{
		GMeshDefaultsCache.Remove(InMeshPath.ToString());
	}

	static FDelegateHandle GReimportHandle;
	static FDelegateHandle GPropertyChangedHandle;
	static FDelegateHandle GTransactedHandle;
	static TWeakObjectPtr<UImportSubsystem> GBoundImportSubsystem;
	// Set by module shutdown so a late poll cannot re-bind lambdas whose code is about to unload.
	static bool GMeshDefaultsInvalidationShutDown = false;

	/**
	 * Cached defaults depend on the mesh (rig, post-process, attachments) and on each attached
	 * PoseAsset (its skeleton decides compatibility). A mesh change drops that mesh's entry; a
	 * PoseAsset change can affect any mesh it is attached to, so it drops the whole (small) cache.
	 */
	static void InvalidateForChangedObject(UObject* InObject)
	{
		if (USkeletalMesh* Mesh = Cast<USkeletalMesh>(InObject))
		{
			InvalidateMeshDefaultsCache(FSoftObjectPath(Mesh));
		}
		else if (InObject && InObject->IsA<UPoseAsset>())
		{
			GMeshDefaultsCache.Reset();
		}
	}

	static void BindMeshDefaultsInvalidation()
	{
		// The fingerprint cannot see which object is attached (reading it would load it), so a
		// PoseAsset swapped onto the same socket relies on these hooks: reimport, property edits and
		// undo/redo (transactions do not broadcast OnObjectPropertyChanged). Each binding is retried
		// until it succeeds (the import subsystem may not exist on the first call); handles are kept
		// so ShutdownMeshDefaultsInvalidation can remove them before this module's code unloads.
		if (GMeshDefaultsInvalidationShutDown)
		{
			return;
		}
		if (!GReimportHandle.IsValid() && GEditor)
		{
			if (UImportSubsystem* ImportSubsystem = GEditor->GetEditorSubsystem<UImportSubsystem>())
			{
				GBoundImportSubsystem = ImportSubsystem;
				GReimportHandle = ImportSubsystem->OnAssetReimport.AddStatic(&InvalidateForChangedObject);
			}
		}
		if (!GPropertyChangedHandle.IsValid())
		{
			GPropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddLambda(
				[](UObject* Object, FPropertyChangedEvent& /*PropertyChangedEvent*/)
				{
					InvalidateForChangedObject(Object);
				});
		}
		if (!GTransactedHandle.IsValid())
		{
			GTransactedHandle = FCoreUObjectDelegates::OnObjectTransacted.AddLambda(
				[](UObject* Object, const FTransactionObjectEvent& /*TransactionEvent*/)
				{
					InvalidateForChangedObject(Object);
				});
		}
	}

	void ShutdownMeshDefaultsInvalidation()
	{
		GMeshDefaultsInvalidationShutDown = true;
		if (GTransactedHandle.IsValid())
		{
			FCoreUObjectDelegates::OnObjectTransacted.Remove(GTransactedHandle);
			GTransactedHandle.Reset();
		}
		if (GReimportHandle.IsValid())
		{
			if (UImportSubsystem* ImportSubsystem = GBoundImportSubsystem.Get())
			{
				ImportSubsystem->OnAssetReimport.Remove(GReimportHandle);
			}
			GReimportHandle.Reset();
		}
		GBoundImportSubsystem.Reset();
		if (GPropertyChangedHandle.IsValid())
		{
			FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(GPropertyChangedHandle);
			GPropertyChangedHandle.Reset();
		}
		GMeshDefaultsCache.Reset();
	}

	void InvalidateMeshDefaults(const FSoftObjectPath& InMeshPath)
	{
		InvalidateMeshDefaultsCache(InMeshPath);
	}

	static FSoftObjectPath AnimBlueprintPathFromClass(TSubclassOf<UAnimInstance> InClass)
	{
		if (!InClass)
		{
			return FSoftObjectPath();
		}
		if (UAnimBlueprint* Blueprint = Cast<UAnimBlueprint>(InClass->ClassGeneratedBy))
		{
			return FSoftObjectPath(Blueprint);
		}
		return FSoftObjectPath(InClass.Get());
	}

	/**
	 * Cheap identity of mesh-attached defaults, run on every cache hit (Slate polls this per frame):
	 * no LoadSynchronous and no string conversion. Catches edits that bypass the delegate hooks.
	 */
	static uint32 ComputeMeshDefaultsFingerprint(const USkeletalMesh& InMesh)
	{
		uint32 Hash = GetTypeHash(InMesh.GetDefaultAnimatingRig().ToSoftObjectPath());
		Hash = HashCombine(Hash, GetTypeHash(InMesh.GetPostProcessAnimBlueprint().Get()));
		const FPreviewAssetAttachContainer& Attached = InMesh.GetPreviewAttachedAssetContainer();
		Hash = HashCombine(Hash, GetTypeHash(Attached.Num()));
		for (int32 Index = 0; Index < Attached.Num(); ++Index)
		{
			Hash = HashCombine(Hash, GetTypeHash(Attached[Index].AttachedTo));
		}
		return Hash;
	}

	FRigMapperAuthoringMeshDefaults DiscoverMeshDefaults(const FSoftObjectPath& InMeshPath)
	{
		// Cached per mesh: attachment accessors load synchronously and Slate polls this path every
		// frame, so the container walk must not repeat per paint. A cheap fingerprint of default-rig
		// path, post-process path, attached count and socket names drops a stale entry after reimport
		// or mesh-editor edits without a re-pick.
		BindMeshDefaultsInvalidation();
		const FString Key = InMeshPath.ToString();
		USkeletalMesh* Mesh = Cast<USkeletalMesh>(InMeshPath.ResolveObject());
		if (const FMeshDefaultsCacheEntry* Cached = GMeshDefaultsCache.Find(Key))
		{
			if (!Mesh || Cached->Fingerprint == ComputeMeshDefaultsFingerprint(*Mesh))
			{
				return Cached->Defaults;
			}
			GMeshDefaultsCache.Remove(Key);
		}
		FRigMapperAuthoringMeshDefaults Defaults;
		if (!Mesh)
		{
			return Defaults;
		}

		const TSoftObjectPtr<UObject> DefaultRig = Mesh->GetDefaultAnimatingRig();
		if (!DefaultRig.IsNull())
		{
			Defaults.ControlRig = DefaultRig.ToSoftObjectPath();
		}

		Defaults.PostProcessAnimBlueprint = AnimBlueprintPathFromClass(Mesh->GetPostProcessAnimBlueprint());

		TSet<FSoftObjectPath> UniquePoseAssets;
		const FPreviewAssetAttachContainer& Attached = Mesh->GetPreviewAttachedAssetContainer();
		for (int32 Index = 0; Index < Attached.Num(); ++Index)
		{
			if (UPoseAsset* PoseAsset = Cast<UPoseAsset>(Attached[Index].GetAttachedObject()))
			{
				if (PoseAsset->GetSkeleton() && Mesh->GetSkeleton()
					&& Mesh->GetSkeleton()->IsCompatibleForEditor(PoseAsset->GetSkeleton()))
				{
					UniquePoseAssets.Add(FSoftObjectPath(PoseAsset));
				}
			}
		}
		Defaults.AttachedPoseAssetCount = UniquePoseAssets.Num();
		if (UniquePoseAssets.Num() == 1)
		{
			for (const FSoftObjectPath& Path : UniquePoseAssets)
			{
				Defaults.PoseAsset = Path;
			}
		}
		FMeshDefaultsCacheEntry Entry;
		Entry.Defaults = Defaults;
		Entry.Fingerprint = ComputeMeshDefaultsFingerprint(*Mesh);
		GMeshDefaultsCache.Add(Key, MoveTemp(Entry));
		return Defaults;
	}

	static void ApplyInheritedDefaults(FRigMapperAuthoringRigSettings& InOutSettings)
	{
		const FRigMapperAuthoringMeshDefaults Defaults = DiscoverMeshDefaults(InOutSettings.Mesh);
		if (InOutSettings.Provider == ERigMapperAuthoringProvider::ControlCurves)
		{
			if (InOutSettings.ControlRig.IsNull())
			{
				InOutSettings.ControlRig = Defaults.ControlRig;
			}
		}
		else
		{
			InOutSettings.ControlRig.Reset();
		}
		// Post-process is never copied into the override field: the driver inherits the mesh ABP
		// when the override is empty, and a copied value would collide with a later PoseAsset pick
		// (both fields set = rejected) without the user ever choosing an override.
		// PoseAsset likewise fills only for providers that support it (Animation Frame rejects it).
		if (InOutSettings.Provider != ERigMapperAuthoringProvider::AnimationFrame
			&& InOutSettings.PoseAsset.IsNull() && Defaults.PostProcessAnimBlueprint.IsNull()
			&& InOutSettings.PostProcessAnimBlueprint.IsNull())
		{
			InOutSettings.PoseAsset = Defaults.PoseAsset;
		}
	}

	void RefreshInheritedAssets(FRigMapperAuthoringRigSettings& InOutSettings, const FSoftObjectPath& InPreviousMesh)
	{
		// Read previous defaults while the cache still holds them.
		const FRigMapperAuthoringMeshDefaults Previous = InPreviousMesh == InOutSettings.Mesh
			? FRigMapperAuthoringMeshDefaults()
			: DiscoverMeshDefaults(InPreviousMesh);
		InvalidateMeshDefaultsCache(InPreviousMesh);
		InvalidateMeshDefaultsCache(InOutSettings.Mesh);
		if (InPreviousMesh == InOutSettings.Mesh)
		{
			ApplyInheritedDefaults(InOutSettings);
			return;
		}
		if (!InOutSettings.ControlRig.IsNull() && InOutSettings.ControlRig == Previous.ControlRig)
		{
			InOutSettings.ControlRig.Reset();
		}
		if (!InOutSettings.PostProcessAnimBlueprint.IsNull()
			&& InOutSettings.PostProcessAnimBlueprint == Previous.PostProcessAnimBlueprint)
		{
			InOutSettings.PostProcessAnimBlueprint.Reset();
		}
		if (!InOutSettings.PoseAsset.IsNull() && InOutSettings.PoseAsset == Previous.PoseAsset)
		{
			InOutSettings.PoseAsset.Reset();
		}
		ApplyInheritedDefaults(InOutSettings);
	}

	bool PreflightProvider(const FRigMapperAuthoringRigSettings& InSettings, FString& OutError)
	{
		if (InSettings.Mesh.IsNull())
		{
			OutError = TEXT("Choose a skeletal mesh with a skeleton and at least one bone.");
			return false;
		}
		if (!InSettings.PoseAsset.IsNull() && !InSettings.PostProcessAnimBlueprint.IsNull())
		{
			OutError = TEXT("Choose a PoseAsset or a post-process override, not both; applying both could deform the face twice.");
			return false;
		}
		if (InSettings.Provider == ERigMapperAuthoringProvider::AnimationFrame)
		{
			if (!InSettings.PoseAsset.IsNull())
			{
				OutError = TEXT("PoseAsset deformation currently supports Raw or Control Curves. Use those providers for this rig.");
				return false;
			}
			if (InSettings.Animation.IsNull())
			{
				OutError = TEXT("Choose an Animation Sequence compatible with the selected mesh skeleton.");
				return false;
			}
			OutError.Reset();
			return true;
		}
		if (InSettings.Provider == ERigMapperAuthoringProvider::ControlCurves)
		{
			const FSoftObjectPath EffectiveRig = InSettings.ControlRig.IsNull()
				? DiscoverMeshDefaults(InSettings.Mesh).ControlRig
				: InSettings.ControlRig;
			if (EffectiveRig.IsNull())
			{
				OutError = TEXT("Select a compiled Control Rig, or choose a mesh with a default animating rig.");
				return false;
			}
		}
		OutError.Reset();
		return true;
	}

	FString DescribeDeformationSetup(const FRigMapperAuthoringRigSettings& InSettings)
	{
		const FRigMapperAuthoringMeshDefaults Defaults = DiscoverMeshDefaults(InSettings.Mesh);
		TArray<FString> Lines;
		if (!InSettings.PostProcessAnimBlueprint.IsNull())
		{
			const bool bInherited = InSettings.PostProcessAnimBlueprint == Defaults.PostProcessAnimBlueprint;
			Lines.Add(bInherited
				? TEXT("Using the mesh post-process AnimBlueprint.")
				: TEXT("Using an explicit post-process AnimBlueprint override."));
		}
		else if (!Defaults.PostProcessAnimBlueprint.IsNull())
		{
			if (!InSettings.PoseAsset.IsNull())
			{
				Lines.Add(TEXT("Mesh post-process AnimBlueprint is available; it is unused while a PoseAsset is selected."));
			}
			else
			{
				Lines.Add(TEXT("Using the mesh post-process AnimBlueprint."));
			}
		}
		if (!InSettings.PoseAsset.IsNull())
		{
			Lines.Add(TEXT("Using a PoseAsset. This replaces post-processing for raw/control posing."));
		}
		else if (Defaults.AttachedPoseAssetCount > 1)
		{
			Lines.Add(TEXT("Multiple compatible PoseAssets are attached to the mesh; choose one."));
		}
		if (InSettings.Provider == ERigMapperAuthoringProvider::ControlCurves)
		{
			if (!InSettings.ControlRig.IsNull() && InSettings.ControlRig == Defaults.ControlRig)
			{
				Lines.Add(TEXT("Using the mesh default Control Rig."));
			}
			else if (InSettings.ControlRig.IsNull() && !Defaults.ControlRig.IsNull())
			{
				Lines.Add(TEXT("Start Posing will use the mesh default Control Rig."));
			}
		}
		return FString::Join(Lines, TEXT("\n"));
	}
}
