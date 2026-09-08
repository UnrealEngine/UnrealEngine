// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modifiers/MeshPartitionClusterEditorCommands.h"

#include "MeshPartitionModifierComponent.h"
#include "MeshPartition.h"
#include "MeshPartitionCluster.h"
#include "MeshPartitionEditorModule.h"			// LogMegaMeshEditor

#include "Editor.h"
#include "Editor/ActorLabelUtilities.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Logging/LogMacros.h"
#include "Selection.h"
#include "ScopedTransaction.h"
#include "Engine/World.h"
#include "UObject/UObjectIterator.h"
#include "Textures/SlateIcon.h"
#include "ToolMenus.h"

#define LOCTEXT_NAMESPACE "MeshPartitionClusterEditorCommands"

namespace UE::MeshPartition
{
static const FName GClusterMenuOwner(TEXT("MeshPartitionClusterMenu"));

static TArray<UModifierComponent*> GatherSelectedModifiersMatching(TFunctionRef<bool(const UModifierComponent&)> InPredicate)
{
	TArray<UModifierComponent*> Modifiers;
	if (GEditor == nullptr)
	{
		return Modifiers;
	}

	if (USelection* SelectedActors = GEditor->GetSelectedActors())
	{
		for (FSelectionIterator It(*SelectedActors); It; ++It)
		{
			if (const AActor* Actor = Cast<AActor>(*It))
			{
				TArray<UModifierComponent*> ActorModifiers;
				Actor->GetComponents(ActorModifiers);
				for (UModifierComponent* Modifier : ActorModifiers)
				{
					if (InPredicate(*Modifier))
					{
						Modifiers.Add(Modifier);
					}
				}
			}
		}
	}
	return Modifiers;
}

// Gathers the selected modifiers that may be clustered.
static TArray<UModifierComponent*> GatherSelectedModifiers()
{
	return GatherSelectedModifiersMatching([](const UModifierComponent& Modifier) { return Modifier.SupportsClustering(); });
}

// Gathers the selected modifiers that already belong to a cluster.
static TArray<UModifierComponent*> GatherSelectedClusteredModifiers()
{
	return GatherSelectedModifiersMatching([](const UModifierComponent& Modifier) { return Modifier.HasClusterPath(); });
}

// Clusters the given modifiers under a new AMeshPartitionCluster.
// @param bAttachOwners parent-attaches the member actors to the cluster (which is independent of modifier clustering)
static void ClusterModifiers(const TArray<UModifierComponent*>& Modifiers, bool bAttachOwners)
{
	if (Modifiers.Num() < 2)
	{
		UE_LOGF(LogMegaMeshEditor, Warning,
			"MeshPartition.Cluster: select at least two clusterable modifiers (found %d); they may sit on the same actor.",
			Modifiers.Num());
		return;
	}

	UWorld* World = Modifiers[0]->GetWorld();
	if (World == nullptr)
	{
		UE_LOGF(LogMegaMeshEditor, Warning, "MeshPartition.Cluster: modifier has no world.");
		return;
	}

	if (!UModifierComponent::CanShareCluster(Modifiers))
	{
		UE_LOGF(LogMegaMeshEditor, Warning,
			"MeshPartition.Cluster: the selected modifiers do not all affect the same Mesh Partition; cluster each partition's modifiers separately.");
		return;
	}

	// Members must share a level: the cluster can only be authored into one level, and cross-level members would create ambiguity for cluster-registery lookup
	ULevel* MembersLevel = Modifiers[0]->GetOwner() ? Modifiers[0]->GetOwner()->GetLevel() : nullptr;
	for (const UModifierComponent* Modifier : Modifiers)
	{
		const AActor* Owner = Modifier->GetOwner();
		if (Owner != nullptr && Owner->GetLevel() != MembersLevel)
		{
			UE_LOGF(LogMegaMeshEditor, Warning,
				"MeshPartition.Cluster: the selected modifiers span more than one level; cluster each level's modifiers separately.");
			return;
		}
	}

	const FScopedTransaction Transaction(LOCTEXT("ClusterSelectedModifiers", "Cluster Selected Modifiers"));

	// Seed the shared settings from the first modifier's resolved values, so re-clustering an already-clustered selection keeps its layer.
	const FName SeedPriorityLayer = Modifiers[0]->GetResolvedType();
	const double SeedSubPriority = Modifiers[0]->GetResolvedPriority();
	AMeshPartition* SeedMeshPartition = Modifiers[0]->GetAffectedMeshPartition();

	FActorSpawnParameters SpawnParams;
	SpawnParams.bCreateActorPackage = true; // one file per actor, so editing the cluster does not dirty the level.
	SpawnParams.OverrideLevel = MembersLevel; // always place the cluster in the same level as its member modifiers

	// Place the cluster at the members' centroid so it streams with the region they occupy
	FVector Centroid = FVector::ZeroVector;
	int32 NumPlaced = 0;
	for (const UModifierComponent* Modifier : Modifiers)
	{
		if (const AActor* Owner = Modifier->GetOwner())
		{
			Centroid += Owner->GetActorLocation();
			++NumPlaced;
		}
	}
	if (NumPlaced > 0)
	{
		Centroid /= NumPlaced;
	}

	AMeshPartitionCluster* Cluster = World->SpawnActor<AMeshPartitionCluster>(AMeshPartitionCluster::StaticClass(), FTransform(Centroid), SpawnParams);
	if (Cluster == nullptr)
	{
		UE_LOGF(LogMegaMeshEditor, Warning, "MeshPartition.Cluster: failed to spawn AMeshPartitionCluster.");
		return;
	}

	Cluster->Modify();
	Cluster->SetPriorityLayer(SeedPriorityLayer);
	Cluster->SetSubPriority(SeedSubPriority);
	if (SeedMeshPartition != nullptr)
	{
		Cluster->SetAffectedMeshPartition(SeedMeshPartition);
		Cluster->AttachToActor(SeedMeshPartition, FAttachmentTransformRules::KeepWorldTransform);
	}
	if (const AActor* FirstOwner = Modifiers[0]->GetOwner())
	{
		FActorLabelUtilities::SetActorLabelUnique(Cluster, FString::Printf(TEXT("MC_%s"), *FirstOwner->GetActorLabel()));
	}

	for (UModifierComponent* Modifier : Modifiers)
	{
		Modifier->Modify();
		Modifier->SetCluster(Cluster);
		Modifier->PostEditChange();

		if (bAttachOwners)
		{
			if (AActor* Owner = Modifier->GetOwner())
			{
				Owner->Modify();
				Owner->AttachToActor(Cluster, FAttachmentTransformRules::KeepWorldTransform);
			}
		}
	}

	UE_LOGF(LogMegaMeshEditor, Display,
		"MeshPartition.Cluster: clustered %d modifier(s) under '%ls' (PriorityLayer=%ls SubPriority=%f attach=%d).",
		Modifiers.Num(), *Cluster->GetActorLabel(), *SeedPriorityLayer.ToString(), SeedSubPriority, bAttachOwners ? 1 : 0);
}

// Clusters the currently selected actors' modifiers. bAttachOwners also parent-attaches their actors, so the group moves together.
static void ClusterSelectedModifiers(bool bAttachOwners)
{
	ClusterModifiers(GatherSelectedModifiers(), bAttachOwners);
}

static FAutoConsoleCommand GClusterSelectedCmd(
	TEXT("MeshPartition.Cluster.ClusterSelected"),
	TEXT("Cluster the modifiers on the currently selected actors under a new AMeshPartitionCluster (seeded from the first modifier's priority layer, sub-priority and MeshPartition; membership only, actor attachment is unchanged)."),
	FConsoleCommandDelegate::CreateStatic(&ClusterSelectedModifiers, false));

// Defined below; both are used by the context menu.
static void UnclusterSelection(bool bRestoreOwnerParent);
static TArray<AMeshPartitionCluster*> GatherSelectedClusters();

void RegisterClusterContextMenu()
{
	UToolMenus* ToolMenus = UToolMenus::Get();
	if (ToolMenus == nullptr)
	{
		return;
	}

	FToolMenuOwnerScoped OwnerScoped(GClusterMenuOwner);

	UToolMenu* Menu = ToolMenus->ExtendMenu(TEXT("LevelEditor.ActorContextMenu"));
	if (Menu == nullptr)
	{
		return;
	}

	// Built dynamically: "Cluster" shows for 2+ modifiers, "Uncluster" for a clustered modifier or a selected cluster.
	Menu->AddDynamicSection(TEXT("MeshPartitionCluster"), FNewToolMenuDelegate::CreateLambda([](UToolMenu* InMenu)
	{
		if (GEditor == nullptr || GEditor->GetPIEWorldContext() != nullptr)
		{
			return;
		}

		const int32 NumModifiers = GatherSelectedModifiers().Num();
		const int32 NumClustered = GatherSelectedClusteredModifiers().Num();
		const int32 NumSelectedClusters = GatherSelectedClusters().Num();
		if (NumModifiers < 2 && NumClustered == 0 && NumSelectedClusters == 0)
		{
			return;
		}

		FToolMenuSection& Section = InMenu->FindOrAddSection(TEXT("MeshPartition"), LOCTEXT("MeshPartitionMenuSection", "Mesh Partition"));

		if (NumModifiers >= 2)
		{
			FToolUIAction ClusterAction;
			ClusterAction.ExecuteAction.BindLambda([](const FToolMenuContext&)
			{
				ClusterSelectedModifiers(/*bAttachOwners*/ true);
			});

			Section.AddMenuEntry(
				TEXT("ClusterModifiers"),
				LOCTEXT("ClusterModifiersLabel", "Cluster Modifiers"),
				LOCTEXT("ClusterModifiersTooltip", "Group the selected modifiers under a new cluster (shared priority layer) and attach them to it so they move together."),
				FSlateIcon(),
				ClusterAction);
		}

		if (NumClustered > 0 || NumSelectedClusters > 0)
		{
			FToolUIAction UnclusterAction;
			UnclusterAction.ExecuteAction.BindLambda([](const FToolMenuContext&)
			{
				UnclusterSelection(/*bRestoreOwnerParent*/ true);
			});

			// Selecting the cluster means "dissolve this whole cluster"; selecting members means "take these out of it".
			const FText UnclusterTooltip = NumSelectedClusters > 0
				? LOCTEXT("DissolveClusterTooltip", "Release every modifier from the selected cluster, then delete the cluster. Members that were attached to it are re-parented to whatever it was attached under, else their Mesh Partition. Each released member is dirtied.")
				: LOCTEXT("UnclusterModifiersTooltip", "Remove the selected modifiers from their cluster. Members that were attached to it are re-parented to whatever it was attached under, else their Mesh Partition. Each removed member is dirtied; the cluster actor is left in place.");

			Section.AddMenuEntry(
				TEXT("UnclusterModifiers"),
				LOCTEXT("UnclusterModifiersLabel", "Uncluster Modifiers"),
				UnclusterTooltip,
				FSlateIcon(),
				UnclusterAction);
		}
	}));
}

void UnregisterClusterContextMenu()
{
	if (UToolMenus* ToolMenus = UToolMenus::TryGet())
	{
		ToolMenus->UnregisterOwnerByName(GClusterMenuOwner);
	}
}

// Removes the given modifiers from their clusters. Opens no transaction, so callers wrap it in FScopedTransaction for undo.
// @param bRestoreOwnerParent re-parents each member's owner off the cluster, to whatever the cluster was attached under
static void UnclusterModifierMembers(TConstArrayView<UModifierComponent*> ClusteredModifiers, bool bRestoreOwnerParent)
{
	for (UModifierComponent* Modifier : ClusteredModifiers)
	{
		AMeshPartitionCluster* PreviousCluster = Modifier->GetLoadedCluster();

		Modifier->Modify();
		Modifier->SetCluster(nullptr);
		Modifier->PostEditChange();

		if (bRestoreOwnerParent)
		{
			AActor* Owner = Modifier->GetOwner();
			// Only re-parent an owner attached to the cluster it is leaving
			// A streamed-out cluster's attachment survives unclustering rather than detaching from an actor we cannot see.
			if (Owner == nullptr || PreviousCluster == nullptr || Owner->GetAttachParentActor() != PreviousCluster)
			{
				continue;
			}

			AActor* NewParent = PreviousCluster->GetAttachParentActor();
			// Modifier actors are attached to their MeshPartition when created, so default to re-attaching them there
			if (NewParent == nullptr)
			{
				NewParent = Modifier->GetAffectedMeshPartition();
			}

			Owner->Modify();
			if (NewParent != nullptr)
			{
				Owner->AttachToActor(NewParent, FAttachmentTransformRules::KeepWorldTransform);
			}
			else
			{
				Owner->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
			}
		}
	}
}

// Gathers all loaded modifiers that resolve to this cluster, selected or not.
static TArray<UModifierComponent*> GatherClusterMembers(const AMeshPartitionCluster& InCluster)
{
	TArray<UModifierComponent*> Members;
	for (TObjectIterator<UModifierComponent> It; It; ++It)
	{
		UModifierComponent* Modifier = *It;
		// Test HasClusterPath() first as a cheap filter before GetLoadedCluster()'s registry lookup
		if (IsValid(Modifier) && Modifier->HasClusterPath() && Modifier->GetLoadedCluster() == &InCluster)
		{
			Members.Add(Modifier);
		}
	}
	return Members;
}

// Removes the given modifiers from their clusters, leaving the cluster actors in place.
static void UnclusterModifiers(const TArray<UModifierComponent*>& ClusteredModifiers, bool bRestoreOwnerParent)
{
	if (ClusteredModifiers.IsEmpty())
	{
		UE_LOGF(LogMegaMeshEditor, Warning, "MeshPartition.Cluster: no clustered modifiers on the selected actors.");
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("UnclusterSelectedModifiers", "Uncluster Selected Modifiers"));

	UnclusterModifierMembers(ClusteredModifiers, bRestoreOwnerParent);

	UE_LOGF(LogMegaMeshEditor, Display,
		"MeshPartition.Cluster: removed %d modifier(s) from their cluster(s) (reparent=%d).",
		ClusteredModifiers.Num(), bRestoreOwnerParent ? 1 : 0);
}

// Releases every loaded member from the given clusters, then destroys them.
static void DissolveClusters(TConstArrayView<AMeshPartitionCluster*> InClusters)
{
	if (InClusters.IsEmpty())
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("DissolveClusters", "Uncluster Modifiers"));

	int32 TotalMembers = 0;
	for (AMeshPartitionCluster* Cluster : InClusters)
	{
		const TArray<UModifierComponent*> Members = GatherClusterMembers(*Cluster);
		TotalMembers += Members.Num();

		UnclusterModifierMembers(Members, /*bRestoreOwnerParent*/ true);

		if (UWorld* World = Cluster->GetWorld())
		{
			World->DestroyActor(Cluster);
		}
	}

	UE_LOGF(LogMegaMeshEditor, Display,
		"MeshPartition.Cluster: dissolved %d cluster(s), releasing %d modifier(s).",
		InClusters.Num(), TotalMembers);
}

// Gathers the cluster actors in the current selection.
static TArray<AMeshPartitionCluster*> GatherSelectedClusters()
{
	TArray<AMeshPartitionCluster*> Clusters;
	if (GEditor == nullptr)
	{
		return Clusters;
	}

	if (USelection* SelectedActors = GEditor->GetSelectedActors())
	{
		for (FSelectionIterator It(*SelectedActors); It; ++It)
		{
			if (AMeshPartitionCluster* Cluster = Cast<AMeshPartitionCluster>(*It))
			{
				Clusters.Add(Cluster);
			}
		}
	}
	return Clusters;
}

static void UnclusterSelectedModifiers(bool bRestoreOwnerParent)
{
	UnclusterModifiers(GatherSelectedClusteredModifiers(), bRestoreOwnerParent);
}

// Uncluster for the current selection: a selected cluster is dissolved whole, while selected members of other clusters just leave theirs.
static void UnclusterSelection(bool bRestoreOwnerParent)
{
	const FScopedTransaction Transaction(LOCTEXT("UnclusterSelection", "Uncluster Modifiers"));

	const TArray<AMeshPartitionCluster*> SelectedClusters = GatherSelectedClusters();

	TSet<UModifierComponent*> MembersHandledByDissolve;
	for (const AMeshPartitionCluster* Cluster : SelectedClusters)
	{
		MembersHandledByDissolve.Append(GatherClusterMembers(*Cluster));
	}

	TArray<UModifierComponent*> MembersOfUnselectedClusters;
	for (UModifierComponent* Modifier : GatherSelectedClusteredModifiers())
	{
		if (!MembersHandledByDissolve.Contains(Modifier))
		{
			MembersOfUnselectedClusters.Add(Modifier);
		}
	}

	if (!MembersOfUnselectedClusters.IsEmpty())
	{
		UnclusterModifiers(MembersOfUnselectedClusters, bRestoreOwnerParent);
	}

	DissolveClusters(SelectedClusters);
}

static FAutoConsoleCommand GUnclusterSelectedCmd(
	TEXT("MeshPartition.Cluster.UnclusterSelected"),
	TEXT("Remove the modifiers on the currently selected actors from their clusters (dirties each removed member; the cluster actor is left in place; membership only, actor attachment is unchanged)."),
	FConsoleCommandDelegate::CreateStatic(&UnclusterSelectedModifiers, false));
} // namespace UE::MeshPartition

#undef LOCTEXT_NAMESPACE
