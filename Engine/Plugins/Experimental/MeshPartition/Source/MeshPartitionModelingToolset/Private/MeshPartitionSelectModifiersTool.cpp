// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionSelectModifiersTool.h"

#include "Algo/AnyOf.h"
#include "BaseBehaviors/MouseHoverBehavior.h"
#include "BaseBehaviors/MouseWheelBehavior.h"
#include "InputState.h" // FInputDeviceState
#include "InteractiveToolManager.h"
#include "ToolSceneQueriesUtil.h"
#include "ToolContextInterfaces.h"

#include "MeshPartition.h"
#include "MeshPartitionCluster.h"
#include "MeshPartitionClusterRegistry.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionEditorComponent.h"
#include "MeshPartitionEditorSubsystem.h"
#include "MeshPartitionModifierComponent.h"
#include "MeshPartitionIsolationShading.h"
#include "MeshPartitionModelingSettings.h"
#include "MeshPartitionPreviewSection.h"
#include "MeshPartitionTedsFactory.h"
#include "Modifiers/MeshPartitionEditableModifierBase.h"

#include "Editor.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "EngineUtils.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "PrimitiveDrawingUtils.h"
#include "ScopedTransaction.h"
#include "Selection.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshPartitionSelectModifiersTool)

#define LOCTEXT_NAMESPACE "USelectModifiersTool"

namespace UE::MeshPartition
{

namespace MeshPartitionSelectModifiersToolLocals
{
	/** Nesting depth of a cluster row, which the picker turns into an indent. */
	constexpr int32 ClusterEntryDepth = 1;

	/** Wheel behavior modifier that switches the wheel from resizing to stepping through the picker. */
	constexpr int32 CtrlModifierID = 1;

	/** @return The priority layers the target Mesh Partition declares, in stack order. Empty without a target or a definition. */
	TConstArrayView<FName> GetDeclaredLayers(const USelectModifiersToolProperties& InProperties)
	{
		const UMeshPartitionDefinition* Definition = InProperties.TargetMeshPartition ? InProperties.TargetMeshPartition->GetMeshPartitionDefinition() : nullptr;

		return Definition ? Definition->GetModifierTypePriorities() : TConstArrayView<FName>();
	}

	void AddEntry(TArray<FModifierSelectionEntry>& InOutEntries, const FModifierSelectionTarget& InTarget, const FText& InDisplayName, const int32 InDepth = 0)
	{
		FModifierSelectionEntry& Entry = InOutEntries.AddDefaulted_GetRef();

		Entry.Target = InTarget;
		Entry.DisplayName = InDisplayName;
		Entry.Depth = InDepth;
	}

	/** One cluster offered by the picker, read from the loaded actor when there is one, else from its World Partition descriptor. */
	struct FTargetCluster
	{
		FSoftObjectPath Path;
		FString Label;
		FName PriorityLayer;
		double SubPriority = 0.0;
		bool bLoaded = true;
	};

	void AddClusterEntry(TArray<FModifierSelectionEntry>& InOutEntries, const FTargetCluster& InCluster)
	{
		FModifierSelectionTarget Target;

		Target.SelectionType = EModifierSelectionType::Cluster;
		Target.Layer = InCluster.PriorityLayer;
		Target.ClusterPath = InCluster.Path;

		const FText DisplayName = InCluster.bLoaded
			? FText::FromString(InCluster.Label)
			: FText::Format(LOCTEXT("UnloadedClusterRow", "{0} (Not Loaded)"), FText::FromString(InCluster.Label));

		AddEntry(InOutEntries, Target, DisplayName, ClusterEntryDepth);
	}

	void AddLayerlessEntry(TArray<FModifierSelectionEntry>& InOutEntries, const EModifierSelectionType InSelectionType, const FText& InDisplayName)
	{
		FModifierSelectionTarget Target;
		Target.SelectionType = InSelectionType;

		AddEntry(InOutEntries, Target, InDisplayName);
	}

	/** @return The loaded clusters targeting InMeshPartition, one entry per distinct cluster (placements collapsed). */
	TArray<FTargetCluster> GatherTargetClusters(const AMeshPartition& InMeshPartition)
	{
		const FClusterRegistry* Registry = UMeshPartitionEditorSubsystem::GetClusterRegistry();

		if (Registry == nullptr)
		{
			return {};
		}

		TArray<FTargetCluster> Clusters;
		TSet<FString> SeenSubPaths;

		for (AMeshPartitionCluster* Cluster : Registry->GetLoadedClusters())
		{
			if (Cluster->GetAffectedMeshPartition() != &InMeshPartition)
			{
				continue;
			}

			const FSoftObjectPath ClusterPath(Cluster);

			bool bAlreadySeen = false;
			SeenSubPaths.Add(ClusterPath.GetSubPathString(), &bAlreadySeen);

			if (bAlreadySeen)
			{
				continue;
			}

			FTargetCluster& TargetCluster = Clusters.AddDefaulted_GetRef();

			TargetCluster.Path = ClusterPath;
			TargetCluster.Label = Cluster->GetActorLabel();
			TargetCluster.PriorityLayer = Cluster->GetPriorityLayer();
			TargetCluster.SubPriority = Cluster->GetSubPriority();
		}

		return Clusters;
	}

	void AddSelectedClusterIfUnloaded(TArray<FTargetCluster>& InOutClusters, const USelectModifiersToolProperties& InProperties)
	{
		const FModifierSelectionTarget& SelectionTarget = InProperties.SelectionTarget;

		if (SelectionTarget.SelectionType != EModifierSelectionType::Cluster)
		{
			return;
		}

		const bool bAlreadyExists = InOutClusters.ContainsByPredicate([&SelectionTarget](const FTargetCluster& InCluster)
		{
			return FClusterRegistry::RefersToSameCluster(InCluster.Path, SelectionTarget.ClusterPath);
		});

		if (bAlreadyExists)
		{
			return;
		}

		const FClusterRegistry* Registry = UMeshPartitionEditorSubsystem::GetClusterRegistry();

		if (Registry == nullptr)
		{
			return;
		}

		const ULevel* Level = InProperties.TargetMeshPartition->GetLevel();

		// Loaded but not gathered above means it targets another partition, which is a real reason to drop the row.
		if (Registry->FindLoadedCluster(Level, SelectionTarget.ClusterPath) != nullptr)
		{
			return;
		}

		const TOptional<FClusterDescInfo> ClusterInfo = Registry->FindClusterInfo(Level, SelectionTarget.ClusterPath);

		if (!ClusterInfo.IsSet())
		{
			return;
		}

		FTargetCluster& TargetCluster = InOutClusters.AddDefaulted_GetRef();

		TargetCluster.Path = SelectionTarget.ClusterPath;
		TargetCluster.Label = Registry->FindClusterLabel(Level, SelectionTarget.ClusterPath);
		TargetCluster.PriorityLayer = ClusterInfo->PriorityLayer;
		TargetCluster.SubPriority = ClusterInfo->SubPriority;
		TargetCluster.bLoaded = false;
	}

	TArray<FModifierSelectionEntry> BuildSelectionEntries(const USelectModifiersToolProperties& InProperties)
	{
		TArray<FModifierSelectionEntry> Entries;

		if (InProperties.TargetMeshPartition == nullptr)
		{
			return Entries;
		}

		TArray<FTargetCluster> Clusters = GatherTargetClusters(*InProperties.TargetMeshPartition);
		AddSelectedClusterIfUnloaded(Clusters, InProperties);

		Clusters.Sort([](const FTargetCluster& InLeft, const FTargetCluster& InRight)
		{
			if (InLeft.SubPriority != InRight.SubPriority)
			{
				return InLeft.SubPriority > InRight.SubPriority;
			}

			return InLeft.Label < InRight.Label;
		});

		const TConstArrayView<FName> DeclaredLayers = GetDeclaredLayers(InProperties);

		AddLayerlessEntry(Entries, EModifierSelectionType::Unassigned, LOCTEXT("UnassignedRow", "None"));

		for (const FTargetCluster& Cluster : Clusters)
		{
			if (!DeclaredLayers.Contains(Cluster.PriorityLayer))
			{
				AddClusterEntry(Entries, Cluster);
			}
		}

		for (int32 LayerIndex = DeclaredLayers.Num() - 1; LayerIndex >= 0; --LayerIndex)
		{
			const FName& DeclaredLayer = DeclaredLayers[LayerIndex];

			FModifierSelectionTarget LayerTarget;
			LayerTarget.SelectionType = EModifierSelectionType::PriorityLayer;
			LayerTarget.Layer = DeclaredLayer;

			AddEntry(Entries, LayerTarget, FText::FromName(DeclaredLayer));

			for (const FTargetCluster& Cluster : Clusters)
			{
				if (Cluster.PriorityLayer == DeclaredLayer)
				{
					AddClusterEntry(Entries, Cluster);
				}
			}
		}

		AddLayerlessEntry(Entries, EModifierSelectionType::BaseProviders, LOCTEXT("BaseProviderRow", "<Base Provider>"));

		return Entries;
	}

	/** The target to fall back to: the definition's first declared layer, or the base providers when it declares none. */
	FModifierSelectionTarget GetDefaultSelectionTarget(const USelectModifiersToolProperties& InProperties)
	{
		const TConstArrayView<FName> DeclaredLayers = GetDeclaredLayers(InProperties);
		FModifierSelectionTarget Target;

		if (DeclaredLayers.IsEmpty())
		{
			Target.SelectionType = EModifierSelectionType::BaseProviders;

			return Target;
		}

		Target.SelectionType = EModifierSelectionType::PriorityLayer;
		Target.Layer = DeclaredLayers[0];

		return Target;
	}

	/** Selection test of one of a modifier's (axis-aligned) bounds against the active selection shape. InQueryBounds is
	    the shape's enclosing AABB, which is the whole test for Box. */
	bool ShapeIntersectsBounds(const FVector& InCenter, const USelectModifiersToolProperties& InProperties, const FBox& InQueryBounds, const FBox& InModifierBounds)
	{
		switch (InProperties.SelectionShape)
		{
		case EMeshPartitionSelectionShape::Sphere:
			return FMath::SphereAABBIntersection(InCenter, InProperties.Radius * InProperties.Radius, InModifierBounds);

		case EMeshPartitionSelectionShape::Cylinder:
		{
			// Cylinder is Z-axis aligned: require a Z-range overlap, then test the box's closest XY point to the axis.
			const double HalfHeight = InProperties.CylinderHeight * 0.5;

			if ((InModifierBounds.Min.Z > (InCenter.Z + HalfHeight)) || (InModifierBounds.Max.Z < (InCenter.Z - HalfHeight)))
			{
				return false;
			}

			const double ClosestX = FMath::Clamp(InCenter.X, InModifierBounds.Min.X, InModifierBounds.Max.X);
			const double ClosestY = FMath::Clamp(InCenter.Y, InModifierBounds.Min.Y, InModifierBounds.Max.Y);
			const double DeltaX = ClosestX - InCenter.X;
			const double DeltaY = ClosestY - InCenter.Y;
			const double RadiusSquared = InProperties.Radius * InProperties.Radius;
			
			return ((DeltaX * DeltaX) + (DeltaY * DeltaY)) <= RadiusSquared;
		}
		case EMeshPartitionSelectionShape::Box:
		default:
			return InModifierBounds.Intersect(InQueryBounds);
		}
	}

	bool ShapeIntersectsModifier(const FVector& InCenter, const USelectModifiersToolProperties& InProperties, const FBox& InQueryBounds, const MeshPartition::UModifierComponent& InModifier)
	{
		auto IntersectsBounds = [&InCenter, &InProperties, &InQueryBounds](const FBox& InModifierBounds)
		{
			return ShapeIntersectsBounds(InCenter, InProperties, InQueryBounds, InModifierBounds);
		};

		if (const MeshPartition::UEditableModifierBase* EditableModifier = Cast<const MeshPartition::UEditableModifierBase>(&InModifier))
		{
			// Every selection shape is world-axis-aligned, so a rotated edit volume is tested by its world AABB.
			return Algo::AnyOf(EditableModifier->GetBoundsForEdit(), [&IntersectsBounds](const Geometry::FOrientedBox3d& InEditBox)
			{
				return IntersectsBounds(FBox(InEditBox));
			});
		}

		return Algo::AnyOf(InModifier.ComputeBounds(), IntersectsBounds);
	}

	/** @return What a target selects, worded to complete "Selected N modifier(s) of ...". */
	FText DescribeSelectionTarget(const USelectModifiersToolProperties& InProperties, const FModifierSelectionTarget& InTarget)
	{
		switch (InTarget.SelectionType)
		{
		case EModifierSelectionType::BaseProviders:
			return LOCTEXT("BaseProviderSelectionTarget", "the base providers");

		case EModifierSelectionType::Cluster:
		{
			const FClusterRegistry* Registry = UMeshPartitionEditorSubsystem::GetClusterRegistry();
			const ULevel* Level = InProperties.TargetMeshPartition ? InProperties.TargetMeshPartition->GetLevel() : nullptr;
			const FString Label = Registry ? Registry->FindClusterLabel(Level, InTarget.ClusterPath) : FString();

			return FText::Format(LOCTEXT("ClusterSelectionTarget", "cluster '{0}'"),
								 FText::FromString(Label.IsEmpty() ? InTarget.ClusterPath.GetSubPathString() : Label));
		}

		case EModifierSelectionType::Unassigned:
			return LOCTEXT("UnassignedSelectionTarget", "no layer");

		case EModifierSelectionType::PriorityLayer:
			return FText::Format(LOCTEXT("LayerSelectionTarget", "layer '{0}'"), FText::FromName(InTarget.Layer));
		}

		return FText::GetEmpty();
	}
}

// -------------------------------------------------------------------------------------------------------------------------

bool RefersToSameSelection(const FModifierSelectionTarget& InTarget, const FModifierSelectionTarget& InOtherTarget)
{
	if (InTarget.SelectionType != InOtherTarget.SelectionType)
	{
		return false;
	}

	switch (InTarget.SelectionType)
	{
	case EModifierSelectionType::Cluster:
		return FClusterRegistry::RefersToSameCluster(InTarget.ClusterPath, InOtherTarget.ClusterPath);

	case EModifierSelectionType::PriorityLayer:
		return InTarget.Layer == InOtherTarget.Layer;

	// The base providers and the unassigned bucket have no layer or path of their own, so the type alone names them.
	case EModifierSelectionType::BaseProviders:
	case EModifierSelectionType::Unassigned:
		return true;
	}

	return false;
}

// -------------------------------------------------------------------------------------------------------------------------
// USelectModifiersToolProperties

TArray<FModifierSelectionEntry> USelectModifiersToolProperties::GetSelectionEntries() const
{
	return MeshPartitionSelectModifiersToolLocals::BuildSelectionEntries(*this);
}

// -------------------------------------------------------------------------------------------------------------------------
// USelectModifiersToolBuilder

bool USelectModifiersToolBuilder::CanBuildTool(const FToolBuilderState& InSceneState) const
{
	return true;
}

UInteractiveTool* USelectModifiersToolBuilder::BuildTool(const FToolBuilderState& InSceneState) const
{
	USelectModifiersTool* NewTool = NewObject<USelectModifiersTool>(InSceneState.ToolManager);
	NewTool->SetWorld(InSceneState.World);
	return NewTool;
}

// -------------------------------------------------------------------------------------------------------------------------
// USelectModifiersTool

USelectModifiersTool::USelectModifiersTool() = default;

USelectModifiersTool::~USelectModifiersTool() = default;

void USelectModifiersTool::SetWorld(UWorld* InWorld)
{
	World = InWorld;
}

void USelectModifiersTool::Setup()
{
	USingleClickTool::Setup();

	SetToolDisplayName(LOCTEXT("ToolName", "Select Modifiers"));

	UMouseHoverBehavior* HoverBehavior = NewObject<UMouseHoverBehavior>(this);
	HoverBehavior->Initialize(this);
	AddInputBehavior(HoverBehavior);

	// Gate capture to shift or ctrl so unmodified wheel is left to the viewport (camera zoom).
	UMouseWheelInputBehavior* WheelBehavior = NewObject<UMouseWheelInputBehavior>(this);
	WheelBehavior->Initialize(this);
	WheelBehavior->ModifierCheckFunc = [](const FInputDeviceState& InInput) { return InInput.bShiftKeyDown || InInput.bCtrlKeyDown; };
	WheelBehavior->Modifiers.RegisterModifier(MeshPartitionSelectModifiersToolLocals::CtrlModifierID, FInputDeviceState::IsCtrlKeyDown);
	AddInputBehavior(WheelBehavior);

	Properties = NewObject<USelectModifiersToolProperties>(this);
	AddToolPropertySource(Properties);
	Properties->RestoreProperties(this);

	SelectionMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/MeshPartition/Materials/M_Selection.M_Selection"));

	InitializeDefaultTarget();

	IsolationShading = MakeUnique<FIsolationShading>();
	UpdateIsolationShading();

	GetToolManager()->DisplayMessage(LOCTEXT("ToolMessage", "Move the cursor to position the selection shape, then click to select the modifiers of the chosen layer or cluster inside it. Shift + Mouse Wheel resizes the volume, Ctrl + Mouse Wheel changes the layer or cluster."),
									 EToolMessageLevel::UserNotification);
}

void USelectModifiersTool::Shutdown(EToolShutdownType InShutdownType)
{
	// Persist so the next activation reuses the last selection/shape/size (RestoreProperties in Setup reads this back).
	if (Properties)
	{
		Properties->SaveProperties(this);
	}

	IsolationShading.Reset();

	USingleClickTool::Shutdown(InShutdownType);
}

void USelectModifiersTool::OnTick(float InDeltaTime)
{
	USingleClickTool::OnTick(InDeltaTime);

	// Every tick: rebuilds respawn the preview sections, and the target can be changed in the details panel. Cheap when
	// neither changed.
	UpdateIsolationShading();
}

void USelectModifiersTool::UpdateIsolationShading()
{
	if (!IsolationShading || !Properties)
	{
		return;
	}

	const AMeshPartition* const TargetMeshPartition = Properties->TargetMeshPartition;

	// Deliberately not gated by the Highlight Editing Region setting, which only covers editing tools: this gray-out
	// shows what can be selected.
	if (!TargetMeshPartition)
	{
		IsolationShading->Reset();
		return;
	}

	// A target without preview sections leaves everything grayed out: nothing in it can be selected.
	const UMeshPartitionEditorComponent* const EditorComponent = Cast<UMeshPartitionEditorComponent>(TargetMeshPartition->GetMeshPartitionComponent());

	if (EditorComponent)
	{
		EditorComponent->ForAllPreviewSections([this](APreviewSection* InPreviewSection)
		{
			InPreviewSection->ForAllPrimitiveComponents([this](UPrimitiveComponent* InComponent)
			{
				IsolatedComponents.Add(InComponent);
				return true;
			});

			return true;
		});
	}

	IsolationShading->Update(World, IsolatedComponents);

	// Emptied so no pointers outlive this call, but kept allocated for the next tick.
	IsolatedComponents.Reset();
}

void USelectModifiersTool::InitializeDefaultTarget()
{
	if (!World || !Properties)
	{
		return;
	}

	// The target isn't persisted across activations (TransientToolProperty), so this normally runs every time.
	if (!Properties->TargetMeshPartition)
	{
		// A pick from an earlier activation wins over the outliner, as long as it's still in this world.
		MeshPartition::AMeshPartition* const PickedMeshPartition = Properties->PickedMeshPartition.Get();

		if (PickedMeshPartition && (PickedMeshPartition->GetWorld() == World))
		{
			Properties->TargetMeshPartition = PickedMeshPartition;
		}
		else
		{
			Properties->TargetMeshPartition = UMegaMeshTedsFactory::GetActiveMeshPartition(*World);
		}
	}

	if (!Properties->TargetMeshPartition)
	{
		TActorIterator<MeshPartition::AMeshPartition> ActorIt(World);

		if (ActorIt)
		{
			Properties->TargetMeshPartition = *ActorIt;
		}
	}

	ResetSelectionTargetIfUnavailable();
}

bool USelectModifiersTool::ResetSelectionTargetIfUnavailable()
{
	if (!Properties)
	{
		return false;
	}

	using namespace MeshPartitionSelectModifiersToolLocals;

	// A target the current partition doesn't offer (repointed partition, deleted cluster, undeclared layer) falls back.
	const TArray<FModifierSelectionEntry> Entries = BuildSelectionEntries(*Properties);
	const bool bTargetStillExists = Entries.ContainsByPredicate([this](const FModifierSelectionEntry& InEntry)
	{
		return RefersToSameSelection(InEntry.Target, Properties->SelectionTarget);
	});

	if (bTargetStillExists)
	{
		return false;
	}

	Properties->SelectionTarget = GetDefaultSelectionTarget(*Properties);

	return true;
}

void USelectModifiersTool::OnPropertyModified(UObject* InPropertySet, FProperty* InProperty)
{
	Super::OnPropertyModified(InPropertySet, InProperty);

	if (InProperty && (InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(USelectModifiersToolProperties, TargetMeshPartition)))
	{
		Properties->PickedMeshPartition = Properties->TargetMeshPartition;

		if (ResetSelectionTargetIfUnavailable())
		{
			// The picker caches its rows, so it has to be rebuilt against the new partition to show the fallback.
			NotifyOfPropertyChangeByTool(Properties);
		}
	}
}

FBox USelectModifiersTool::GetQueryBounds() const
{
	if (!Properties)
	{
		return FBox(CurrentBoxCenter, CurrentBoxCenter);
	}

	switch (Properties->SelectionShape)
	{
	case EMeshPartitionSelectionShape::Sphere:
	{
		const FVector Extents(Properties->Radius);
		return FBox(CurrentBoxCenter - Extents, CurrentBoxCenter + Extents);
	}
	case EMeshPartitionSelectionShape::Cylinder:
	{
		const FVector Extents(Properties->Radius, Properties->Radius, Properties->CylinderHeight * 0.5);
		return FBox(CurrentBoxCenter - Extents, CurrentBoxCenter + Extents);
	}
	case EMeshPartitionSelectionShape::Box:
	default:
	{
		const FVector HalfSize = Properties->BoxSize * 0.5;
		return FBox(CurrentBoxCenter - HalfSize, CurrentBoxCenter + HalfSize);
	}
	}
}

void USelectModifiersTool::UpdateBoxCenter(const FInputDeviceRay& InDevicePos)
{
	const FRay WorldRay = InDevicePos.WorldRay;

	FHitResult Hit;
	
	if (ToolSceneQueriesUtil::FindNearestVisibleObjectHit(this, Hit, WorldRay))
	{
		CurrentBoxCenter = Hit.ImpactPoint;
		bHasValidPosition = true;
		return;
	}

	// Fall back to the Z=0 ground plane when nothing in the scene is hit.
	const double IntersectParam = FMath::RayPlaneIntersectionParam(WorldRay.Origin, WorldRay.Direction, FPlane(FVector::ZeroVector, FVector::UpVector));
	
	if ((IntersectParam > 0.0) && FMath::IsFinite(IntersectParam))
	{
		CurrentBoxCenter = WorldRay.Origin + WorldRay.Direction * IntersectParam;
		bHasValidPosition = true;
	}
	else
	{
		bHasValidPosition = false;
	}
}

void USelectModifiersTool::SelectModifiersInShape()
{
	if (!Properties || !Properties->TargetMeshPartition || !GEditor)
	{
		return;
	}

	UMeshPartitionEditorComponent* EditorComponent = Cast<UMeshPartitionEditorComponent>(Properties->TargetMeshPartition->GetMeshPartitionComponent());

	if (!EditorComponent)
	{
		GetToolManager()->DisplayMessage(LOCTEXT("NoEditorComponent", "The target Mesh Partition has no editor component to query."),
										 EToolMessageLevel::UserWarning);
		return;
	}

	const FBox QueryBounds = GetQueryBounds();
	const MeshPartition::FModifierSelectionTarget SelectionTarget = Properties->SelectionTarget;
	const TArray<MeshPartition::UModifierComponent*> ModifierCandidates = EditorComponent->GetModifiersFiltered(
		[&SelectionTarget](const MeshPartition::UModifierComponent* InModifier)
		{
			if (!InModifier->IsRegistered())
			{
				return false;
			}

			if (SelectionTarget.SelectionType == MeshPartition::EModifierSelectionType::BaseProviders)
			{
				return InModifier->IsBase();
			}

			if (InModifier->IsBase())
			{
				return false;
			}

			switch (SelectionTarget.SelectionType)
			{
			case MeshPartition::EModifierSelectionType::Cluster:
				return FClusterRegistry::RefersToSameCluster(InModifier->GetClusterPath(), SelectionTarget.ClusterPath);

			case MeshPartition::EModifierSelectionType::Unassigned:
				return InModifier->GetResolvedType().IsNone();

			case MeshPartition::EModifierSelectionType::PriorityLayer:
				return InModifier->GetResolvedType() == SelectionTarget.Layer;

			case MeshPartition::EModifierSelectionType::BaseProviders:
				break; // Returned above, before the base modifiers are excluded.
			}

			return false;
		});

	const FScopedTransaction Transaction(LOCTEXT("SelectModifiersTransaction", "Select Modifiers"));

	USelection* const ActorSelection = GEditor->GetSelectedActors();
	// Don't show modifier bounds when used in the select -> sculpt workflow to avoid unnecessary noise.
	const bool bShowSelectedModifierBounds = NextToolIdentifier.IsEmpty() && (ActorSelection != nullptr);

	if (bShowSelectedModifierBounds)
	{
		ActorSelection->BeginBatchSelectOperation();
	}

	constexpr bool bNoteSelectionChange = false;
	constexpr bool bDeselectBSPSurfs = true;
	GEditor->SelectNone(bNoteSelectionChange, bDeselectBSPSurfs);

	TArray<MeshPartition::UModifierComponent*> SelectedModifiers;

	for (MeshPartition::UModifierComponent* Modifier : ModifierCandidates)
	{
		if (!MeshPartitionSelectModifiersToolLocals::ShapeIntersectsModifier(CurrentBoxCenter, *Properties, QueryBounds, *Modifier))
		{
			continue;
		}

		constexpr bool bSelected = true;
		constexpr bool bNotify = false;

		if (AActor* Owner = Modifier->GetOwner())
		{
			GEditor->SelectActor(Owner, bSelected, bNotify);
		}

		GEditor->SelectComponent(Modifier, bSelected, bNotify);
		SelectedModifiers.Add(Modifier);
	}

	if (bShowSelectedModifierBounds)
	{
		constexpr bool bNotifyBatchEnd = false;
		ActorSelection->EndBatchSelectOperation(bNotifyBatchEnd);
	}

	GEditor->NoteSelectionChange();

	if (bShowSelectedModifierBounds)
	{
		if (UTypedElementSelectionSet* const SelectionSet = ActorSelection->GetElementSelectionSet())
		{
			SelectionSet->NotifyPendingChanges();
		}
	}

	const FText SelectionDescription = MeshPartitionSelectModifiersToolLocals::DescribeSelectionTarget(*Properties, SelectionTarget);

	GetToolManager()->DisplayMessage(FText::Format(LOCTEXT("SelectionResult", "Selected {0} modifier(s) of {1}."), SelectedModifiers.Num(), SelectionDescription),
									 EToolMessageLevel::UserNotification);

	// "Select-then-edit" flow: end the tool once something was selected. A request rather than an immediate EndTool,
	//  so shutdown happens after this input is processed. A click that selected nothing leaves the tool active.
	if (!NextToolIdentifier.IsEmpty() && !SelectedModifiers.IsEmpty())
	{
		GetToolManager()->PostActiveToolShutdownRequest(this, EToolShutdownType::Completed);
	}
}

void USelectModifiersTool::Render(IToolsContextRenderAPI* InRenderAPI)
{
	if (!bHasValidPosition || !InRenderAPI || !Properties)
	{
		return;
	}

	FPrimitiveDrawInterface* PDI = InRenderAPI->GetPrimitiveDrawInterface();

	if (!PDI)
	{
		return;
	}

	// Render the selection volume as a solid (material-shaded) shape, or as a wireframe when the user setting asks for it
	// or the material is missing.
	const bool bDrawSolid = UMeshPartitionModelingSettings::Get()->GetSolidSelectionVolume();
	const FMaterialRenderProxy* MaterialProxy = (bDrawSolid && SelectionMaterial) ? SelectionMaterial->GetRenderProxy() : nullptr;

	if (!MaterialProxy)
	{
		constexpr float LineThickness = 5.0f;
		constexpr float DepthBias = 0.0f;
		constexpr bool bScreenSpace = true;
		constexpr FLinearColor SelectionColor(0.83f, 0.37f, 0.f, 1.f);

		switch (Properties->SelectionShape)
		{
		case EMeshPartitionSelectionShape::Sphere:
			DrawWireSphereAutoSides(PDI, CurrentBoxCenter, SelectionColor, Properties->Radius, SDPG_World, LineThickness, DepthBias, bScreenSpace);
			break;
		case EMeshPartitionSelectionShape::Cylinder:
		{
			constexpr int32 NumSides = 16;
			DrawWireCylinder(PDI, CurrentBoxCenter, FVector::ForwardVector, FVector::RightVector, FVector::UpVector,
							 SelectionColor, Properties->Radius, Properties->CylinderHeight * 0.5, NumSides, SDPG_World, LineThickness, DepthBias, bScreenSpace);
			break;
		}
		case EMeshPartitionSelectionShape::Box:
		default:
			DrawWireBox(PDI, GetQueryBounds(), SelectionColor, SDPG_World, LineThickness, DepthBias, bScreenSpace);
			break;
		}

		return;
	}

	switch (Properties->SelectionShape)
	{
	case EMeshPartitionSelectionShape::Sphere:
	{
		constexpr int32 NumSides = 24;
		constexpr int32 NumRings = 12;
		DrawSphere(PDI, CurrentBoxCenter, FRotator::ZeroRotator, FVector(Properties->Radius), NumSides, NumRings, MaterialProxy, SDPG_World);
		break;
	}
	case EMeshPartitionSelectionShape::Cylinder:
	{
		constexpr uint32 NumSides = 24;
		DrawCylinder(PDI, CurrentBoxCenter, FVector::ForwardVector, FVector::RightVector, FVector::UpVector,
					 Properties->Radius, Properties->CylinderHeight * 0.5, NumSides, MaterialProxy, SDPG_World);
		break;
	}
	case EMeshPartitionSelectionShape::Box:
	default:
	{
		const FMatrix BoxToWorld = FTranslationMatrix(CurrentBoxCenter);
		const FVector Radii = Properties->BoxSize * 0.5;
		DrawBox(PDI, BoxToWorld, Radii, MaterialProxy, SDPG_World);
		break;
	}
	}
}

FInputRayHit USelectModifiersTool::IsHitByClick(const FInputDeviceRay& InClickPos)
{
	FInputRayHit Result;
	Result.bHit = true;
	return Result;
}

void USelectModifiersTool::OnClicked(const FInputDeviceRay& InClickPos)
{
	UpdateBoxCenter(InClickPos);
	
	if (bHasValidPosition)
	{
		SelectModifiersInShape();
	}
}

FInputRayHit USelectModifiersTool::BeginHoverSequenceHitTest(const FInputDeviceRay& InPressPos)
{
	FInputRayHit Result;
	Result.bHit = true;
	return Result;
}

void USelectModifiersTool::OnBeginHover(const FInputDeviceRay& InDevicePos)
{
	UpdateBoxCenter(InDevicePos);
}

bool USelectModifiersTool::OnUpdateHover(const FInputDeviceRay& InDevicePos)
{
	UpdateBoxCenter(InDevicePos);
	return true;
}

void USelectModifiersTool::OnEndHover()
{
	// Keep the last box visible; nothing to clean up.
}

FInputRayHit USelectModifiersTool::ShouldRespondToMouseWheel(const FInputDeviceRay& InCurrentPos)
{
	// The shift/ctrl gate is applied by the behavior's ModifierCheckFunc, so always accept here.
	FInputRayHit Result;
	Result.bHit = true;
	return Result;
}

void USelectModifiersTool::OnMouseWheelScrollUp(const FInputDeviceRay& InCurrentPos)
{
	if (bCtrlKeyDown)
	{
		constexpr bool bForward = false;
		StepSelectionTarget(bForward);
		return;
	}

	constexpr bool bGrow = true;
	ApplyUniformResize(bGrow);
}

void USelectModifiersTool::OnMouseWheelScrollDown(const FInputDeviceRay& InCurrentPos)
{
	if (bCtrlKeyDown)
	{
		constexpr bool bForward = true;
		StepSelectionTarget(bForward);
		return;
	}

	constexpr bool bGrow = false;
	ApplyUniformResize(bGrow);
}

void USelectModifiersTool::OnUpdateModifierState(const int InModifierID, const bool bInIsOn)
{
	if (InModifierID == MeshPartitionSelectModifiersToolLocals::CtrlModifierID)
	{
		bCtrlKeyDown = bInIsOn;
	}
}

void USelectModifiersTool::StepSelectionTarget(const bool bInForward)
{
	if (!Properties)
	{
		return;
	}

	const TArray<FModifierSelectionEntry> Entries = Properties->GetSelectionEntries();
	const int32 CurrentIndex = Entries.IndexOfByPredicate([this](const FModifierSelectionEntry& InEntry)
	{
		return RefersToSameSelection(InEntry.Target, Properties->SelectionTarget);
	});

	if (CurrentIndex == INDEX_NONE)
	{
		return;
	}

	// Clamped rather than wrapped: scrolling past either end stays on the first or last row.
	const int32 NextIndex = FMath::Clamp(CurrentIndex + (bInForward ? 1 : -1), 0, Entries.Num() - 1);

	if (NextIndex == CurrentIndex)
	{
		return;
	}

	Properties->SelectionTarget = Entries[NextIndex].Target;

	// The picker caches its rows, so it has to be rebuilt to show the new selection.
	NotifyOfPropertyChangeByTool(Properties);
}

void USelectModifiersTool::ApplyUniformResize(bool bInGrow)
{
	if (!Properties)
	{
		return;
	}

	constexpr double ResizeStep = 1.1;
	constexpr double MinSize = 1.0;
	const double Factor = bInGrow ? ResizeStep : (1.0 / ResizeStep);

	switch (Properties->SelectionShape)
	{
	case EMeshPartitionSelectionShape::Sphere:
		Properties->Radius = FMath::Max(Properties->Radius * Factor, MinSize);
		break;
	case EMeshPartitionSelectionShape::Cylinder:
		Properties->Radius = FMath::Max(Properties->Radius * Factor, MinSize);
		Properties->CylinderHeight = FMath::Max(Properties->CylinderHeight * Factor, MinSize);
		break;
	case EMeshPartitionSelectionShape::Box:
	default:
		Properties->BoxSize.X = FMath::Max(Properties->BoxSize.X * Factor, MinSize);
		Properties->BoxSize.Y = FMath::Max(Properties->BoxSize.Y * Factor, MinSize);
		Properties->BoxSize.Z = FMath::Max(Properties->BoxSize.Z * Factor, MinSize);
		break;
	}

	// Refresh the details panel so the size field reflects the new value live.
	NotifyOfPropertyChangeByTool(Properties);
}

} // namespace UE::MeshPartition

#undef LOCTEXT_NAMESPACE
