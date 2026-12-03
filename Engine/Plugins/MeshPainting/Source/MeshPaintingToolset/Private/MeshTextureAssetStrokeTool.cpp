// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshTextureAssetStrokeTool.h"

#include "AssetRegistry/AssetData.h"
#include "Components/MeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "ScopedTransaction.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "IMeshPaintComponentAdapter.h"
#include "InteractiveToolManager.h"
#include "Math/UnrealMathUtility.h"
#include "MeshPaintCore.h"
#include "MeshPaintHelpers.h"
#include "MeshPaintSession.h"
#include "MeshPaintTargetBackend.h"
#include "MeshPaintTextureAssets.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshTextureAssetStrokeTool)

#define LOCTEXT_NAMESPACE "MeshTextureAssetStrokeTool"

namespace MeshTextureAssetStrokeToolPrivate
{
	/** What the recent textures remember a texture for: the asset a component shows, shared by every component of it. */
	static UObject* GetRecentTextureKey(UMeshPaintingSubsystem const* InPaintingSubsystem, UMeshComponent const* InComponent)
	{
		const TSharedPtr<IMeshPaintComponentAdapter> Adapter = (InPaintingSubsystem != nullptr) ? InPaintingSubsystem->GetAdapterForComponent(InComponent) : nullptr;
		return Adapter.IsValid() ? Adapter->GetSourceAsset() : nullptr;
	}

	static UMeshPaintingSubsystem const* GetPaintingSubsystem()
	{
		return (GEngine != nullptr) ? GEngine->GetEngineSubsystem<UMeshPaintingSubsystem>() : nullptr;
	}
}

/*
 * ToolBuilder
 */

bool UMeshTextureAssetStrokeToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	UMeshPaintingSubsystem const* MeshPaintingSubsystem = GEngine->GetEngineSubsystem<UMeshPaintingSubsystem>();
	if (MeshPaintingSubsystem == nullptr || !MeshPaintingSubsystem->GetSelectionSupportsTextureAssetPaint())
	{
		return false;
	}

	// A stroke on the CPU backend only shows when it ends, so the tool does not start without a registered backend.
	return UE::MeshPaintingCore::IsRegisteredBackendAvailable(EMeshPaintStrokeTarget::TextureAsset);
}

UInteractiveTool* UMeshTextureAssetStrokeToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	return NewObject<UMeshTextureAssetStrokeTool>(SceneState.ToolManager);
}

/*
 * Tool
 */

UMeshTextureAssetStrokeTool::UMeshTextureAssetStrokeTool()
{
	PropertyClass = UMeshTextureAssetStrokeToolProperties::StaticClass();
}

void UMeshTextureAssetStrokeTool::Setup()
{
	Super::Setup();

	AssetProperties = Cast<UMeshTextureAssetStrokeToolProperties>(BrushProperties);
}

void UMeshTextureAssetStrokeTool::OnTick(float DeltaTime)
{
	// PaintTexture can be set without a property change notification, from Python or an undo for example.
	OnPaintTextureChanged(EUVChannelUpdate::KeepIfListed);

	Super::OnTick(DeltaTime);
}

void UMeshTextureAssetStrokeTool::OnPropertyModified(UObject* PropertySet, FProperty* Property)
{
	Super::OnPropertyModified(PropertySet, Property);

	if (Property == nullptr || AssetProperties == nullptr)
	{
		return;
	}

	if (Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMeshTextureAssetStrokeToolProperties, PaintTexture))
	{
		OnPaintTextureChanged(EUVChannelUpdate::FromList);
	}
	else if (Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMeshTextureAssetStrokeToolProperties, UVChannel))
	{
		AssetProperties->UVChannel = FMath::Clamp(AssetProperties->UVChannel, 0, FMath::Max(0, GetMinMaxUVChannels().Y - 1));
		AddRecentTexture();
	}
}

void UMeshTextureAssetStrokeTool::GetModifiedTexturesToSave(TArray<UObject*>& OutTexturesToSave) const
{
	UTexture2D* Texture = GetPaintTexture();
	if (Texture != nullptr && Texture->GetOutermost()->IsDirty())
	{
		OutTexturesToSave.AddUnique(Texture);
	}
}

void UMeshTextureAssetStrokeTool::GetViewportVisualization(FMeshPaintViewportVisualization& OutVisualization) const
{
	OutVisualization.PaintMode = EMeshPaintVisualizePaintMode::TextureAsset;
	OutVisualization.Texture = GetDisplayedPaintTexture();
	OutVisualization.UVChannel = GetUVChannel();
}

bool UMeshTextureAssetStrokeTool::IsValidForSelection() const
{
	// Same conditions as the builder of the tool.
	UMeshPaintingSubsystem const* MeshPaintingSubsystem = GEngine->GetEngineSubsystem<UMeshPaintingSubsystem>();
	return MeshPaintingSubsystem != nullptr && MeshPaintingSubsystem->GetSelectionSupportsTextureAssetPaint() && UE::MeshPaintingCore::IsRegisteredBackendAvailable(EMeshPaintStrokeTarget::TextureAsset);
}

void UMeshTextureAssetStrokeTool::CycleTextures(const int32 InDirection)
{
	if (AssetProperties == nullptr || PaintableTextures.IsEmpty() || InDirection == 0)
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("CycleTexture", "Changed Current Texture"));

	UTexture2D const* CurrentTexture = AssetProperties->PaintTexture;
	int32 CurrentIndex = INDEX_NONE;
	if (CurrentTexture == nullptr)
	{
		// Forward starts at the first entry, backward at the last one.
		CurrentIndex = (InDirection > 0) ? -1 : 0;
	}
	else
	{
		CurrentIndex = PaintableTextures.IndexOfByPredicate([CurrentTexture](TWeakObjectPtr<UTexture2D> const& InTexture)
		{
			return InTexture.Get() == CurrentTexture;
		});
		if (CurrentIndex == INDEX_NONE)
		{
			return;
		}
	}

	// A texture is listed once per UV channel, the entries of the current texture are skipped.
	const int32 NumTextures = PaintableTextures.Num();
	for (int32 Step = 1; Step <= NumTextures; ++Step)
	{
		const int32 NewIndex = ((CurrentIndex + InDirection * Step) % NumTextures + NumTextures) % NumTextures;
		UTexture2D* NewTexture = PaintableTextures[NewIndex].Get();
		if (NewTexture != nullptr && NewTexture != CurrentTexture)
		{
			AssetProperties->PaintTexture = NewTexture;
			OnPaintTextureChanged(EUVChannelUpdate::FromList);
			NotifyOfPropertyChangeByTool(AssetProperties);
			return;
		}
	}
}

bool UMeshTextureAssetStrokeTool::ShouldFilterTextureAsset(const FAssetData& AssetData) const
{
	const FSoftObjectPath AssetPath = AssetData.GetSoftObjectPath();
	return !PaintableTextures.ContainsByPredicate([&AssetPath](TWeakObjectPtr<UTexture2D> const& InTexture)
	{
		return FSoftObjectPath(InTexture.Get()) == AssetPath;
	});
}

UTexture2D* UMeshTextureAssetStrokeTool::GetPaintTexture() const
{
	return AssetProperties != nullptr ? AssetProperties->PaintTexture.Get() : nullptr;
}

UTexture* UMeshTextureAssetStrokeTool::GetDisplayedPaintTexture() const
{
	UTexture2D* PaintTexture = GetPaintTexture();
	if (PaintTexture != nullptr && Session.IsValid())
	{
		if (UTexture* PreviewTexture = Session->FindPreviewTexture(PaintTexture))
		{
			return PreviewTexture;
		}
	}
	return PaintTexture;
}

int32 UMeshTextureAssetStrokeTool::GetUVChannel() const
{
	return AssetProperties != nullptr ? AssetProperties->UVChannel : 0;
}

FIntPoint UMeshTextureAssetStrokeTool::GetMinMaxUVChannels() const
{
	UMeshPaintingSubsystem const* MeshPaintingSubsystem = GEngine->GetEngineSubsystem<UMeshPaintingSubsystem>();
	if (MeshPaintingSubsystem == nullptr)
	{
		return FIntPoint::ZeroValue;
	}

	int32 MinNumUVs = INDEX_NONE;
	int32 MaxNumUVs = INDEX_NONE;
	for (UMeshComponent const* Component : GetTargetComponents())
	{
		const int32 NumUVs = MeshPaintingSubsystem->GetNumberOfUVs(Component, 0);
		MinNumUVs = (MinNumUVs == INDEX_NONE) ? NumUVs : FMath::Min(MinNumUVs, NumUVs);
		MaxNumUVs = (MaxNumUVs == INDEX_NONE) ? NumUVs : FMath::Max(MaxNumUVs, NumUVs);
	}
	return FIntPoint(FMath::Max(MinNumUVs, 0), FMath::Max(MaxNumUVs, 0));
}

TPimplPtr<FMeshPaintStroke> UMeshTextureAssetStrokeTool::MakeStroke(TConstArrayView<UMeshComponent*> InComponents, FMeshPaintBrush const& InBrush, FText const& InDescription)
{
	// The preview of a texture set without a notification since the last tick is released before this stroke uses the new one.
	OnPaintTextureChanged(EUVChannelUpdate::KeepIfListed);

	// A stroke without a texture would only log a warning.
	UTexture2D* Texture = GetPaintTexture();
	if (Texture == nullptr)
	{
		return TPimplPtr<FMeshPaintStroke>();
	}

	FMeshPaintTextureTarget TextureTarget;
	TextureTarget.Texture = Texture;
	TextureTarget.UVChannel = GetUVChannel();
	return MakePimpl<FMeshPaintStroke>(InComponents, TextureTarget, InBrush, InDescription, Session.Get());
}

bool UMeshTextureAssetStrokeTool::IsTargetComponent(UMeshComponent* InComponent, TSharedPtr<IMeshPaintComponentAdapter> const& InAdapter) const
{
	// The GPU backend paints every component kind except instanced meshes, which are left for a later step.
	return Super::IsTargetComponent(InComponent, InAdapter) && InAdapter.IsValid() && InAdapter->SupportsGpuTexturePaint();
}

void UMeshTextureAssetStrokeTool::OnTargetsRecached()
{
	Super::OnTargetsRecached();

	// Say why a selected mesh takes no paint, rather than leaving the stroke to skip it.
	UMeshPaintingSubsystem const* PaintingSubsystem = MeshTextureAssetStrokeToolPrivate::GetPaintingSubsystem();
	if (PaintingSubsystem != nullptr)
	{
		bool bHasExcluded = false;
		bool bHasNaniteSkeletalMesh = false;
		for (UMeshComponent* Component : PaintingSubsystem->GetPaintableMeshComponents())
		{
			const TSharedPtr<IMeshPaintComponentAdapter> Adapter = PaintingSubsystem->GetAdapterForComponent(Component);
			if (Adapter.IsValid() && Adapter->SupportsTexturePaint() && !Adapter->SupportsGpuTexturePaint())
			{
				bHasExcluded = true;
			}
			USkeletalMeshComponent const* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(Component);
			if (SkeletalMeshComponent != nullptr && SkeletalMeshComponent->GetSkeletalMeshAsset() != nullptr && SkeletalMeshComponent->GetSkeletalMeshAsset()->IsNaniteEnabled())
			{
				bHasNaniteSkeletalMesh = true;
			}
		}
		if (bHasExcluded)
		{
			GetToolManager()->DisplayMessage(LOCTEXT("ExcludedComponents", "Texture Asset can't paint instanced meshes or geometry collections drawn through proxy meshes yet."), EToolMessageLevel::UserNotification);
		}
		else if (bHasNaniteSkeletalMesh)
		{
			GetToolManager()->DisplayMessage(LOCTEXT("NaniteSkeletalFallback", "A Nanite skeletal mesh is painted on its fallback mesh, paint may not follow the full detail surface."), EToolMessageLevel::UserNotification);
		}
	}

	if (AssetProperties == nullptr || PaintingSubsystem == nullptr)
	{
		return;
	}

	const UE::MeshPaintingCore::FTextureAssetChoices Choices = UE::MeshPaintingCore::FindPaintableTextureAssets(GetTargetComponents(),
		[PaintingSubsystem](UMeshComponent* InComponent) { return PaintingSubsystem->GetAdapterForComponent(InComponent).Get(); },
		AssetProperties->PaintTexture, AssetProperties->UVChannel);

	PaintableTextures.Reset(Choices.Textures.Num());
	PaintableUVChannels.Reset(Choices.Textures.Num());
	for (FPaintableTexture const& Entry : Choices.Textures)
	{
		PaintableTextures.Add(Cast<UTexture2D>(Entry.Texture));
		PaintableUVChannels.Add(Entry.UVChannelIndex);
	}

	UTexture2D* SelectedTexture = nullptr;
	int32 SelectedUVChannel = AssetProperties->UVChannel;
	if (PaintableTextures.IsValidIndex(Choices.SelectedIndex))
	{
		SelectedTexture = PaintableTextures[Choices.SelectedIndex].Get();
		SelectedUVChannel = PaintableUVChannels[Choices.SelectedIndex];
	}

	// A texture chosen earlier for one of these meshes comes before the current texture and the material's default.
	// A choice made for this selection is the most recent one recorded for its meshes, so it is found again here.
	UTexture2D* RecentTexture = nullptr;
	int32 RecentUVChannel = 0;
	if (FindRecentTexture(RecentTexture, RecentUVChannel))
	{
		SelectedTexture = RecentTexture;
		SelectedUVChannel = RecentUVChannel;
	}

	const bool bSelectionChanged = AssetProperties->PaintTexture != SelectedTexture || AssetProperties->UVChannel != SelectedUVChannel;
	AssetProperties->PaintTexture = SelectedTexture;
	AssetProperties->UVChannel = SelectedUVChannel;

	// The UV channel is the one of the selected entry, not the first one of the texture.
	OnPaintTextureChanged(EUVChannelUpdate::Keep);

	if (bSelectionChanged)
	{
		NotifyOfPropertyChangeByTool(AssetProperties);
	}
}

FText UMeshTextureAssetStrokeTool::GetStartMessage() const
{
	return LOCTEXT("OnStartTextureAssetStrokeTool", "Paint a texture used by the materials of the selected meshes. Hold Shift to paint the erase color.");
}

bool UMeshTextureAssetStrokeTool::IsMeshAdapterSupported(TSharedPtr<IMeshPaintComponentAdapter> MeshAdapter) const
{
	return MeshAdapter.IsValid() && MeshAdapter->SupportsTexturePaint();
}

void UMeshTextureAssetStrokeTool::OnPaintTextureChanged(const EUVChannelUpdate InUVChannelUpdate)
{
	if (AssetProperties == nullptr)
	{
		return;
	}

	UTexture2D* NewTexture = AssetProperties->PaintTexture;
	UTexture2D* OldTexture = ActivePaintTexture.Get();
	if (NewTexture == OldTexture)
	{
		return;
	}

	// A release is ignored while a stroke uses the texture, so the stroke goes first.
	CancelStroke();
	if (OldTexture != nullptr && Session.IsValid())
	{
		Session->ReleasePaintTexture(OldTexture);
	}
	ActivePaintTexture = NewTexture;

	if (InUVChannelUpdate == EUVChannelUpdate::Keep)
	{
		return;
	}

	// A caller that set both properties without a notification keeps its channel when the texture is listed with it.
	const bool bKeepUVChannel = InUVChannelUpdate == EUVChannelUpdate::KeepIfListed && IsPaintableEntry(NewTexture, AssetProperties->UVChannel);
	if (!bKeepUVChannel)
	{
		const int32 UVChannel = FindPaintableUVChannel(NewTexture);
		if (UVChannel != INDEX_NONE)
		{
			AssetProperties->UVChannel = UVChannel;
		}
	}

	// Every change but the one a recache makes itself is a choice: the picker, the cycle keys, a script.
	AddRecentTexture();
}

void UMeshTextureAssetStrokeTool::AddRecentTexture()
{
	UTexture2D* Texture = (AssetProperties != nullptr) ? AssetProperties->PaintTexture.Get() : nullptr;
	if (Texture == nullptr)
	{
		return;
	}

	UMeshPaintingSubsystem const* PaintingSubsystem = MeshTextureAssetStrokeToolPrivate::GetPaintingSubsystem();
	TArray<UObject*> Meshes;
	for (UMeshComponent* Component : GetTargetComponents())
	{
		if (UObject* Mesh = MeshTextureAssetStrokeToolPrivate::GetRecentTextureKey(PaintingSubsystem, Component))
		{
			Meshes.AddUnique(Mesh);
		}
	}
	if (Meshes.IsEmpty())
	{
		return;
	}

	// One entry per mesh, and none for a mesh or a texture that is gone.
	TArray<FMeshPaintRecentTexture>& Recent = AssetProperties->RecentTextures;
	Recent.RemoveAll([&Meshes](FMeshPaintRecentTexture const& InEntry)
	{
		return !InEntry.Mesh.IsValid() || !InEntry.Texture.IsValid() || Meshes.Contains(InEntry.Mesh.Get());
	});

	int32 InsertIndex = 0;
	for (UObject* Mesh : Meshes)
	{
		FMeshPaintRecentTexture Entry;
		Entry.Mesh = Mesh;
		Entry.Texture = Texture;
		Entry.UVChannel = AssetProperties->UVChannel;
		Recent.Insert(Entry, InsertIndex++);
	}

	// The oldest choices go first.
	constexpr int32 MaxRecentTextures = 64;
	if (Recent.Num() > MaxRecentTextures)
	{
		Recent.SetNum(MaxRecentTextures);
	}
}

bool UMeshTextureAssetStrokeTool::FindRecentTexture(UTexture2D*& OutTexture, int32& OutUVChannel) const
{
	if (AssetProperties == nullptr || AssetProperties->RecentTextures.IsEmpty())
	{
		return false;
	}

	UMeshPaintingSubsystem const* PaintingSubsystem = MeshTextureAssetStrokeToolPrivate::GetPaintingSubsystem();
	TArray<UObject const*> Meshes;
	for (UMeshComponent* Component : GetTargetComponents())
	{
		if (UObject const* Mesh = MeshTextureAssetStrokeToolPrivate::GetRecentTextureKey(PaintingSubsystem, Component))
		{
			Meshes.AddUnique(Mesh);
		}
	}

	// A component can override the materials of its mesh, so the choice only stands while the paintable list has it.
	for (FMeshPaintRecentTexture const& Entry : AssetProperties->RecentTextures)
	{
		UTexture2D* Texture = Entry.Texture.Get();
		if (Texture != nullptr && Meshes.Contains(Entry.Mesh.Get()) && IsPaintableEntry(Texture, Entry.UVChannel))
		{
			OutTexture = Texture;
			OutUVChannel = Entry.UVChannel;
			return true;
		}
	}
	return false;
}

int32 UMeshTextureAssetStrokeTool::FindPaintableUVChannel(UTexture2D const* InTexture) const
{
	if (InTexture == nullptr)
	{
		return INDEX_NONE;
	}

	const int32 Index = PaintableTextures.IndexOfByPredicate([InTexture](TWeakObjectPtr<UTexture2D> const& InEntry)
	{
		return InEntry.Get() == InTexture;
	});
	return PaintableUVChannels.IsValidIndex(Index) ? PaintableUVChannels[Index] : INDEX_NONE;
}

bool UMeshTextureAssetStrokeTool::IsPaintableEntry(UTexture2D const* InTexture, const int32 InUVChannel) const
{
	if (InTexture == nullptr)
	{
		return false;
	}

	for (int32 Index = 0; Index < PaintableTextures.Num(); ++Index)
	{
		if (PaintableTextures[Index].Get() == InTexture && PaintableUVChannels.IsValidIndex(Index) && PaintableUVChannels[Index] == InUVChannel)
		{
			return true;
		}
	}
	return false;
}

#undef LOCTEXT_NAMESPACE
