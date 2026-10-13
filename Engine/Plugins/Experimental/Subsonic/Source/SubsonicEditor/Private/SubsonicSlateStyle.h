// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioWidgetsStyle.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "SWaveformLane.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/SlateTypes.h"
#include "Styling/StyleColors.h"


namespace UE::Subsonic::Editor
{
	// Registers the "SubsonicStyle" set on construction and unregisters it on destruction, so its
	// lifetime is the editor module's. Parented to the AudioWidgets style, so any key not set here
	// resolves through that set rather than rendering as a missing-brush placeholder.
	//
	// Two key prefixes: "SubsonicEditor.*" for toolbar, transport, and row iconography loaded from
	// Content/Editor/Slate/Icons; "SubsonicEventCollection.*" for the asset color and the generated
	// card and row brushes.
	class FSlateStyle final : public FSlateStyleSet
	{
	public:
		FSlateStyle()
			: FSlateStyleSet("SubsonicStyle")
		{
			SetParentStyleName(FAudioWidgetsStyle::Get().GetStyleSetName());

			SetContentRoot(FPaths::EnginePluginsDir() / TEXT("Experimental/Subsonic/Content/Editor/Slate"));
			SetCoreContentRoot(FPaths::EngineContentDir() / TEXT("Slate"));

			static const FVector2D Icon20(20.0f, 20.0f);
			static const FVector2D Icon40(40.0f, 40.0f);
			static const FVector2D Icon64(64.0f, 64.0f);

			// Subsonic Editor
			{
				Set("SubsonicEventCollection.Color", FColor(156, 0, 255));

				Set("SubsonicEditor.Play", new IMAGE_BRUSH_SVG(TEXT("Icons/play"), Icon40));
				Set("SubsonicEditor.Play.Small", new IMAGE_BRUSH_SVG(TEXT("Icons/play"), Icon20));
				Set("SubsonicEditor.Play.Thumbnail", new IMAGE_BRUSH_SVG(TEXT("Icons/play_thumbnail"), Icon64));
				Set("SubsonicEditor.Play.Thumbnail.Hovered", new IMAGE_BRUSH_SVG(TEXT("Icons/play_thumbnail_hover"), Icon64));

				Set("SubsonicEditor.Play.Active.Valid", new IMAGE_BRUSH_SVG(TEXT("Icons/play_active_valid"), Icon40));
				Set("SubsonicEditor.Play.Active.Warning", new IMAGE_BRUSH_SVG(TEXT("Icons/play_active_warning"), Icon40));
				Set("SubsonicEditor.Play.Inactive.Valid", new IMAGE_BRUSH_SVG(TEXT("Icons/play_inactive_valid"), Icon40));
				Set("SubsonicEditor.Play.Inactive.Warning", new IMAGE_BRUSH_SVG(TEXT("Icons/play_inactive_warning"), Icon40));
				Set("SubsonicEditor.Play.Error", new IMAGE_BRUSH_SVG(TEXT("Icons/play_error"), Icon40));

				Set("SubsonicEditor.Stop", new IMAGE_BRUSH_SVG(TEXT("Icons/stop"), Icon40));

				Set("SubsonicEditor.Stop.Disabled", new IMAGE_BRUSH_SVG(TEXT("Icons/stop_disabled"), Icon40));
				Set("SubsonicEditor.Stop.Active", new IMAGE_BRUSH_SVG(TEXT("Icons/stop_active"), Icon40));
				Set("SubsonicEditor.Stop.Inactive", new IMAGE_BRUSH_SVG(TEXT("Icons/stop_inactive"), Icon40));
				Set("SubsonicEditor.Stop.Thumbnail", new IMAGE_BRUSH_SVG(TEXT("Icons/stop_thumbnail"), Icon64));
				Set("SubsonicEditor.Stop.Thumbnail.Hovered", new IMAGE_BRUSH_SVG(TEXT("Icons/stop_thumbnail_hover"), Icon64));

				Set("SubsonicEditor.SubsonicEventCollection.Icon", new IMAGE_BRUSH_SVG(TEXT("Icons/subsoniceventcollection_icon"), Icon20));
				Set("SubsonicEditor.SubsonicEventCollection.Thumbnail", new IMAGE_BRUSH_SVG(TEXT("Icons/subsoniceventcollection_thumbnail"), Icon20));

				Set("SubsonicEditor.Audition.Small", new IMAGE_BRUSH_SVG(TEXT("Icons/audition_headphones"), Icon20));
				Set("SubsonicEditor.Alert.Triangle", new IMAGE_BRUSH_SVG(TEXT("Icons/alert_triangle"), Icon20));
				Set("SubsonicEditor.Arm.Small", new IMAGE_BRUSH_SVG(TEXT("Icons/arm"), Icon20));
				Set("SubsonicEditor.Sliders", new IMAGE_BRUSH_SVG(TEXT("Icons/sliders"), Icon20));
				Set("SubsonicEditor.Variables", new IMAGE_BRUSH_SVG(TEXT("Icons/variables"), Icon20));

				Set("SubsonicEditor.Color.Audition", FColor(0x4F, 0xC3, 0xF7));
				Set("SubsonicEditor.Color.Warning", FColor(0xFF, 0xB8, 0x00));

				// Play action inline card accents (mockup v1.9): a control's default colour, and the one it
				// takes once its value differs from the default. The waveform lane's colours live in
				// FWaveformLaneStyle.
				Set("SubsonicEditor.Color.Accent", FColor(0x4A, 0x90, 0xD9));
				Set("SubsonicEditor.Color.Edited", FColor(0xFF, 0xB8, 0x00));
			}

			// Card brushes, accent colors, and the shared event/parameter row style.
			{
				Set("SubsonicEventCollection.Card.Header", new FSlateRoundedBoxBrush(FStyleColors::Header, FVector4(5.0f, 5.0f, 0.0f, 0.0f)));
				Set("SubsonicEventCollection.Card.Header.Selected", new FSlateRoundedBoxBrush(FStyleColors::Primary, FVector4(5.0f, 5.0f, 0.0f, 0.0f)));
				Set("SubsonicEventCollection.Card", new FSlateRoundedBoxBrush(FStyleColors::Panel, 6.0f, FStyleColors::Header, 1.0f));
				Set("SubsonicEventCollection.Card.Selected", new FSlateRoundedBoxBrush(FStyleColors::Panel, 6.0f, FStyleColors::Primary, 2.0f));

				// Inherit the engine row style so unset brushes (focus selector, drop indicators) keep their
				// defaults instead of rendering as white boxes, overriding only the backgrounds.
				FTableRowStyle DataRowStyle = FAppStyle::Get().GetWidgetStyle<FTableRowStyle>("TableView.Row");
				DataRowStyle
					.SetSelectorFocusedBrush(FSlateNoResource())
					.SetEvenRowBackgroundBrush(FSlateRoundedBoxBrush(FStyleColors::Recessed, 6.0f))
					.SetOddRowBackgroundBrush(FSlateRoundedBoxBrush(FStyleColors::Recessed, 6.0f))
					.SetEvenRowBackgroundHoveredBrush(FSlateRoundedBoxBrush(FStyleColors::Hover, 6.0f))
					.SetOddRowBackgroundHoveredBrush(FSlateRoundedBoxBrush(FStyleColors::Hover, 6.0f))
					.SetActiveBrush(FSlateRoundedBoxBrush(FStyleColors::Primary, 6.0f))
					.SetActiveHoveredBrush(FSlateRoundedBoxBrush(FStyleColors::Primary, 6.0f))
					.SetInactiveBrush(FSlateRoundedBoxBrush(FStyleColors::Primary, 6.0f))
					.SetInactiveHoveredBrush(FSlateRoundedBoxBrush(FStyleColors::Primary, 6.0f))
					.SetTextColor(FStyleColors::Foreground)
					.SetSelectedTextColor(FStyleColors::White);
				Set("SubsonicEventCollection.DataRow", DataRowStyle);
			}

			// Play action inline card (mockup v1.9): the card body sits directly under an action
			// row's header, so its top corners stay square where the two meet. FSlateRoundedBoxBrush
			// strokes its outline uniformly; there is no per-edge width, so the mock's top-only
			// divider approximates to all four edges.
			{
				Set("SubsonicEventCollection.Card.Body", new FSlateRoundedBoxBrush(FLinearColor(FColor(0x15, 0x15, 0x15)), FVector4(0.0f, 0.0f, 6.0f, 6.0f), FLinearColor(FColor(0x33, 0x33, 0x33)), 1.0f));
				Set("SubsonicEventCollection.SlotCard", new FSlateRoundedBoxBrush(FLinearColor(FColor(0x1C, 0x1C, 0x1C)), 5.0f, FLinearColor(FColor(0x33, 0x33, 0x33)), 1.0f));
				Set("SubsonicEventCollection.SlotCard.DragOver", new FSlateRoundedBoxBrush(FLinearColor(FColor(0x1C, 0x1C, 0x1C)), 5.0f, FStyleColors::Primary, 2.0f));
				Set("SubsonicEventCollection.DropZone.DropTarget", new FSlateRoundedBoxBrush(FLinearColor(FColor(0x4A, 0x90, 0xD9, 0x1A)), 5.0f));
				Set("SubsonicEventCollection.DropZone.Outline", FColor(0x3A, 0x3A, 0x3A));

				Set("SubsonicEditor.WaveformLane", FWaveformLaneStyle());
			}

			FSlateStyleRegistry::RegisterSlateStyle(*this);
		}

		~FSlateStyle()
		{
			FSlateStyleRegistry::UnRegisterSlateStyle(*this);
		}
	};
} // namespace UE::Subsonic::Editor
