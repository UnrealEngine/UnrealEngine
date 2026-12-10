// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshWorldChannelStrokeTool.h"

#include "Editor.h"
#include "Engine/HitResult.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "InteractiveToolManager.h"
#include "MeshPaintChannelSet.h"
#include "MeshPaintCore.h"
#include "MeshPaintSession.h"
#include "MeshPaintStrokeBrushMath.h"
#include "MeshPaintTextureAssets.h"
#include "MeshPaintWorldChannelStroke.h"
#include "Misc/ScopeExit.h"
#include "ToolContextInterfaces.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshWorldChannelStrokeTool)

#define LOCTEXT_NAMESPACE "MeshWorldChannelStrokeTool"

/*
 * Builder
 */

bool UMeshWorldChannelStrokeToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	return SceneState.World != nullptr;
}

UInteractiveTool* UMeshWorldChannelStrokeToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UMeshWorldChannelStrokeTool* Tool = NewObject<UMeshWorldChannelStrokeTool>(SceneState.ToolManager);
	Tool->SetWorld(SceneState.World);
	return Tool;
}

/*
 * Properties
 */

TArray<FName> UMeshWorldChannelStrokeToolProperties::GetChannelNames() const
{
	TArray<FName> Names;
	if (ChannelSet != nullptr)
	{
		for (FMeshPaintChannelDesc const& Desc : ChannelSet->Channels)
		{
			Names.Add(Desc.ChannelName);
		}
	}
	return Names;
}

/*
 * Tool
 */

UMeshWorldChannelStrokeTool::UMeshWorldChannelStrokeTool()
{
	PropertyClass = UMeshWorldChannelStrokeToolProperties::StaticClass();
}

void UMeshWorldChannelStrokeTool::SetWorld(UWorld* InWorld)
{
	TargetWorld = InWorld;
}

void UMeshWorldChannelStrokeTool::Setup()
{
	Session = MakePimpl<UE::MeshPaintingCore::FMeshPaintSession>();

	Super::Setup();

	ChannelProperties = CastChecked<UMeshWorldChannelStrokeToolProperties>(BrushProperties);

	RefreshChannel();
}

void UMeshWorldChannelStrokeTool::Shutdown(EToolShutdownType ShutdownType)
{
	if (ShutdownType == EToolShutdownType::Cancel)
	{
		CancelStroke();
	}
	else
	{
		EndStroke();
	}

	// The session takes the preview down.
	Session.Reset();

	Super::Shutdown(ShutdownType);
}

void UMeshWorldChannelStrokeTool::OnTick(float DeltaTime)
{
	Super::OnTick(DeltaTime);

	ApplyPendingInput(false, (double)DeltaTime);
	if (Session.IsValid())
	{
		Session->Tick();
	}
	UpdateTraceFilterWarning();
}

void UMeshWorldChannelStrokeTool::UpdateTraceFilterWarning()
{
	if (ChannelProperties == nullptr)
	{
		return;
	}
	// Two counters, cheap enough for every tick.
	const bool bNothingSelected = HitFilter.IsValid()
		&& ChannelProperties->TraceFilter == EMeshPaintWorldChannelTraceFilter::SelectedOnly
		&& GEditor != nullptr && GEditor->GetSelectedActorCount() == 0 && GEditor->GetSelectedComponentCount() == 0;
	ChannelProperties->TraceFilterWarning = bNothingSelected
		? LOCTEXT("NothingSelected", "Nothing is selected, so the brush can't land with Selected Only. Select what to paint, or pick another Trace Filter.")
		: RefreshedTraceFilterWarning;
}

void UMeshWorldChannelStrokeTool::OnPropertyModified(UObject* PropertySet, FProperty* Property)
{
	Super::OnPropertyModified(PropertySet, Property);

	if (PropertySet != ChannelProperties || Property == nullptr)
	{
		return;
	}
	const FName PropertyName = Property->GetFName();
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UMeshWorldChannelStrokeToolProperties, ChannelSet)
		|| PropertyName == GET_MEMBER_NAME_CHECKED(UMeshWorldChannelStrokeToolProperties, Channel)
		|| PropertyName == GET_MEMBER_NAME_CHECKED(UMeshWorldChannelStrokeToolProperties, TraceFilter))
	{
		// A stroke paints the channel it started on.
		EndStroke();
		RefreshChannel();
	}
}

void UMeshWorldChannelStrokeTool::RefreshChannel()
{
	UTexture2D* PreviousTexture = ChannelTexture.Get();
	ChannelTexture.Reset();
	HitFilter.Reset();
	RefreshedTraceFilterWarning = FText::GetEmpty();
	ON_SCOPE_EXIT
	{
		UpdateTraceFilterWarning();
	};

	// Why the channel can't be painted, empty when it can.
	FText StatusText;
	UMeshPaintChannelSet* ChannelSet = ChannelProperties != nullptr ? ChannelProperties->ChannelSet.Get() : nullptr;
	if (ChannelSet == nullptr || ChannelSet->Channels.IsEmpty())
	{
		StatusText = LOCTEXT("NoChannelSet", "Pick a channel set to paint.");
	}
	else
	{
		FMeshPaintChannelDesc const* Desc = ChannelSet->GetChannelDesc(ChannelProperties->Channel);
		if (Desc == nullptr)
		{
			Desc = &ChannelSet->Channels[0];
			ChannelProperties->Channel = Desc->ChannelName;
		}

		Mapping = UE::MeshPaintingToolset::MakeWorldChannelMapping(*Desc);
		const UE::MeshPaintingCore::ETextureAssetPaintSupport Support = UE::MeshPaintingCore::GetTextureAssetPaintSupport(Desc->PaintTexture);
		if (Support != UE::MeshPaintingCore::ETextureAssetPaintSupport::Paintable)
		{
			StatusText = FText::Format(LOCTEXT("ChannelNotPaintable", "Channel {0} can't be painted: {1}"), FText::FromName(Desc->ChannelName), UE::MeshPaintingCore::GetTextureAssetPaintSupportText(Support));
		}
		else
		{
			ChannelTexture = Desc->PaintTexture;
			HitFilter = MakeUnique<UE::MeshPaintingToolset::FMeshPaintWorldChannelHitFilter>(Desc->PaintTexture, ChannelProperties->TraceFilter);
			// The materials and terrain are checked here, the selection every tick in UpdateTraceFilterWarning.
			if (ChannelProperties->TraceFilter == EMeshPaintWorldChannelTraceFilter::UsesChannelTexture && !HitFilter->HasSamplingMaterials())
			{
				RefreshedTraceFilterWarning = FText::Format(LOCTEXT("ChannelTextureNotSampled", "No loaded material samples {0}, so the brush can't land with Uses Channel Texture. Pick another Trace Filter to paint anyway."), FText::FromString(Desc->PaintTexture->GetName()));
			}
			else if (ChannelProperties->TraceFilter == EMeshPaintWorldChannelTraceFilter::TerrainOnly && !UE::MeshPaintingToolset::HasTerrainComponent(TargetWorld.Get()))
			{
				RefreshedTraceFilterWarning = LOCTEXT("NoTerrain", "The level has no landscape or mesh terrain, so the brush can't land with Terrain Only. Pick another Trace Filter to paint anyway.");
			}
		}
	}

	// The preview of a texture the tool no longer paints comes down.
	if (PreviousTexture != nullptr && PreviousTexture != ChannelTexture.Get() && Session.IsValid())
	{
		Session->ReleasePaintTexture(PreviousTexture);
	}

	GetToolManager()->DisplayMessage(StatusText, EToolMessageLevel::UserWarning);

	const float MaxRadius = GetMaxBrushRadius();
	const float MinRadius = GetMinBrushRadius();
	BrushProperties->Radius = FMath::Clamp(BrushProperties->Radius, MinRadius, MaxRadius);
	// Reset sets the suggested radius, so it stays in the range of the channel too.
	UpdateSuggestedRadius();
	BrushProperties->SuggestedRadius = FMath::Clamp(BrushProperties->SuggestedRadius, MinRadius, MaxRadius);
	if (ChannelProperties->MaxRadius != MaxRadius || ChannelProperties->MinRadius != MinRadius)
	{
		ChannelProperties->MaxRadius = MaxRadius;
		ChannelProperties->MinRadius = MinRadius;
		// The details rebuild, so the Radius slider takes the range of the channel.
		OnPropertySetsModified.Broadcast();
	}
}

bool UMeshWorldChannelStrokeTool::CanPaint() const
{
	return ChannelTexture.IsValid() && HitFilter.IsValid() && Session.IsValid();
}

FMeshPaintBrush UMeshWorldChannelStrokeTool::MakeBrush() const
{
	FMeshPaintBrush Brush;
	Brush.Radius = BrushProperties->Radius;
	Brush.Strength = BrushProperties->Strength;
	Brush.Falloff = 1.0f - BrushProperties->Hardness;
	Brush.Flow = ChannelProperties->Flow;
	const float PaintValue = GetPaintValue();
	Brush.PaintColor = FLinearColor(PaintValue, PaintValue, PaintValue, PaintValue);
	Brush.EraseColor = FLinearColor::Transparent;
	return Brush;
}

float UMeshWorldChannelStrokeTool::GetPaintValue() const
{
	return ChannelProperties->bUseTargetValue ? FMath::Clamp(ChannelProperties->TargetValue, 0.0f, 1.0f) : 1.0f;
}

UE::MeshPaintingCore::EMeshPaintWorldChannelOp UMeshWorldChannelStrokeTool::GetStrokeOp() const
{
	using UE::MeshPaintingCore::EMeshPaintWorldChannelOp;
	switch (ChannelProperties->Operation)
	{
	case EMeshWorldChannelBrushOp::Smooth:
		return EMeshPaintWorldChannelOp::Smooth;
	case EMeshWorldChannelBrushOp::Erase:
		return bStrokeInverted ? EMeshPaintWorldChannelOp::Paint : EMeshPaintWorldChannelOp::Erase;
	case EMeshWorldChannelBrushOp::Paint:
	default:
		return bStrokeInverted ? EMeshPaintWorldChannelOp::Erase : EMeshPaintWorldChannelOp::Paint;
	}
}

void UMeshWorldChannelStrokeTool::CycleChannels(const int32 InDirection)
{
	UMeshPaintChannelSet const* ChannelSet = ChannelProperties->ChannelSet.Get();
	if (ChannelSet == nullptr || ChannelSet->Channels.IsEmpty() || InDirection == 0)
	{
		return;
	}
	const int32 NumChannels = ChannelSet->Channels.Num();
	const int32 CurrentIndex = ChannelSet->Channels.IndexOfByPredicate([this](FMeshPaintChannelDesc const& InDesc)
	{
		return InDesc.ChannelName == ChannelProperties->Channel;
	});
	const int32 NewIndex = (CurrentIndex == INDEX_NONE) ? 0 : ((CurrentIndex + InDirection) % NumChannels + NumChannels) % NumChannels;
	ChannelProperties->Channel = ChannelSet->Channels[NewIndex].ChannelName;

	// Same path as picking the channel in the details panel.
	OnPropertyModified(ChannelProperties, FindFProperty<FProperty>(UMeshWorldChannelStrokeToolProperties::StaticClass(), GET_MEMBER_NAME_CHECKED(UMeshWorldChannelStrokeToolProperties, Channel)));
	NotifyOfPropertyChangeByTool(ChannelProperties);
}

void UMeshWorldChannelStrokeTool::GetModifiedTexturesToSave(TArray<UObject*>& OutTexturesToSave) const
{
	// Every texture of the set, a stroke on another channel may have left one unsaved.
	UMeshPaintChannelSet const* ChannelSet = ChannelProperties != nullptr ? ChannelProperties->ChannelSet.Get() : nullptr;
	if (ChannelSet == nullptr)
	{
		return;
	}
	for (FMeshPaintChannelDesc const& Desc : ChannelSet->Channels)
	{
		UTexture2D* Texture = Desc.PaintTexture;
		if (Texture != nullptr && Texture->GetOutermost()->IsDirty())
		{
			OutTexturesToSave.AddUnique(Texture);
		}
	}
}

void UMeshWorldChannelStrokeTool::FillChannel()
{
	if (Stroke.IsValid())
	{
		return;
	}
	// The channel set asset may have been edited since the last refresh.
	RefreshChannel();
	if (!CanPaint())
	{
		return;
	}
	const EMeshWorldChannelBrushOp Operation = ChannelProperties->Operation;
	FText const TransactionName = (Operation == EMeshWorldChannelBrushOp::Smooth) ? LOCTEXT("SmoothChannel", "Smooth World Channel")
		: (Operation == EMeshWorldChannelBrushOp::Erase) ? LOCTEXT("ClearChannel", "Clear World Channel")
		: LOCTEXT("FillChannel", "Fill World Channel");
	UE::MeshPaintingCore::FMeshPaintWorldChannelStroke FillStroke(ChannelTexture.Get(), Mapping, MakeBrush(), TransactionName, Session.Get());
	if (Operation == EMeshWorldChannelBrushOp::Smooth)
	{
		FillStroke.SmoothFill();
	}
	else
	{
		FillStroke.Fill(Operation == EMeshWorldChannelBrushOp::Erase ? 0.0f : GetPaintValue());
	}
	FillStroke.UpdatePreview();
	FillStroke.End();
	GetToolManager()->PostInvalidation();
}

void UMeshWorldChannelStrokeTool::GetViewportVisualization(FMeshPaintViewportVisualization& OutVisualization) const
{
	UTexture* DisplayedTexture = nullptr;
	UE::MeshPaintingCore::FMeshPaintWorldChannelMapping DisplayedMapping;
	const bool bShown = GetDisplayedChannel(DisplayedTexture, DisplayedMapping);
	OutVisualization.PaintMode = EMeshPaintVisualizePaintMode::WorldChannel;
	OutVisualization.Texture = bShown ? DisplayedTexture : nullptr;
	OutVisualization.WorldChannel = DisplayedMapping;
}

bool UMeshWorldChannelStrokeTool::GetDisplayedChannel(UTexture*& OutTexture, UE::MeshPaintingCore::FMeshPaintWorldChannelMapping& OutMapping) const
{
	UTexture2D* Texture = ChannelTexture.Get();
	if (Texture == nullptr)
	{
		return false;
	}
	UTexture* PreviewTexture = Session.IsValid() ? Session->FindPreviewTexture(Texture) : nullptr;
	OutTexture = PreviewTexture != nullptr ? PreviewTexture : Texture;
	OutMapping = Mapping;
	return true;
}

FInputRayHit UMeshWorldChannelStrokeTool::CanBeginClickDragSequence(const FInputDeviceRay& PressPos)
{
	// Ctrl+click goes to the level editor selection, as in the other paint tools.
	if (FSlateApplication::IsInitialized() && FSlateApplication::Get().GetModifierKeys().IsControlDown())
	{
		return FInputRayHit();
	}
	return Super::CanBeginClickDragSequence(PressPos);
}

bool UMeshWorldChannelStrokeTool::HitTest(const FRay& Ray, FHitResult& OutHit)
{
	if (!HitFilter.IsValid())
	{
		return false;
	}
	UWorld* World = TargetWorld.Get();
	return HitFilter->FindHit(World, Ray, OutHit);
}

void UMeshWorldChannelStrokeTool::OnBeginDrag(const FRay& Ray)
{
	Super::OnBeginDrag(Ray);

	// A drag that began before the last one ended cleanly must not leave its stroke open.
	CancelStroke();
	// The channel set asset may have been edited since the last refresh.
	RefreshChannel();
	if (!CanPaint())
	{
		return;
	}

	bStrokeInverted = GetShiftToggle();
	Stroke = MakePimpl<UE::MeshPaintingCore::FMeshPaintWorldChannelStroke>(ChannelTexture.Get(), Mapping, MakeBrush(), LOCTEXT("PaintChannel", "Paint World Channel"), Session.Get());
	DabPlacer.Reset();
	Tracer.Reset();
	Airbrush.Reset();
	CursorHit.Reset();
	PendingRays.Reset();
	PendingRays.Add(Ray);
}

void UMeshWorldChannelStrokeTool::OnUpdateDrag(const FRay& Ray)
{
	if (Stroke.IsValid())
	{
		PendingRays.Add(Ray);
	}
}

void UMeshWorldChannelStrokeTool::OnEndDrag(const FRay& Ray)
{
	Super::OnEndDrag(Ray);

	if (Stroke.IsValid())
	{
		PendingRays.Add(Ray);
	}
	EndStroke();
}

void UMeshWorldChannelStrokeTool::OnCancelDrag()
{
	Super::OnCancelDrag();
	CancelStroke();
}

float UMeshWorldChannelStrokeTool::GetMaxBrushRadius() const
{
	if (!ChannelTexture.IsValid())
	{
		return Super::GetMaxBrushRadius();
	}
	// A brush centred on the channel covers all of it at half its width.
	const FVector2D Size = Mapping.GetClampWorldRect().GetSize();
	return (float)(0.5 * FMath::Max(Size.X, Size.Y));
}

float UMeshWorldChannelStrokeTool::GetMinBrushRadius() const
{
	UTexture2D const* Texture = ChannelTexture.Get();
	const FIntPoint TextureSize = (Texture != nullptr) ? Texture->GetImportedSize() : FIntPoint::ZeroValue;
	if (TextureSize.X <= 0 || TextureSize.Y <= 0)
	{
		return Super::GetMinBrushRadius();
	}
	// A brush much smaller than a texel paints the same as one a quarter of a texel wide. Only a channel narrower than half a
	// texel would put that above the maximum.
	const double TexelWorldSize = FMath::Max(FMath::Abs(Mapping.UVToWorldScale.X) / TextureSize.X, FMath::Abs(Mapping.UVToWorldScale.Y) / TextureSize.Y);
	const float MinRadius = FMath::Max(Super::GetMinBrushRadius(), (float)UE::MeshPaintingToolset::RoundDownToNiceValue(0.25 * TexelWorldSize));
	return FMath::Min(MinRadius, GetMaxBrushRadius());
}

double UMeshWorldChannelStrokeTool::EstimateMaximumTargetDimension()
{
	if (!ChannelTexture.IsValid())
	{
		return Super::EstimateMaximumTargetDimension();
	}
	const FVector2D Size = Mapping.GetClampWorldRect().GetSize();
	return FMath::Max(Size.X, Size.Y);
}

void UMeshWorldChannelStrokeTool::ApplyPendingInput(const bool bInEndOfStroke, const double InDeltaSeconds)
{
	const bool bAirbrushing = ChannelProperties->bAirbrush && !bInEndOfStroke;
	if (!Stroke.IsValid() || (PendingRays.IsEmpty() && !bInEndOfStroke && !bAirbrushing))
	{
		return;
	}

	const double Spacing = (double)BrushProperties->Radius * (double)ChannelProperties->DabSpacing;
	const auto TraceRays = [this](TConstArrayView<FRay> InRays)
	{
		TArray<FMeshPaintTraceHit> RayHits;
		RayHits.Reserve(InRays.Num());
		for (FRay const& Ray : InRays)
		{
			FMeshPaintTraceHit& TraceHit = RayHits.AddDefaulted_GetRef();
			FHitResult Hit;
			if (HitTest(Ray, Hit))
			{
				TraceHit.bHit = true;
				TraceHit.Location = Hit.ImpactPoint;
				TraceHit.Normal = Hit.ImpactNormal;
				TraceHit.Distance = (float)Hit.Distance;
			}
		}
		return RayHits;
	};

	// A fast drag gets traces in between its cursor rays, so the dabs keep the spacing.
	TArray<FMeshPaintTraceHit> Hits;
	for (FRay const& Ray : PendingRays)
	{
		const FMeshPaintTraceHit NewHit = Tracer.AddRay(Ray, Spacing, (double)BrushProperties->Radius, TraceRays, Hits);
		CursorHit.Reset();
		if (NewHit.bHit)
		{
			CursorHit = NewHit;
			UpdateBrushStamp(NewHit.Location, NewHit.Normal, NewHit.Distance);
		}
	}
	PendingRays.Reset();
	UE::MeshPaintingToolset::FMeshPaintDabOrientation Orientation;
	TArray<FMeshPaintDab> Dabs;
	DabPlacer.AddHits(Hits, Spacing, false, Orientation, Dabs);
	if (bInEndOfStroke)
	{
		DabPlacer.Flush(Orientation, Dabs);
	}
	if (!Dabs.IsEmpty())
	{
		Airbrush.NotifyDabPlaced();
	}
	else if (bAirbrushing)
	{
		// The operation applies to the whole batch, so the dab itself never erases.
		TOptional<FMeshPaintDab> CursorDab;
		if (CursorHit.IsSet())
		{
			FMeshPaintDab& Dab = CursorDab.Emplace();
			Dab.Location = CursorHit->Location;
			Dab.Normal = CursorHit->Normal;
			Dab.Tangent = Orientation.ViewUp;
		}
		Airbrush.AddTime(InDeltaSeconds, UE::MeshPaintingToolset::FMeshPaintAirbrush::GetDabsPerSecond(ChannelProperties->DabSpacing), CursorDab, Dabs);
	}
	if (Dabs.IsEmpty())
	{
		return;
	}

	// The brush hotkeys work during a drag, the change applies from these dabs on.
	Stroke->SetBrush(MakeBrush());
	Stroke->ApplyDabs(Dabs, GetStrokeOp());
	Stroke->UpdatePreview();
	GetToolManager()->PostInvalidation();
}

void UMeshWorldChannelStrokeTool::EndStroke()
{
	if (!Stroke.IsValid())
	{
		return;
	}
	// The last cursor move of the drag has not had its tick yet.
	ApplyPendingInput(true);
	Stroke->End();
	Stroke.Reset();
	PendingRays.Reset();
	Tracer.Reset();
	GetToolManager()->PostInvalidation();
}

void UMeshWorldChannelStrokeTool::CancelStroke()
{
	if (!Stroke.IsValid())
	{
		return;
	}
	Stroke->Cancel();
	Stroke.Reset();
	DabPlacer.Reset();
	Tracer.Reset();
	PendingRays.Reset();
	GetToolManager()->PostInvalidation();
}

#undef LOCTEXT_NAMESPACE
