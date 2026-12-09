// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionAttributePaintTool.h"

#include "InteractiveToolManager.h" // for NewObject parent
#include "MeshPartitionChannelPreview.h" // IMeshPartitionChannelPreviewProvider
#include "MeshPartitionDefinition.h"
#include "MeshPartitionEditorComponent.h"
#include "MeshPartitionModifierComponent.h"
#include "MeshPartitionMultiModifierToolTarget.h" // UMultiModifierToolTarget::GetEditableModifiers
#include "ModelingToolTargetUtil.h"
#include "Modifiers/MeshPartitionEditableModifierBase.h" // UEditableModifierBase
#include "Modifiers/MeshPartitionProjectSculptLayersModifier.h"
#include "MeshPartitionModifierToolTarget.h"

#define LOCTEXT_NAMESPACE "UAttributePaintTool"

namespace UE::MeshPartition
{
namespace MegaMeshAttributePaintToolLocals
{
	/**
	* Adapter that allows us to only allow painting some weight attributes and not others, used
	*  for layer modifiers, where we want to keep certain inactive layers around but not paintable,
	*  in case we add them through the tool.
	*/
	//~ TODO: This is mostly a direct copy of FDynamicMeshVertexAttributeSource and FDynamicMeshVertexAttributeSource,
	//~  which are currently private in MeshAttributePaintTool.cpp. Consider exposing those as protected in the
	//~  base paint tool and subclassing here (though it would be quite messy to have all those classes in header...)
	class FFilteredDynamicMeshVertexAttributeSource : public IMeshVertexAttributeSource
	{
	public:
		// Copy of FDynamicMeshVertexAttributeSource
		class FAttributeAdapter : public IMeshVertexAttributeAdapter
		{
		public:
			FDynamicMesh3* Mesh;
			Geometry::FDynamicMeshWeightAttribute* WeightAttribute;

			FAttributeAdapter(FDynamicMesh3* InMesh, Geometry::FDynamicMeshWeightAttribute* InWeightAttribute)
				: Mesh(InMesh), WeightAttribute(InWeightAttribute)
			{
			}

			virtual int32 ElementNum() const override
			{
				return Mesh->MaxVertexID();
			}

			virtual float GetValue(int32 Index) const override
			{
				float Wt;
				WeightAttribute->GetValue(Index, &Wt);
				return Wt;
			}

			virtual void SetValue(int32 Index, float Value) override
			{
				WeightAttribute->SetScalarValue(Index, Value);
			}

			virtual Geometry::FInterval1f GetValueRange() override
			{
				return Geometry::FInterval1f(0.0f, 1.0f);
			}
		};

		Geometry::FDynamicMesh3* Mesh = nullptr;
		TSet<FName> AllowedAttributes;

		FFilteredDynamicMeshVertexAttributeSource(Geometry::FDynamicMesh3* MeshIn)
		{
			Mesh = MeshIn;
		}

		virtual int32 GetAttributeElementNum() override
		{
			return Mesh->MaxVertexID();
		}

		virtual TArray<FName> GetAttributeList() override
		{
			TArray<FName> Result;
		
			if (Geometry::FDynamicMeshAttributeSet* Attributes = Mesh->Attributes())
			{
				const int32 NumLayers = Attributes->NumWeightLayers();
				Result.Reserve(NumLayers);
				for (int32 LayerIdx = 0; LayerIdx < NumLayers; ++LayerIdx)
				{
					FName LayerName = Attributes->GetWeightLayer(LayerIdx)->GetName();
					if (AllowedAttributes.Contains(LayerName))
					{
						Result.Add(LayerName);
					}
				}
			}
			return Result;
		}

		virtual TUniquePtr<IMeshVertexAttributeAdapter> GetAttribute(FName AttributeName) override
		{
			if (Geometry::FDynamicMeshAttributeSet* Attributes = Mesh->Attributes())
			{
				const int32 NumLayers = Attributes->NumWeightLayers();
				for (int32 LayerIdx = 0; LayerIdx < NumLayers; ++LayerIdx)
				{
					Geometry::FDynamicMeshWeightAttribute* WeightLayer = Attributes->GetWeightLayer(LayerIdx);
					if (WeightLayer->GetName() == AttributeName)
					{
						return MakeUnique<FAttributeAdapter>(Mesh, WeightLayer);
					}
				}
			}
			return nullptr;
		}
	};//end FFilteredDynamicMeshVertexAttributeSource

	TArray<MeshPartition::UProjectMeshLayersModifier*> GatherLayerModifiers(UToolTarget* InTarget)
	{
		TArray<MeshPartition::UProjectMeshLayersModifier*> LayerModifiers;

		if (const UMultiModifierToolTarget* MultiTarget = Cast<UMultiModifierToolTarget>(InTarget))
		{
			for (const TWeakObjectPtr<MeshPartition::UEditableModifierBase>& ModifierWeak : MultiTarget->GetEditableModifiers())
			{
				if (MeshPartition::UProjectMeshLayersModifier* LayersModifier = Cast<MeshPartition::UProjectMeshLayersModifier>(ModifierWeak.Get()))
				{
					LayerModifiers.Add(LayersModifier);
				}
			}

			return LayerModifiers;
		}

		// Single-modifier target: the modifier is the target's scene component.
		if (MeshPartition::UProjectMeshLayersModifier* LayersModifier = Cast<MeshPartition::UProjectMeshLayersModifier>(ToolTarget::GetTargetSceneComponent(InTarget)))
		{
			LayerModifiers.Add(LayersModifier);
		}

		return LayerModifiers;
	}

	/** Whether the target's commit claims a painted channel per modifier, on the ones whose region carries the paint. */
	bool CommitClaimsPaintedChannels(UToolTarget* InTarget)
	{
		// The single-modifier target ignores channels an earlier modifier already built, so a stroke on one of those
		//  leaves no claim behind unless the tool makes it. The multi target attributes painted data from provenance.
		return Cast<UMultiModifierToolTarget>(InTarget) != nullptr;
	}
}//end namespace MegaMeshAttributePaintToolLocals


void UAttributePaintTool::Setup()
{
	using namespace MegaMeshAttributePaintToolLocals;

	bPreferMeshDescription = false;

	Super::Setup();
	
	// Update default brush size mode to Radius
	BrushProperties->bSpecifyRadius = true;
	BrushProperties->BrushRadius = 500.f;
	BrushProperties->RestoreProperties(this, GetPropertyCacheIdentifier());
	// Recalculate with the updated radius
	RecalculateBrushRadius();
	
	// Update default material mode to ExistingMaterial.
	ViewProperties->MaterialMode = EMeshAttributePaintMaterialMode::ExistingMaterial;
	ViewProperties->RestoreProperties(this, GetPropertyCacheIdentifier());

	// This tool works on dynamic meshes only, currently
	ensure(EditedDynamicMesh);
	bFilteredAttributeSourceInitialized = false;


	// Layer modifiers need special handling, because we need to only allow painting on active layers,
	//  but keep around any that we might have built up in case a user adds that channel. The edit mesh carries
	//  the union of every selected modifier's channels, so all of them are handled.
	TArray<MeshPartition::UProjectMeshLayersModifier*> LayerModifiers = GatherLayerModifiers(Target);
	
	if (!LayerModifiers.IsEmpty())
	{
		if (ensure(EditedDynamicMesh))
		{
			AttributeSource = MakeUnique<FFilteredDynamicMeshVertexAttributeSource>(EditedDynamicMesh.Get());
			FFilteredDynamicMeshVertexAttributeSource* CastAttributeSource = static_cast<FFilteredDynamicMeshVertexAttributeSource*>(AttributeSource.Get());
			bFilteredAttributeSourceInitialized = true;

			for (MeshPartition::UProjectMeshLayersModifier* LayersModifier : LayerModifiers)
			{
				for (const FSculptLayerModifierWeightAttributeEntry& Entry : LayersModifier->GetChannelEntries())
				{
					CastAttributeSource->AllowedAttributes.Add(Entry.ChannelName);
				}
			}
			
			InitializeAttributes();
			PendingNewSelectedIndex = AttribProps->Attributes.Num() > 0 ? 0 : -1;
		}
	}


	AddChannelProperties = NewObject<MeshPartition::UAttributePaintToolAddChannelProperties>();
	AddChannelProperties->Initialize(this);
	AddChannelProperties->RestoreProperties(this, GetPropertyCacheIdentifier());
	AddToolPropertySource(AddChannelProperties);

	// Initialize the weight channel if restored from the property cache.
	// Ensure that this occurs after the above AttributeSource filtering to guarantee
	// that the Channel and SelectedAttribute are in sync.
	if (!AddChannelProperties->WeightChannelName.IsNone())
	{
		constexpr bool bUserRequested = false;
		AddChannel(AddChannelProperties->WeightChannelName.GetName(), bUserRequested);
	}

	WeightChannelNameWatcher.Initialize(
		[this]() { return AddChannelProperties->WeightChannelName.GetName(); },
		[this](FName NewName)
		{
			constexpr bool bUserRequested = true;
			AddChannel(NewName, bUserRequested);
		},
		AddChannelProperties->WeightChannelName.GetName());

	if (IMeshPartitionChannelPreviewProvider* ChannelPreviewProvider = Cast<IMeshPartitionChannelPreviewProvider>(Target))
	{
		ChannelPreviewProvider->UpdateChannelPreviewTexture(*EditedDynamicMesh);
		ChannelPreviewProvider->ConfigurePreviewForRendering(PreviewMesh->GetRootComponent());
	}
}

void UAttributePaintTool::OnTick(float DeltaTime)
{
	WeightChannelNameWatcher.CheckAndUpdate();
	Super::OnTick(DeltaTime);
}

void UAttributePaintTool::OnShutdown(EToolShutdownType ShutdownType)
{
	using namespace MegaMeshAttributePaintToolLocals;

	if (ShutdownType == EToolShutdownType::Accept)
	{
		GetToolManager()->BeginUndoTransaction(LOCTEXT("MeshAttributePaintTool", "Paint Channels"));
		
		// Must run before the base-class commit (Super::OnShutdown -> ApplyEditWithMesh): SetSculptLayerMesh strips
		//  weight layers whose channel isn't a registered entry.
		if (!UserRequestedChannels.IsEmpty())
		{
			const TArray<MeshPartition::UProjectMeshLayersModifier*> LayerModifiers = GatherLayerModifiers(Target);
			const bool bSkipPaintedChannels = CommitClaimsPaintedChannels(Target);

			for (MeshPartition::UProjectMeshLayersModifier* LayersModifier : LayerModifiers)
			{
				TArray<FSculptLayerModifierWeightAttributeEntry> ChannelEntries = LayersModifier->GetChannelEntries();
				bool bAddedEntry = false;

				for (const FName Channel : UserRequestedChannels)
				{
					if (bSkipPaintedChannels && PaintedChannels.Contains(Channel))
					{
						continue;
					}

					const bool bAlreadyRegistered = ChannelEntries.ContainsByPredicate([&Channel](const FSculptLayerModifierWeightAttributeEntry& Entry) { return Entry.ChannelName == Channel; });

					if (bAlreadyRegistered)
					{
						continue;
					}

					FSculptLayerModifierWeightAttributeEntry& NewEntry = ChannelEntries.AddDefaulted_GetRef();
					NewEntry.ChannelName = Channel;
					bAddedEntry = true;
				}

				if (bAddedEntry)
				{
					LayersModifier->Modify();
					LayersModifier->SetChannelEntries(ChannelEntries);
				}
			}
		}
	}

	Super::OnShutdown(ShutdownType);

	if (ShutdownType == EToolShutdownType::Accept)
	{
		GetToolManager()->EndUndoTransaction();
	}

	AddChannelProperties->SaveProperties(this, GetPropertyCacheIdentifier());
	AddChannelProperties = nullptr;
	bFilteredAttributeSourceInitialized = false;
	UserRequestedChannels.Reset();
	PaintedChannels.Reset();
}

void UAttributePaintTool::RecordEditedChannel(const int32 InAttributeIndex)
{
	if (Attributes.IsValidIndex(InAttributeIndex))
	{
		UserRequestedChannels.Add(Attributes[InAttributeIndex].Name);
		PaintedChannels.Add(Attributes[InAttributeIndex].Name);
	}
}

void UAttributePaintTool::ApplyStamp(const FBrushStampData& Stamp)
{
	Super::ApplyStamp(Stamp);

	RecordEditedChannel(CurrentAttributeIndex);

	if (IMeshPartitionChannelPreviewProvider* ChannelPreviewProvider = Cast<IMeshPartitionChannelPreviewProvider>(Target))
	{
		ChannelPreviewProvider->UpdateChannelPreviewTexture(*EditedDynamicMesh);
		ChannelPreviewProvider->ConfigurePreviewForRendering(PreviewMesh->GetRootComponent());
	}
}

void UAttributePaintTool::ExternalUpdateValues(int32 AttribIndex, const TArray<int32>& VertexIndices, const TArray<float>& NewValues)
{
	Super::ExternalUpdateValues(AttribIndex, VertexIndices, NewValues);

	RecordEditedChannel(AttribIndex);

	if (IMeshPartitionChannelPreviewProvider* ChannelPreviewProvider = Cast<IMeshPartitionChannelPreviewProvider>(Target))
	{
		ChannelPreviewProvider->UpdateChannelPreviewTexture(*EditedDynamicMesh);
		ChannelPreviewProvider->ConfigurePreviewForRendering(PreviewMesh->GetRootComponent());
	}
}

FString UAttributePaintTool::GetPropertyCacheIdentifier() const
{
	return TEXT("MeshPartition::UAttributePaintTool");
}

void UAttributePaintTool::AddChannel(FName NewChannel, const bool bInUserRequested)
{
	using namespace MegaMeshAttributePaintToolLocals;
	using namespace Geometry;

	if (NewChannel.IsNone())
	{
		return;
	}

	if (!ensure(EditedDynamicMesh))
	{
		// We could support mesh descriptions, but this tool currently just works on dynamic meshes
		return;
	}

	if (bInUserRequested)
	{
		// Recorded even if the channel already exists below, so OnShutdown still registers it when nothing was painted.
		UserRequestedChannels.Add(NewChannel);
	}

	// See if given channel is already paintable. Note that layer modifiers may hold channels that
	//  are not paintable, so the index here is specifically into the paintable attributes.
	int32 SelectionIndex = AttributeSource->GetAttributeList().IndexOfByKey(NewChannel);
	if (SelectionIndex >= 0)
	{
		// Already present and paintable, so just set the selection
		PendingNewSelectedIndex = SelectionIndex;
		return;
	}

	// If we got here, this channel is not paintable/present.
	EditedDynamicMesh->EnableAttributes();
	FDynamicMeshAttributeSet* AttributeSet = EditedDynamicMesh->Attributes();

	// For layer modifiers, see if it already exists on the mesh.
	bool bNeedToAddChannel = true;
	if (!GatherLayerModifiers(Target).IsEmpty())
	{
		for (int32 LayerIndex = 0; LayerIndex < AttributeSet->NumWeightLayers(); ++LayerIndex)
		{
			FDynamicMeshWeightAttribute* WeightLayer = AttributeSet->GetWeightLayer(LayerIndex);
			if (!ensure(WeightLayer))
			{
				continue;
			}
			if (WeightLayer->GetName() == NewChannel)
			{
				bNeedToAddChannel = false;
				break;
			}
		}

		// Regardless of whether it was already there or is about to be added, mark the channel paintable
		if (ensure(bFilteredAttributeSourceInitialized))
		{
			FFilteredDynamicMeshVertexAttributeSource* CastAttributeSource = static_cast<FFilteredDynamicMeshVertexAttributeSource*>(AttributeSource.Get());
			CastAttributeSource->AllowedAttributes.Add(NewChannel);
		}
	}

	// Add the channel if needed
	if (bNeedToAddChannel)
	{
		int32 WeightLayerIndex = AttributeSet->NumWeightLayers();
		AttributeSet->SetNumWeightLayers(WeightLayerIndex + 1);
		FDynamicMeshWeightAttribute* WeightLayer = AttributeSet->GetWeightLayer(WeightLayerIndex);
		if (ensure(WeightLayer))
		{
			WeightLayer->SetName(NewChannel);
		}
	}
	
	InitializeAttributes();
	PendingNewSelectedIndex = AttributeSource->GetAttributeList().IndexOfByKey(NewChannel);
	SelectedAttributeWatcher.SilentUpdate();
}

TArray<FName> UAttributePaintTool::GetChannelOptions()
{
	// Note: currently this relies on the fact that multi section tool targets still give one of their
	//  sections back from GetTargetSceneComponent. We could instead have an interface for this that all
	//  the megamesh tool targets implement, and perhaps we someday will.
	USceneComponent* Component = ToolTarget::GetTargetSceneComponent(Target);
	MeshPartition::UModifierComponent* Modifier = Cast<MeshPartition::UModifierComponent>(Component);
	if (!Modifier && Component)
	{
		// Single section targets have the base section as the owner of the component
		Modifier = Cast<MeshPartition::UModifierComponent>(Component->GetAttachParent());
	}
	if (Modifier)
	{
		return Modifier->GetMegaMeshDefinitionChannels();
	}
	// The full mesh partition target case; get the definition directly from the component
	if (MeshPartition::UMeshPartitionEditorComponent* EditorComponent = Cast<MeshPartition::UMeshPartitionEditorComponent>(Component))
	{
		if (MeshPartition::UMeshPartitionDefinition* Definition = EditorComponent->GetMegaMeshDefinition())
		{
			return Definition->GetChannelMap().GetChannels();
		}
	}
	return {};
}

void UAttributePaintTool::InitializeAttributes()
{
	Super::InitializeAttributes();
	
	// The base class issues a user warning if no attributes are present. For MeshPartition channels
	// this warning is not applicable, so clear those warnings explicitly after each call to InitializeAttributes().
	GetToolManager()->DisplayMessage(FText(), EToolMessageLevel::UserWarning);
}

UMeshSurfacePointTool* UAttributePaintToolBuilder::CreateNewTool(const FToolBuilderState& SceneState) const
{
	MeshPartition::UAttributePaintTool* Tool = NewObject<MeshPartition::UAttributePaintTool>(SceneState.ToolManager);
	Tool->SetWorld(SceneState.World);
	return Tool;
}

void UAttributePaintToolAddChannelProperties::Initialize(MeshPartition::UAttributePaintTool* ParentToolIn)
{
	ParentTool = ParentToolIn;
}

TArray<FName> UAttributePaintToolAddChannelProperties::GetChannelOptions() const
{
	if (!ParentTool.IsValid())
	{
		return TArray<FName>();
	}
	return ParentTool->GetChannelOptions();
}
} // namespace UE::MeshPartition
#undef LOCTEXT_NAMESPACE
