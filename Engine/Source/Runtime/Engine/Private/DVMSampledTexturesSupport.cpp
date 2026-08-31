// Copyright Epic Games, Inc. All Rights Reserved.

#include "DVMSampledTexturesSupport.h"

#if WITH_DEBUG_VIEW_MODES

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Canvas.h"
#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "Debug/DebugDrawService.h"
#include "HAL/IConsoleManager.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/ScopeLock.h"
#include "Engine/Texture.h"
#include "TextureResource.h"

FDVMSampledTexturesResult& FDVMSampledTexturesResult::Get()
{
	static FDVMSampledTexturesResult Singleton;
	return Singleton;
}

void FDVMSampledTexturesResult::Publish(FDVMSampledTexturesSnapshot&& InSnapshot)
{
	InSnapshot.PublishTimeSeconds = FPlatformTime::Seconds();
	FScopeLock Lock(&Cs);
	Snapshot = MoveTemp(InSnapshot);
}

FDVMSampledTexturesSnapshot FDVMSampledTexturesResult::GetSnapshot() const
{
	FScopeLock Lock(&Cs);
	return Snapshot;
}

/**
 * Draws the reticle and the texture list. Registered with UDebugDrawService under the
 * SampledTextures show-flag name, so it is invoked only in viewports (game or editor)
 * where that flag is enabled -- no manual register/unregister needed.
 */
static void DrawSampledTexturesOverlay(UCanvas* Canvas, APlayerController* /*PC*/)
{
	if (!Canvas)
	{
		return;
	}

	// Center reticle.
	const float CenterX = Canvas->SizeX * 0.5f;
	const float CenterY = Canvas->SizeY * 0.5f;
	const float ReticleHalf = 8.0f;
	{
		FCanvasLineItem HLine(FVector2D(CenterX - ReticleHalf, CenterY), FVector2D(CenterX + ReticleHalf, CenterY));
		HLine.SetColor(FLinearColor::Yellow);
		Canvas->DrawItem(HLine);

		FCanvasLineItem VLine(FVector2D(CenterX, CenterY - ReticleHalf), FVector2D(CenterX, CenterY + ReticleHalf));
		VLine.SetColor(FLinearColor::Yellow);
		Canvas->DrawItem(VLine);
	}

	const FDVMSampledTexturesSnapshot Snapshot = FDVMSampledTexturesResult::Get().GetSnapshot();

	UFont* Font = GEngine ? GEngine->GetSmallFont() : nullptr;
	if (!Font)
	{
		return;
	}

	// Collect the lines first so a background panel can be sized to fit before any text is drawn.
	struct FOverlayLine
	{
		FString			Text;
		FLinearColor	Color;
	};
	TArray<FOverlayLine, TInlineAllocator<32>> OverlayLines;

	OverlayLines.Add({ TEXT("Sampled Textures"), FLinearColor(1.0f, 0.85f, 0.2f) });

	// Stale snapshots (from a previous activation) are treated as no-data.
	const bool bFresh = (FPlatformTime::Seconds() - Snapshot.PublishTimeSeconds) < 2.0;
	if (!bFresh || Snapshot.MaterialName.IsNone())
	{
		OverlayLines.Add({ TEXT("  (aim at a non-Nanite opaque mesh)"), FLinearColor::Gray });
	}
	else
	{
		OverlayLines.Add({ FString::Printf(TEXT("Material: %s"), *Snapshot.MaterialName.ToString()), FLinearColor(0.6f, 0.9f, 1.0f) });

		if (Snapshot.Lines.Num() == 0)
		{
			OverlayLines.Add({ TEXT("  (no streamable textures sampled at this pixel)"), FLinearColor::Gray });
		}

		for (const FDVMSampleTexturesTexEntry& Entry : Snapshot.Lines)
		{
			const UTexture* Texture = Entry.Texture.Get();
			if (!Texture)
			{
				continue;
			}

			const FName TextureName = Texture->GetFName();
			const bool bVirtual = Texture->VirtualTextureStreaming;

			int32 SizeX = 0;
			int32 SizeY = 0;
			if (const FTextureResource* Resource = Texture->GetResource())
			{
				SizeX = Resource->GetSizeX();
				SizeY = Resource->GetSizeY();
			}

			int32 NumMips = 0;
			int32 NumResidentMips = 0;
			if (Texture->IsStreamable())
			{
				const FStreamableRenderResourceState State = Texture->GetStreamableResourceState();
				NumMips = State.MaxNumLODs;
				NumResidentMips = State.NumResidentLODs;
			}
			
			const FLinearColor Color = FLinearColor::White;
			OverlayLines.Add({
				FString::Printf(TEXT("%s  %dx%d  mips %d/%d%s"),
				*TextureName.ToString(), SizeX, SizeY,
				NumResidentMips, NumMips,
				bVirtual ? TEXT("  [VT]") : TEXT("")), Color });
		}
	}

	const float PosX = 24.0f;
	const float PosY = 96.0f;
	const float LineHeight = 16.0f;

	// Translucent dark panel behind the text so it stays readable over bright scenes/sky.
	{
		float MaxTextWidth = 0.0f;
		for (const FOverlayLine& Line : OverlayLines)
		{
			float TextWidth = 0.0f;
			float TextHeight = 0.0f;
			Canvas->TextSize(Font, Line.Text, TextWidth, TextHeight);
			MaxTextWidth = FMath::Max(MaxTextWidth, TextWidth);
		}

		const float Padding = 6.0f;
		FCanvasTileItem Panel(
			FVector2D(PosX - Padding, PosY - Padding),
			FVector2D(MaxTextWidth + 2.0f * Padding, OverlayLines.Num() * LineHeight + 2.0f * Padding),
			FLinearColor(0.0f, 0.0f, 0.0f, 0.7f));
		Panel.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(Panel);
	}

	float DrawY = PosY;
	for (const FOverlayLine& Line : OverlayLines)
	{
		Canvas->SetDrawColor(Line.Color.ToFColor(true));
		Canvas->DrawText(Font, Line.Text, PosX, DrawY);
		DrawY += LineHeight;
	}
}

// Register the overlay once at engine init; UDebugDrawService gates it on the show flag per viewport.
static FDelayedAutoRegisterHelper GRegisterSampledTexturesOverlay(
	EDelayedRegisterRunPhase::EndOfEngineInit,
	[]
	{
		UDebugDrawService::Register(TEXT("SampledTextures"), FDebugDrawDelegate::CreateStatic(&DrawSampledTexturesOverlay));
	});

#endif // WITH_DEBUG_VIEW_MODES
