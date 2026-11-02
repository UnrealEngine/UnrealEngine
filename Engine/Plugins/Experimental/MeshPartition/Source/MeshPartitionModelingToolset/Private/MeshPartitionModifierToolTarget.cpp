// Copyright Epic Games, Inc. All Rights Reserved.


#include "MeshPartitionModifierToolTarget.h"

#include "Algo/Count.h"
#include "Async/ParallelFor.h"
#include "DynamicMesh/DynamicVertexAttribute.h"
#include "DynamicMeshEditor.h"
#include "MeshPartitionModelingToolsetModule.h" // LogMegaMeshModelingToolset
#include "MeshPartitionChannelCollection.h"
#include "MeshPartitionComponent.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionEditorComponent.h"
#include "MeshPartitionEditorModule.h"
#include "MeshPartitionMeshBuilder.h"
#include "MeshPartitionModelingSettings.h"
#include "MeshPartitionModifierComponent.h"
#include "MeshPartitionPreviewSection.h"
#include "MeshPartitionToolTargetUtils.h"
#include "Modifiers/MeshPartitionEditableModifierBase.h"
#include "Modifiers/MeshPartitionMeshProvider.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/MeshTransforms.h"
#include "MeshPartitionMeshData.h"
#include "Engine/World.h"
#include "MeshPartitionToolPreviewActor.h"
#include "ScopedTransaction.h"

using namespace UE::Geometry;

namespace UE::MeshPartition
{
namespace MeshPartitionModifierToolTargetLocals
{
	// Vertex attribute holding (the value to store if unedited, the unclamped built value)
	using FComposedChannelAttribute = TDynamicMeshVertexAttribute<float, 2>;

	FName GetComposedChannelAttributeName(FName InChannelName)
	{
		return FName(*FString::Printf(TEXT("MeshPartitionComposedChannel.%s"), *InChannelName.ToString()));
	}

	float GetShownChannelValue(const FEditWeightChannelInfo& InChannelInfo, float InComposedValue)
	{
		return InChannelInfo.bClampRange ? FMath::Clamp(InComposedValue, 0.f, 1.f) : InComposedValue;
	}
}

void UModifierToolTarget::Initialize(MeshPartition::UModifierComponent* ModifierComponent)
{
	TargetModifier = ModifierComponent;
	InitializeComponent(ModifierComponent);
	PreviewSections.Empty();
	if (UMeshPartitionEditorComponent* EditorComponent = ModifierComponent->GetMeshPartitionEditorComponent())
	{
		TArray<MeshPartition::UModifierComponent*> ModifiersToProcess = GetModifiersToProcess();
		for (MeshPartition::UModifierComponent* Modifier : ModifiersToProcess)
		{
			if (Modifier->IsBase())
			{
				if (MeshPartition::APreviewSection* PreviewSection = Modifier->GetPreviewSection())
				{
					PreviewSections.Add(PreviewSection);
				}
			}
		}
	}
}

FDynamicMesh3 MeshPartition::UModifierToolTarget::GetDynamicMesh()
{
	FDynamicMesh3 Mesh;
	if (TargetModifier)
	{
		Mesh.EnableAttributes();
		BuildModifiedMeshUpToTarget(Mesh, true);
	}
	return Mesh;
}

int32 UModifierToolTarget::GetNumMaterials() const
{
	return ChannelPreview.GetMaterialInstance() ? 1 : 0;
}

UMaterialInterface* UModifierToolTarget::GetMaterial(int32 InMaterialIndex) const
{
	return ChannelPreview.GetMaterialInstance();
}

void UModifierToolTarget::GetMaterialSet(FComponentMaterialSet& OutMaterialSet, bool bInPreferAssetMaterials) const
{
	if (UMaterialInstanceDynamic* MID = ChannelPreview.GetMaterialInstance())
	{
		OutMaterialSet.Materials.Add(MID);
	}
}

bool UModifierToolTarget::CommitMaterialSetUpdate(const FComponentMaterialSet& InMaterialSet, bool bInApplyToAsset)
{
	return true;
}

UBodySetup* UModifierToolTarget::GetBodySetup() const
{
	return nullptr;
}

IInterface_CollisionDataProvider* UModifierToolTarget::GetComplexCollisionProvider() const
{
	return nullptr;
}

void UModifierToolTarget::HandlePreviewSectionReassigned(MeshPartition::UMeshProviderModifier* InModifier, MeshPartition::APreviewSection* InPreviewSection) const
{
	// When a preview section is reassigned, it by definition means that a prior preview section was destroyed.
	// Find that (and any other) destroyed preview section and remove it and its preview:
	for (auto It = PreviewSections.CreateIterator(); It; ++It)
	{
		TWeakObjectPtr<MeshPartition::APreviewSection> RegisteredPreview = *It;
		if (!RegisteredPreview.IsValid())
		{
			if (TWeakObjectPtr<AActor>* WeakPreviewActor = PreviewActors.Find(RegisteredPreview))
			{
				if (AActor* PreviewActor = WeakPreviewActor->Get())
				{
					if (UWorld* World = PreviewActor->GetWorld())
					{
						World->DestroyActor(PreviewActor, false);
					}
				}
			}
			It.RemoveCurrent();
		}
	}

	if (InPreviewSection && InPreviewSection->GetRootComponent())
	{
		constexpr bool bHidden = false;
		InPreviewSection->GetRootComponent()->SetVisibility(bHidden, /*bPropagateToChildren*/ true);

		// If the new preview section was not already registered to the list of previews, add it now
		PreviewSections.AddUnique(InPreviewSection);

		MeshPartition::UMeshPartitionEditorComponent* const EditorComponent = InPreviewSection->GetMegaMeshEditorComponent();
		if (!EditorComponent)
		{
			return;
		}

		if (!UMeshPartitionModelingSettings::Get()->GetShowEditingRegionOnly() && !PreviewActors.Contains(InPreviewSection))
		{
			if (const MeshPartition::FModifierGroup* Group = EditorComponent->FindGroupInRegistry(InPreviewSection->GetGroupRegistryKey()))
			{
				TArray<MeshPartition::UModifierComponent*> Modifiers;
				Algo::Transform(Group->AllResolvedModifierPtrs(), Modifiers, [](const TWeakObjectPtr<UModifierComponent>& Modifier) { return Modifier.Get(); });

				MeshPartition::FBuilderSettings BuilderSettings;
				BuilderSettings.bCacheResult = true;

				const UMeshPartitionDefinition* Definition = EditorComponent->GetMegaMeshDefinition() ? EditorComponent->GetMegaMeshDefinition() : UMeshPartitionDefinition::GetDefaultMegaMeshDefinition();

				BuilderSettings.ModifiersToProcess = MoveTemp(Modifiers);
				BuilderSettings.Transform = EditorComponent->GetOwner()->GetTransform();
				BuilderSettings.ModifierFilter = UE::MeshPartition::FilterHelpers::FilterModifiersByLastModifierToBuild(UE::MeshPartition::FModifierDesc(*TargetModifier), true);
				// Cut the edit region out so the tool's live preview fills the hole.
				BuilderSettings.FilterBounds = GetBounds();
				BuilderSettings.FilterBoundsMode = MeshPartition::EFilterBoundsMode::Exclusive;
				// Note: Large max section complexity to get a single contiguous/combined mesh
				BuilderSettings.MaxSectionComplexity = FMathd::MaxReal;
				BuilderSettings.TypePriorities = Definition->GetModifierTypePriorities();
				BuilderSettings.TexcoordGenerationOptions = FChannelCollectionUVLayoutOptions::GetFromDefinition(Definition);
				BuilderSettings.bRecomputeNormals = true;

				FBuilderSettings::FChannelRenderSettings ChannelRenderSettings;
				ChannelRenderSettings.ChannelMap = Definition->GetChannelMap();
				ChannelRenderSettings.TexelSize = Definition->GetChannelTexelSize();
				BuilderSettings.ChannelRenderSettings = ChannelRenderSettings;

				TArray<MeshPartition::FBuildTaskHandle> BuildTaskHandles = UE::MeshPartition::Build::LaunchBuilds(BuilderSettings);

				check(BuildTaskHandles.Num() == 1);

				MeshPartition::FBuildTaskHandle& TaskHandle = BuildTaskHandles[0];

				TSharedPtr<const FMeshData> BuiltMesh = TaskHandle.GetTask()->GetMesh();

				MeshPartition::AToolPreviewMesh* PreviewMesh = EditorComponent->SpawnTransientActor<MeshPartition::AToolPreviewMesh>(EditorComponent->GetOwner()->GetTransform());
				PreviewMesh->SetMesh(BuiltMesh.ToSharedRef());
				PreviewMesh->SetMaterial(Definition->GetMaterial());
				TSharedPtr<const MeshPartition::FSectionChannels> SectionChannels = TaskHandle.GetTask()->GetSectionChannels();

				if (ensure(SectionChannels.IsValid()))
				{
					PreviewMesh->SetChannelData(*SectionChannels);
				}

				PreviewActors.Add(InPreviewSection, PreviewMesh);
			}
		}
	}
}

void UModifierToolTarget::HandleShowEditingRegionOnlyChanged(bool bShowEditingRegionOnly) const
{
	if (bShowEditingRegionOnly)
	{
		// No surrounding-context previews while showing only the editing region.
		DestroyPreviewActors(PreviewActors);

		if (TargetModifier)
		{
			if (UMeshPartitionEditorComponent* const EditorComponent = TargetModifier->GetMeshPartitionEditorComponent())
			{
				SavedPreviewSectionsVisibility.SaveAndHide(*EditorComponent);
			}
		}
	}
	else
	{
		SavedPreviewSectionsVisibility.Restore();

		// Spawn the surrounding-context previews that were skipped while the setting was on.
		for (TWeakObjectPtr<MeshPartition::UMeshProviderModifier> HiddenBaseSection : HiddenBaseSections)
		{
			if (MeshPartition::UMeshProviderModifier* BaseSection = HiddenBaseSection.Get())
			{
				HandlePreviewSectionReassigned(BaseSection, BaseSection->GetPreviewSection());
			}
		}
	}
}

void UModifierToolTarget::BeginDestroy()
{
	// In case the tool never ended the edit session: undo the gray-out here rather than from the destructor during the
	// purge, since it touches other objects.
	EditRegionHighlight.End();

	Super::BeginDestroy();
}

void UModifierToolTarget::SetOwnerVisibility(bool bInVisible) const
{
	// TODO: This will need adjustment to handle "interactive section" visibility once we start using that again.

	if (!bInVisible)
	{
		// Gather all the base sections associated with our preview sections, and hide their preview sections in
		//  a way that is robust to preview section reassignment.
		for (TWeakObjectPtr<MeshPartition::APreviewSection> PreviewSection : PreviewSections)
		{
			for (TWeakObjectPtr<MeshPartition::UModifierComponent> UncastBase : PreviewSection->GetBaseModifiers())
			{
				if (MeshPartition::UMeshProviderModifier* BaseSection = Cast<MeshPartition::UMeshProviderModifier>(UncastBase.Get()))
				{
					HiddenBaseSections.Add(BaseSection);
					HandlePreviewSectionReassigned(BaseSection, BaseSection->GetPreviewSection());
					BaseSection->OnPreviewSectionReassignment().AddUObject(this, &UModifierToolTarget::HandlePreviewSectionReassigned);
				}
			}
		}

		UMeshPartitionModelingSettings* const Settings = UMeshPartitionModelingSettings::Get();

		if (Settings->GetShowEditingRegionOnly() && TargetModifier)
		{
			if (UMeshPartitionEditorComponent* const EditorComponent = TargetModifier->GetMeshPartitionEditorComponent())
			{
				SavedPreviewSectionsVisibility.SaveAndHide(*EditorComponent);
			}
		}

		if (!SettingsChangedHandle.IsValid())
		{
			SettingsChangedHandle = Settings->OnShowEditingRegionOnlyChanged().AddUObject(this, &UModifierToolTarget::HandleShowEditingRegionOnlyChanged);
		}

		EditRegionHighlight.Begin(*this);
	}
	else // if we're unhiding
	{
		UnbindShowEditingRegionOnlyChanged(SettingsChangedHandle);
		EditRegionHighlight.End();
		RestoreHiddenBaseSections(HiddenBaseSections, *this);
		DestroyPreviewActors(PreviewActors);
		SavedPreviewSectionsVisibility.Restore();
	}
}

void UModifierToolTarget::ConfigurePreviewForRendering(UPrimitiveComponent* PrimitiveComponent) const
{
	ChannelPreview.ConfigurePreviewForRendering(PrimitiveComponent);
	EditRegionHighlight.SetPreviewComponent(PrimitiveComponent);
}

void UModifierToolTarget::UpdateRenderTextureForPreview(const FDynamicMesh3& InPreviewMesh)
{
	if (UMeshPartitionEditorComponent* EditorComponent = TargetModifier ? TargetModifier->GetMeshPartitionEditorComponent() : nullptr)
	{
		ChannelPreview.UpdateRenderTexture(InPreviewMesh, EditorComponent, GetWorldTransform(), this);
	}
}

void UModifierToolTarget::UpdateChannelPreviewTexture(const FDynamicMesh3& InPreviewMesh)
{
	UpdateRenderTextureForPreview(InPreviewMesh);
}

bool UModifierToolTarget::IsValid() const
{
	return TargetModifier && TargetModifier->GetMeshPartitionEditorComponent();
}


void UModifierToolTarget::BuildModifiedMeshUpToTarget(FDynamicMesh3& OutResultMesh, bool bIncludeTargetModifier)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::UModifierToolTarget::AppendMeshUnderModifier);

	check(TargetModifier);

	if (UMeshPartitionEditorComponent* EditorComponent = Cast<UMeshPartitionEditorComponent>(TargetModifier->GetMeshPartitionEditorComponent()))
	{
		FTransformSRT3d EditorMeshTransform = (FTransformSRT3d)EditorComponent->GetOwner()->GetTransform();
		FTransformSRT3d ModifierTransform = (FTransformSRT3d)GetWorldTransform();

		TArray<Geometry::FOrientedBox3d> ModifierBounds = GetBounds();
		TArray<MeshPartition::UModifierComponent*> ModifiersToProcess = GetModifiersToProcess();

		MeshPartition::FBuilderSettings BuilderSettings;
		BuilderSettings.bCacheResult = true;
		
		const UMeshPartitionDefinition* Definition = EditorComponent->GetMegaMeshDefinition() ? EditorComponent->GetMegaMeshDefinition() : UMeshPartitionDefinition::GetDefaultMegaMeshDefinition();

		BuilderSettings.ModifiersToProcess = MoveTemp(ModifiersToProcess);
		BuilderSettings.Transform = EditorComponent->GetOwner()->GetTransform();
		BuilderSettings.ModifierFilter = UE::MeshPartition::FilterHelpers::FilterModifiersByLastModifierToBuild(UE::MeshPartition::FModifierDesc(*TargetModifier), bIncludeTargetModifier);
		BuilderSettings.FilterBounds = ModifierBounds;
		// Note: Large max section complexity to get a single contiguous/combined mesh
		BuilderSettings.MaxSectionComplexity = FMathd::MaxReal;
		BuilderSettings.TypePriorities = Definition->GetModifierTypePriorities();
		BuilderSettings.TexcoordGenerationOptions = FChannelCollectionUVLayoutOptions::GetFromDefinition(Definition);

		TArray<MeshPartition::FBuildTaskHandle> BuildTaskHandles = UE::MeshPartition::Build::LaunchBuilds(BuilderSettings);

		// We set the max section complexity to MaxReal so we should never have more than 1 section. This is important to ensure
		// a single global set of textures.
		if (!ensure(BuildTaskHandles.Num() == 1))
		{
			return;
		}

		MeshPartition::FBuildTaskHandle& TaskHandle = BuildTaskHandles[0];

		TSharedPtr<const FMeshData> BuiltMesh = TaskHandle.GetTask()->GetMesh();

		BuiltMesh->ConvertToDynamicMesh(OutResultMesh);
		WeldBuiltMeshSeams(OutResultMesh);

		MeshTransforms::ApplyTransform(OutResultMesh,
			[&EditorMeshTransform, &ModifierTransform](const FVector3d& Pos) -> FVector3d
			{
				return ModifierTransform.InverseTransformPosition(EditorMeshTransform.TransformPosition(Pos));
			},
			[&EditorMeshTransform, &ModifierTransform](const FVector3f Normal) -> FVector3f
			{
				return (FVector3f)ModifierTransform.InverseTransformNormal(EditorMeshTransform.TransformNormal((FVector3d)Normal));
			}
		);
	}
}

TArray<Geometry::FOrientedBox3d> UModifierToolTarget::GetBounds() const
{
	TArray<FBox> ModifierBounds = TargetModifier->ComputeBounds();
	TArray<Geometry::FOrientedBox3d> Bounds;
	Algo::Transform(ModifierBounds, Bounds, [Transform = TargetModifier->GetComponentToWorld()](const FBox& LocalBox)
		{
			Geometry::FOrientedBox3d OrientedBox(LocalBox); // Boxes returned by ComputeBounds are in world space already and orienting them would cause them to be larger than they should be.
			return OrientedBox;
		});
	return Bounds;
}

TArray<MeshPartition::UModifierComponent*> UModifierToolTarget::GetModifiersToProcess() const
{
	TArray<MeshPartition::UModifierComponent*> ModifiersToProcess;
	check(TargetModifier);
	if (UMeshPartitionEditorComponent* EditorComponent = TargetModifier->GetMeshPartitionEditorComponent())
	{
		EditorComponent->GetModifiersAffectingModifiers(ModifiersToProcess, { TargetModifier });
	}
	return ModifiersToProcess;
}

// -------------------------------------------------------------------------------------------------------------------------

FDynamicMesh3 UEditableModifierToolTarget::GetDynamicMesh()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UEditableModifierToolTarget::GetDynamicMesh);

	FDynamicMesh3 Mesh;
	if (TargetModifier)
	{
		Mesh.EnableAttributes();
		BuildModifiedMeshUpToTarget(Mesh, false);

		RecordChannelsFromEarlierModifiers(Mesh);

		ComposedChannels.Reset();

		if (MeshPartition::UEditableModifierBase* EditableModifier = Cast<MeshPartition::UEditableModifierBase>(TargetModifier))
		{
			AttachBuiltChannelValues(*EditableModifier, Mesh);

			TArray<float> VertexProjectionScales;
			EditableModifier->PrepareForEdit(Mesh, VertexProjectionScales);

			ComposeEditChannels(VertexProjectionScales, Mesh);
		}

		ChannelPreview.InvalidateCachedTopology();
		UpdateRenderTextureForPreview(Mesh);
	}
	return Mesh;
}

void UEditableModifierToolTarget::RecordChannelsFromEarlierModifiers(const FDynamicMesh3& InBuiltMesh)
{
	ChannelsFromEarlierModifiers.Reset();

	const FDynamicMeshAttributeSet* Attributes = InBuiltMesh.Attributes();

	if (!Attributes)
	{
		return;
	}

	for (int32 WeightLayerIndex = 0; WeightLayerIndex < Attributes->NumWeightLayers(); ++WeightLayerIndex)
	{
		if (const FDynamicMeshWeightAttribute* WeightLayer = Attributes->GetWeightLayer(WeightLayerIndex))
		{
			ChannelsFromEarlierModifiers.Add(WeightLayer->GetName());
		}
	}
}

void UEditableModifierToolTarget::AttachBuiltChannelValues(const MeshPartition::UEditableModifierBase& InModifier, FDynamicMesh3& InOutEditMesh)
{
	using namespace MeshPartitionModifierToolTargetLocals;

	if (!InOutEditMesh.HasAttributes())
	{
		return;
	}

	TArray<MeshPartition::FEditWeightChannelInfo> Channels;
	InModifier.GetEditWeightChannels(Channels);

	for (const MeshPartition::FEditWeightChannelInfo& ChannelInfo : Channels)
	{
		// Skip channels the modifier has more than one entry for. The builder applies all of them, and composing handles only one.
		const bool bListedTwice = Algo::CountIf(Channels, [&ChannelInfo](const MeshPartition::FEditWeightChannelInfo& InOtherInfo)
		{
			return InOtherInfo.ChannelName == ChannelInfo.ChannelName;
		}) > 1;

		if (!IsChannelComposable(ChannelInfo) || bListedTwice)
		{
			continue;
		}

		const FDynamicMeshWeightAttribute* BuiltWeight = FindWeightLayerByName(*InOutEditMesh.Attributes(), ChannelInfo.ChannelName);
		FComposedChannelAttribute* ComposedAttribute = new FComposedChannelAttribute(&InOutEditMesh);

		InOutEditMesh.Attributes()->AttachAttribute(GetComposedChannelAttributeName(ChannelInfo.ChannelName), ComposedAttribute);
		ComposedChannels.Add(ChannelInfo);

		if (BuiltWeight == nullptr)
		{
			continue;
		}

		ParallelFor(InOutEditMesh.MaxVertexID(), [&InOutEditMesh, BuiltWeight, ComposedAttribute](int32 VertexID)
		{
			if (!InOutEditMesh.IsVertex(VertexID))
			{
				return;
			}

			float ComposedAttributeValue[2] = { 0.f, 0.f };

			BuiltWeight->GetValue(VertexID, &ComposedAttributeValue[1]);
			ComposedAttribute->SetValue(VertexID, ComposedAttributeValue);
		});
	}
}

void UEditableModifierToolTarget::ComposeEditChannels(TConstArrayView<float> InVertexProjectionScales, FDynamicMesh3& InOutEditMesh)
{
	using namespace MeshPartitionModifierToolTargetLocals;

	if (!InOutEditMesh.HasAttributes())
	{
		return;
	}

	FDynamicMeshAttributeSet* Attributes = InOutEditMesh.Attributes();

	for (int32 ChannelIndex = 0; ChannelIndex < ComposedChannels.Num(); ++ChannelIndex)
	{
		const MeshPartition::FEditWeightChannelInfo& ChannelInfo = ComposedChannels[ChannelIndex];
		const FName AttributeName = GetComposedChannelAttributeName(ChannelInfo.ChannelName);
		FComposedChannelAttribute* ComposedAttribute = static_cast<FComposedChannelAttribute*>(Attributes->GetAttachedAttribute(AttributeName));
		FDynamicMeshWeightAttribute* EditWeight = FindWeightLayerByName(*Attributes, ChannelInfo.ChannelName);

		if ((EditWeight == nullptr) || (ComposedAttribute == nullptr))
		{
			Attributes->RemoveAttribute(AttributeName);
			ComposedChannels.RemoveAt(ChannelIndex);
			--ChannelIndex;
			continue;
		}

		const bool bSetMethod = (ChannelInfo.Method == MeshPartition::EEditWeightChannelMethod::Set);

		ParallelFor(InOutEditMesh.MaxVertexID(), [&InOutEditMesh, &ChannelInfo, InVertexProjectionScales, EditWeight, bSetMethod, ComposedAttribute](int32 VertexID)
		{
			if (!InOutEditMesh.IsVertex(VertexID))
			{
				return;
			}

			float ComposedAttributeValue[2];

			ComposedAttribute->GetValue(VertexID, ComposedAttributeValue);

			// The builder skips a channel without stored values, the same as a projection miss.
			const float ProjectionScale = !ChannelInfo.bHasStoredValues ? 0.f
										  : InVertexProjectionScales.IsValidIndex(VertexID) ? InVertexProjectionScales[VertexID] : 1.f;
			const float BuiltValue = ComposedAttributeValue[1];
			float StoredValue = 0.f;
			float ComposedValue = BuiltValue;

			EditWeight->GetValue(VertexID, &StoredValue);

			if (ProjectionScale > 0.f)
			{
				// PrepareForEdit wrote the stored value times the projection scale.
				ComposedValue = ComposeChannelValue(ChannelInfo, BuiltValue, StoredValue / ProjectionScale, ProjectionScale);
			}

			// The committed mesh's vertices project onto themselves with a projection scale of 1. Rebase values of Set channels
			//  where the scale is below 1, so they still build the composed value. Values of Add channels already do.
			if (bSetMethod && (ProjectionScale < 1.f))
			{
				StoredValue = BuiltValue + (ComposedValue - BuiltValue) / ChannelInfo.BlendWeight;
			}

			ComposedAttributeValue[0] = StoredValue;
			ComposedAttributeValue[1] = ComposedValue;
			ComposedAttribute->SetValue(VertexID, ComposedAttributeValue);
			EditWeight->SetScalarValue(VertexID, GetShownChannelValue(ChannelInfo, ComposedValue));
		});
	}
}

void UEditableModifierToolTarget::RestoreStoredChannelValues(FDynamicMesh3& InOutCommitMesh) const
{
	using namespace MeshPartitionModifierToolTargetLocals;

	if (!InOutCommitMesh.HasAttributes())
	{
		return;
	}

	FDynamicMeshAttributeSet* Attributes = InOutCommitMesh.Attributes();

	for (const MeshPartition::FEditWeightChannelInfo& ChannelInfo : ComposedChannels)
	{
		const FName AttributeName = GetComposedChannelAttributeName(ChannelInfo.ChannelName);
		const FComposedChannelAttribute* ComposedAttribute = static_cast<const FComposedChannelAttribute*>(Attributes->GetAttachedAttribute(AttributeName));
		FDynamicMeshWeightAttribute* CommitWeight = FindWeightLayerByName(*Attributes, ChannelInfo.ChannelName);

		if (CommitWeight && !ComposedAttribute)
		{
			UE_LOGF(LogMegaMeshModelingToolset, Warning,
					"Weight channel '%ls' lost its composed values during the edit, so it is stored as shown.",
					*ChannelInfo.ChannelName.ToString());
		}

		if (CommitWeight && ComposedAttribute)
		{
			ParallelFor(InOutCommitMesh.MaxVertexID(), [&InOutCommitMesh, &ChannelInfo, CommitWeight, ComposedAttribute](int32 VertexID)
			{
				if (!InOutCommitMesh.IsVertex(VertexID))
				{
					return;
				}

				float ComposedAttributeValue[2];
				float CommittedValue = 0.f;

				ComposedAttribute->GetValue(VertexID, ComposedAttributeValue);
				CommitWeight->GetValue(VertexID, &CommittedValue);

				float StoredValue = ComposedAttributeValue[0];
				const float ComposedValue = ComposedAttributeValue[1];
				const float ShownValue = GetShownChannelValue(ChannelInfo, ComposedValue);

				// Skip values the tool didn't change, including ones the paint tool only clamped to [0, 1].
				// The paint tool clamps every vertex under the brush, even at zero falloff. Painting exactly 0 or 1 over an out-of-range
				//  value looks the same and is also skipped. That loss is accepted, so strokes don't flatten out-of-range values they pass over.
				if ((CommittedValue != ShownValue) && (CommittedValue != FMath::Clamp(ShownValue, 0.f, 1.f)))
				{
					// Measure edits from the unclamped value.
					StoredValue += (CommittedValue - ComposedValue) / ChannelInfo.BlendWeight;
				}

				CommitWeight->SetScalarValue(VertexID, StoredValue);
			});
		}

		Attributes->RemoveAttribute(AttributeName);
	}
}

void UEditableModifierToolTarget::CommitDynamicMesh(const FDynamicMesh3& CommitMesh, const FDynamicMeshCommitInfo& InCommitInfo)
{
	if (MeshPartition::UEditableModifierBase* EditableModifier = Cast<MeshPartition::UEditableModifierBase>(TargetModifier))
	{
		// Registration and commit are one edit. ApplyEditWithMesh opens its own (nested) transaction, but the
		//  Modify() below happens before that, and a Modify() with no transaction open is a silent no-op.
		FScopedTransaction Transaction(NSLOCTEXT("MeshPartition", "ModifierToolTarget_CommitEditableModifier", "Edit Mesh Partition Modifier"));

		auto ApplyEdit = [this, EditableModifier](const FDynamicMesh3& InMesh)
		{
			// Register the channels the mesh has data in. ApplyEditWithMesh drops unregistered channels.
			EditableModifier->RegisterChannelsPresentInMesh(InMesh, ChannelsFromEarlierModifiers);

			EditableModifier->ApplyEditWithMesh(InMesh);
		};

		if (ComposedChannels.IsEmpty())
		{
			ApplyEdit(CommitMesh);
		}
		else
		{
			FDynamicMesh3 StoredMesh(CommitMesh);
			RestoreStoredChannelValues(StoredMesh);
			ApplyEdit(StoredMesh);
		}
	}
}

TArray<Geometry::FOrientedBox3d> UEditableModifierToolTarget::GetBounds() const
{
	if (MeshPartition::UEditableModifierBase* EditableModifier = Cast<MeshPartition::UEditableModifierBase>(TargetModifier))
	{
		return EditableModifier->GetBoundsForEdit();
	}
	return Super::GetBounds();
}

TArray<MeshPartition::UModifierComponent*> UEditableModifierToolTarget::GetModifiersToProcess() const
{
	TArray<MeshPartition::UModifierComponent*> ModifiersToProcess;
	if (UMeshPartitionEditorComponent* EditorComponent = TargetModifier->GetMeshPartitionEditorComponent())
	{
		// Note we expect this cast to succeed because the UEditableModifierToolTargetFactory::CanBuildTarget requires it
		MeshPartition::UEditableModifierBase* EditableModifier = Cast<MeshPartition::UEditableModifierBase>(TargetModifier);
		if (ensure(EditableModifier))
		{
			TArray<FBox> AxisAlignedBoxes;
			Algo::Transform(EditableModifier->GetBoundsForEdit(), AxisAlignedBoxes, [](const Geometry::FOrientedBox3d& OrientedBox)
				{
					return FBox(OrientedBox);
				});
			EditorComponent->GetModifiersAffectingBounds(ModifiersToProcess, AxisAlignedBoxes);
		}
	}
	return ModifiersToProcess;
}

// -------------------------------------------------------------------------------------------------------------------------

bool UModifierToolTargetFactory::CanBuildTarget(UObject* InSourceObject, const FToolTargetTypeRequirements& InRequirements) const
{
	const MeshPartition::UModifierComponent* Component = Cast<MeshPartition::UModifierComponent>(InSourceObject);
	return Component
		&& IsValidChecked(Component)
		&& !Component->IsUnreachable()
		&& Component->IsValidLowLevel()
		&& InRequirements.AreSatisfiedBy(MeshPartition::UModifierToolTarget::StaticClass());
}

UToolTarget* UModifierToolTargetFactory::BuildTarget(UObject* InSourceObject, const FToolTargetTypeRequirements& InRequirements)
{
	MeshPartition::UModifierToolTarget* Target = NewObject<MeshPartition::UModifierToolTarget>();
	Target->Initialize(Cast<MeshPartition::UModifierComponent>(InSourceObject));
	checkSlow(Target->IsValid() && InRequirements.AreSatisfiedBy(Target));

	return Target;
}

// -------------------------------------------------------------------------------------------------------------------------

bool UEditableModifierToolTargetFactory::CanBuildTarget(UObject* InSourceObject, const FToolTargetTypeRequirements& InRequirements) const
{
	const MeshPartition::UEditableModifierBase* Component = Cast<MeshPartition::UEditableModifierBase>(InSourceObject);
	return Component
		&& IsValidChecked(Component)
		&& !Component->IsUnreachable()
		&& Component->IsValidLowLevel()
		&& Component->SupportsToolEditing()
		&& InRequirements.AreSatisfiedBy(MeshPartition::UEditableModifierToolTarget::StaticClass());
}

UToolTarget* UEditableModifierToolTargetFactory::BuildTarget(UObject* InSourceObject, const FToolTargetTypeRequirements& InRequirements)
{
	MeshPartition::UEditableModifierToolTarget* Target = NewObject<MeshPartition::UEditableModifierToolTarget>();
	Target->Initialize(Cast<MeshPartition::UModifierComponent>(InSourceObject));
	checkSlow(Target->IsValid() && InRequirements.AreSatisfiedBy(Target));

	return Target;
}
} // namespace UE::MeshPartition
