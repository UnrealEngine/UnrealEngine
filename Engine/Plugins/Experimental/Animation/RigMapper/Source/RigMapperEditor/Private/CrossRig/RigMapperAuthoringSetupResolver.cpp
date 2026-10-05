// Copyright Epic Games, Inc. All Rights Reserved.

#include "CrossRig/RigMapperAuthoringSetupResolver.h"

#include "Animation/AnimBlueprint.h"
#include "Animation/AnimInstance.h"
#include "Animation/PoseAsset.h"
#include "Animation/PreviewAssetAttachComponent.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"

namespace UE::RigMapper::PoseAuthoring
{
	static TMap<FString, FRigMapperAuthoringMeshDefaults> GMeshDefaultsCache;

	static void InvalidateMeshDefaultsCache(const FSoftObjectPath& InMeshPath)
	{
		GMeshDefaultsCache.Remove(InMeshPath.ToString());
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

	FRigMapperAuthoringMeshDefaults DiscoverMeshDefaults(const FSoftObjectPath& InMeshPath)
	{
		// Cached per mesh: attachment accessors load synchronously and Slate polls this path every
		// frame, so the container walk must not repeat per paint. RefreshInheritedAssets drops the
		// entry for the picked mesh so a reimport or re-pick is not stuck on the first lookup.
		const FString Key = InMeshPath.ToString();
		if (const FRigMapperAuthoringMeshDefaults* Cached = GMeshDefaultsCache.Find(Key))
		{
			return *Cached;
		}
		FRigMapperAuthoringMeshDefaults Defaults;
		USkeletalMesh* Mesh = Cast<USkeletalMesh>(InMeshPath.ResolveObject());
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
		GMeshDefaultsCache.Add(Key, Defaults);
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
		// Drop cached defaults for both meshes so a re-pick or reimport is not stuck on first lookup.
		InvalidateMeshDefaultsCache(InPreviousMesh);
		InvalidateMeshDefaultsCache(InOutSettings.Mesh);
		if (InPreviousMesh == InOutSettings.Mesh)
		{
			ApplyInheritedDefaults(InOutSettings);
			return;
		}
		const FRigMapperAuthoringMeshDefaults Previous = DiscoverMeshDefaults(InPreviousMesh);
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
