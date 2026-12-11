// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TattooBuilder/Widgets/SCharacterTattooBuilderGallery.h"

#include "AssetRegistry/AssetData.h"
#include "Engine/StreamableManager.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "PropertyCustomizationHelpers.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "TextureCompiler.h"
#include "TattooBuilder/CharacterTattooBuilderArtworkDragDrop.h"
#include "TattooBuilder/CharacterTattooBuilderCommands.h"
#include "TattooBuilder/CharacterTattooBuilderViewModel.h"
#include "TattooBuilder/Thumbnails/CharacterTattooBuilderThumbnailCache.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

#define LOCTEXT_NAMESPACE "SCharacterTattooBuilderGallery"

namespace UE::CharacterEditToolsEditor::Tattoo::GalleryPrivate
{
	/** Fixed tile size; the thumbnail is scaled to fit inside it. */
	static constexpr float TileWidth = 82.f;
	static constexpr float TileHeight = 76.f;
	/** Thumbnails made per tick while the gallery is open. */
	static constexpr int32 ThumbnailsPerTick = 4;
	/** Default UV width of project textures (preset default, 0.15). */
	static constexpr double DefaultTextureUVWidth = 0.15;

	static FStreamableManager& GetStreamableManager()
	{
		static FStreamableManager Manager;
		return Manager;
	}

	static bool Matches(const FString& InFilter, const FText& InName, const FText& InTag, const FString& InAssetName)
	{
		return InFilter.IsEmpty()
			|| InName.ToString().Contains(InFilter, ESearchCase::IgnoreCase)
			|| InTag.ToString().Contains(InFilter, ESearchCase::IgnoreCase)
			|| InAssetName.Contains(InFilter, ESearchCase::IgnoreCase);
	}

	/**
	 * One library tile: checkerboard thumbnail (scale-to-fit in a fixed box), name and badge. Click / Accept key (Enter, Space) activates;
	 * a drag with Input.SelectButton starts the artwork drag op. Highlighted while armed.
	 */
	class STile : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(STile) {}
			SLATE_ARGUMENT(TSharedPtr<FCharacterTattooBuilderViewModel>, ViewModel)
			SLATE_ARGUMENT(const FSlateBrush*, Brush)
			SLATE_ARGUMENT(FText, Name)
			SLATE_ARGUMENT(FText, Badge)
			SLATE_EVENT(FSimpleDelegate, OnActivated)
			SLATE_ATTRIBUTE(bool, IsHighlighted)
			/** The artwork to drag (null = no drag). */
			SLATE_ARGUMENT(TFunction<UTexture2D*()>, GetDragArtwork)
			SLATE_ARGUMENT(FName, PresetId)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			ViewModel = InArgs._ViewModel;
			OnActivated = InArgs._OnActivated;
			GetDragArtwork = InArgs._GetDragArtwork;
			PresetId = InArgs._PresetId;
			IsHighlighted = InArgs._IsHighlighted;
			const FSlateFontInfo SmallFont = FAppStyle::GetFontStyle(TEXT("SmallFont"));

			ChildSlot
			[
				SNew(SBorder)
				.Padding(2.f)
				.BorderImage(FAppStyle::GetBrush(TEXT("WhiteBrush")))
				.BorderBackgroundColor_Lambda([this]()
					{
						if (IsHighlighted.Get(false))
						{
							return FSlateColor(FStyleColors::Select);
						}
						return IsHovered() ? FSlateColor(FStyleColors::Hover) : FSlateColor(FStyleColors::Transparent);
					})
				[
					SNew(SBox).WidthOverride(TileWidth)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()
						[
							SNew(SBox).WidthOverride(TileWidth).HeightOverride(TileHeight)
							[
								SNew(SBorder).Padding(3.f).BorderImage(FAppStyle::GetBrush(TEXT("Checkerboard")))
								[
									SNew(SScaleBox).Stretch(EStretch::ScaleToFit)
									[
										SNew(SImage).Image(InArgs._Brush)
									]
								]
							]
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(2.f, 3.f, 2.f, 0.f)
						[
							SNew(STextBlock).Text(InArgs._Name).Font(SmallFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(2.f, 0.f)
						[
							SNew(STextBlock).Text(InArgs._Badge).Font(SmallFont).ColorAndOpacity(FSlateColor::UseSubduedForeground())
						]
					]
				]
			];
		}

		virtual bool SupportsKeyboardFocus() const override
		{
			return true;
		}

		virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
		{
			const FKey SelectButton = ViewModel.IsValid() ? ViewModel->GetInputSettings().SelectButton : FKey();
			if (!SelectButton.IsValid() || MouseEvent.GetEffectingButton() != SelectButton)
			{
				return FReply::Unhandled();
			}
			bPressed = true;
			return FReply::Handled().DetectDrag(SharedThis(this), SelectButton).CaptureMouse(SharedThis(this)).SetUserFocus(SharedThis(this), EFocusCause::Mouse);
		}

		virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
		{
			const FKey SelectButton = ViewModel.IsValid() ? ViewModel->GetInputSettings().SelectButton : FKey();
			if (!bPressed || MouseEvent.GetEffectingButton() != SelectButton)
			{
				return FReply::Unhandled();
			}
			bPressed = false;
			if (MyGeometry.IsUnderLocation(MouseEvent.GetScreenSpacePosition()))
			{
				OnActivated.ExecuteIfBound();
			}
			return FReply::Handled().ReleaseMouseCapture();
		}

		virtual FReply OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
		{
			bPressed = false;
			UTexture2D* Artwork = GetDragArtwork ? GetDragArtwork() : nullptr;
			if (!Artwork || !ViewModel.IsValid() || ViewModel->IsDragging())
			{
				return FReply::Unhandled();
			}
			return FReply::Handled().BeginDragDrop(UE::CharacterEditToolsEditor::Tattoo::FArtworkDragDropOp::New(Artwork, PresetId, ViewModel.ToSharedRef()));
		}

		virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override
		{
			// Enter / Space through Slate's navigation config (the user's Accept keys), not literal keys.
			if (!InKeyEvent.IsRepeat() && FSlateApplication::Get().GetNavigationActionFromKey(InKeyEvent) == EUINavigationAction::Accept)
			{
				OnActivated.ExecuteIfBound();
				return FReply::Handled();
			}
			return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
		}

	private:
		TSharedPtr<FCharacterTattooBuilderViewModel> ViewModel;
		FSimpleDelegate OnActivated;
		TFunction<UTexture2D*()> GetDragArtwork;
		FName PresetId;
		TAttribute<bool> IsHighlighted;
		bool bPressed = false;
	};
}

void SCharacterTattooBuilderGallery::Construct(const FArguments& InArgs)
{
	Model = InArgs._Model;
	ViewModel = InArgs._ViewModel;
	check(ViewModel.IsValid());
	ThumbnailCache = MakeShared<FCharacterTattooBuilderThumbnailCache>();

	const FSlateFontInfo SmallFont = FAppStyle::GetFontStyle(TEXT("SmallFont"));

	ChildSlot
	[
		SAssignNew(ExpandableArea, SExpandableArea)
		.InitiallyCollapsed(false)
		.BorderImage(FAppStyle::GetBrush(TEXT("NoBorder")))
		.HeaderPadding(FMargin(4.f, 2.f))
		.Padding(0.f)
		.HeaderContent()
		[
			SNew(STextBlock).Font(FAppStyle::GetFontStyle(TEXT("NormalFontBold"))).Text(LOCTEXT("TattooLibrary", "Tattoo Library"))
		]
		.BodyContent()
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(4.f, 0.f, 4.f, 2.f)
			[
				SNew(STextBlock).Font(SmallFont).ColorAndOpacity(FSlateColor::UseSubduedForeground()).Text(LOCTEXT("ChoosePlacement", "Choose how to place a tattoo"))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(4.f, 2.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.f).Padding(0.f, 0.f, 2.f, 0.f)
				[
					MakePlacementCard(static_cast<int32>(FCharacterTattooBuilderViewModel::EPlacementMode::UV), LOCTEXT("UVCard", "UV (2D) Placement"),
						LOCTEXT("UVCardText", "Drag a decal onto the UV map or body. Click a decal to add it to the UV map."),
						LOCTEXT("UVCardTip", "Click a decal to add it at the centre of the UV map, or drag it onto the UV map or the body."))
				]
				+ SHorizontalBox::Slot().FillWidth(1.f).Padding(2.f, 0.f, 0.f, 0.f)
				[
					MakePlacementCard(static_cast<int32>(FCharacterTattooBuilderViewModel::EPlacementMode::Viewport), LOCTEXT("ViewportCard", "Viewport (3D) Placement"),
						LOCTEXT("ViewportCardText", "Place a decal directly on the face or body. Resize and rotate it in the viewport."),
						GetViewportCardToolTip())
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(4.f, 2.f)
			[
				SNew(SSearchBox)
				.HintText(LOCTEXT("SearchHint", "Search decals"))
				.OnTextChanged_Lambda([this](const FText& InText)
					{
						SetFilterText(InText.ToString());
					})
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(4.f, 2.f)
			[
				SAssignNew(Folders, SVerticalBox)
			]
			// Project texture (asset picker).
			+ SVerticalBox::Slot().AutoHeight().Padding(4.f, 6.f, 4.f, 2.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
				[
					SNew(STextBlock).Text(LOCTEXT("UseProjectTexture", "Use project texture…"))
				]
				+ SHorizontalBox::Slot().FillWidth(1.f)
				[
					SNew(SObjectPropertyEntryBox)
					.AllowedClass(UTexture2D::StaticClass())
					.AllowClear(false)
					.DisplayThumbnail(false)
					.ObjectPath(FString())
					.ToolTipText(LOCTEXT("UseProjectTextureTip", "Pick a project texture to add as a UV layer at the centre of the active surface"))
					.OnObjectChanged(this, &SCharacterTattooBuilderGallery::HandleAssetPicked)
				]
			]
		]
	];

	Rebuild();
}

SCharacterTattooBuilderGallery::~SCharacterTattooBuilderGallery()
{
	if (ViewModel.IsValid())
	{
		ViewModel->OnPlacementChanged().RemoveAll(this);
	}
	for (const TSharedPtr<FStreamableHandle>& Handle : ThumbnailLoads)
	{
		if (Handle.IsValid())
		{
			Handle->CancelHandle();
		}
	}
}

TSharedPtr<SExpandableArea> SCharacterTattooBuilderGallery::GetExpandableArea() const
{
	return ExpandableArea;
}

FText SCharacterTattooBuilderGallery::GetViewportCardToolTip() const
{
	const FCharacterTattooBuilderCommands& Commands = FCharacterTattooBuilderCommands::Get();
	auto Chord = [](const TSharedPtr<FUICommandInfo>& InCommand)
		{
			return InCommand.IsValid() ? InCommand->GetInputText() : FText::GetEmpty();
		};
	return FText::Format(LOCTEXT("ViewportCardTip",
		"Choose a decal and click exposed face or body skin. Tattoos can stay on either region or cross the neck. Drag to move; {0}/{1} resize, {2}/{3} rotate and {4}/{5}/{6}/{7} nudge."),
		Chord(Commands.GrowLayer), Chord(Commands.ShrinkLayer), Chord(Commands.RotateLayerLeft), Chord(Commands.RotateLayerRight), Chord(Commands.MoveLayerUp),
		Chord(Commands.MoveLayerDown), Chord(Commands.MoveLayerLeft), Chord(Commands.MoveLayerRight));
}

TSharedRef<SWidget> SCharacterTattooBuilderGallery::MakePlacementCard(int32 InMode, const FText& InTitle, const FText& InDescription, const FText& InToolTip) const
{
	using EPlacementMode = FCharacterTattooBuilderViewModel::EPlacementMode;
	const EPlacementMode Mode = static_cast<EPlacementMode>(InMode);
	const FSlateFontInfo SmallFont = FAppStyle::GetFontStyle(TEXT("SmallFont"));
	return SNew(SCheckBox)
		.Style(FAppStyle::Get(), TEXT("ToggleButtonCheckbox"))
		.ToolTipText(InToolTip)
		.IsChecked_Lambda([this, Mode]()
			{
				return ViewModel->GetPlacementMode() == Mode ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			})
		.OnCheckStateChanged_Lambda([this, Mode](ECheckBoxState)
			{
				ViewModel->SetPlacementMode(Mode);
			})
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(4.f, 3.f, 4.f, 0.f)
			[
				SNew(STextBlock).Font(FAppStyle::GetFontStyle(TEXT("NormalFontBold"))).AutoWrapText(true).Text(InTitle)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(4.f, 0.f)
			[
				SNew(STextBlock)
				.Font(SmallFont)
				.Text(LOCTEXT("SelectedBadge", "Selected"))
				.Visibility_Lambda([this, Mode]()
					{
						return ViewModel->GetPlacementMode() == Mode ? EVisibility::Visible : EVisibility::Hidden;
					})
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(4.f, 2.f, 4.f, 4.f)
			[
				SNew(STextBlock).Font(SmallFont).AutoWrapText(true).ColorAndOpacity(FSlateColor::UseSubduedForeground()).Text(InDescription)
			]
		];
}

// ---------------- Actions ----------------

FGuid SCharacterTattooBuilderGallery::ActivatePreset(FName InPreset)
{
	UCharacterEditTattooBuilderTool* Tool = Model.Get();
	if (!Tool)
	{
		return FGuid();
	}
	if (ViewModel->GetPlacementMode() == FCharacterTattooBuilderViewModel::EPlacementMode::Viewport)
	{
		UTexture2D* Artwork = LoadPresetArtwork(InPreset);
		ViewModel->SetArmedArtwork(Artwork, Artwork ? InPreset : NAME_None);
		ViewModel->ReportError(Artwork ? FText::GetEmpty() : FText::Format(LOCTEXT("PresetMissing", "The artwork of preset '{0}' can't be loaded."), FText::FromName(InPreset)));
		return FGuid();
	}
	FText Error;
	const FGuid Layer = Tool->AddPresetLayer(InPreset, Tool->GetActiveSurface(), FVector2D(0.5, 0.5), Error);
	ViewModel->ReportError(Layer.IsValid() ? FText::GetEmpty() : Error);
	ViewModel->SyncFromModel();
	return Layer;
}

FGuid SCharacterTattooBuilderGallery::AddTexture(UTexture2D* InTexture)
{
	UCharacterEditTattooBuilderTool* Tool = Model.Get();
	if (!Tool || !InTexture)
	{
		return FGuid();
	}
	FCharacterTattooBuilderUVPlacement Placement;
	Placement.Surface = Tool->GetActiveSurface();
	Placement.Center = FVector2D(0.5, 0.5);
	// Width .15; the tool sets the height from the artwork's aspect (source size first: the platform data reports the placeholder's
	// size while the texture compiles).
	const double UVWidth = UE::CharacterEditToolsEditor::Tattoo::GalleryPrivate::DefaultTextureUVWidth;
	Placement.Size = FVector2D(UVWidth, UVWidth);
	FText Error;
	const bool bMatchTextureAspect = true;
	const FGuid Layer = Tool->AddUVLayer(InTexture, Placement, bMatchTextureAspect, Error);
	ViewModel->ReportError(Layer.IsValid() ? FText::GetEmpty() : Error);
	ViewModel->SyncFromModel();
	return Layer;
}

void SCharacterTattooBuilderGallery::HandleAssetPicked(const FAssetData& InAsset)
{
	AddTexture(Cast<UTexture2D>(InAsset.GetAsset()));
}

UTexture2D* SCharacterTattooBuilderGallery::LoadPresetArtwork(FName InPreset) const
{
	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	const UCharacterTattooBuilderConfig* Config = Tool ? Tool->GetConfig() : nullptr;
	const FCharacterTattooBuilderPreset* Preset = Config ? Config->FindPreset(InPreset) : nullptr;
	return Preset ? Preset->Texture.LoadSynchronous() : nullptr;
}

void SCharacterTattooBuilderGallery::SetFilterText(const FString& InFilter)
{
	if (Filter != InFilter)
	{
		Filter = InFilter;
		RequestRebuild();
	}
}

const TArray<FName>& SCharacterTattooBuilderGallery::GetVisiblePresets() const
{
	return VisiblePresets;
}

const TArray<FText>& SCharacterTattooBuilderGallery::GetFolderHeaders() const
{
	return FolderHeaders;
}

int32 SCharacterTattooBuilderGallery::GetRebuildCount() const
{
	return RebuildCount;
}

FCharacterTattooBuilderThumbnailCache& SCharacterTattooBuilderGallery::GetThumbnailCache() const
{
	return *ThumbnailCache;
}

// ---------------- Tiles, brushes, thumbnails ----------------

TSharedPtr<SWidget> SCharacterTattooBuilderGallery::FindPresetTile(FName InPreset) const
{
	const TArray<TWeakPtr<SWidget>>* Tiles = PresetTiles.Find(InPreset);
	if (!Tiles)
	{
		return nullptr;
	}
	for (const TWeakPtr<SWidget>& WeakTile : *Tiles)
	{
		if (const TSharedPtr<SWidget> Tile = WeakTile.Pin())
		{
			return Tile;
		}
	}
	return nullptr;
}

FSlateBrush& SCharacterTattooBuilderGallery::FindOrAddBrush(FName InPreset)
{
	if (TSharedRef<FSlateBrush>* Existing = Brushes.Find(InPreset))
	{
		return Existing->Get();
	}
	FSlateBrush& Brush = Brushes.Add(InPreset, MakeShared<FSlateBrush>()).Get();
	Brush.DrawAs = ESlateBrushDrawType::NoDrawType;
	Brush.ImageSize = FVector2f(FCharacterTattooBuilderThumbnailCache::DefaultSize, FCharacterTattooBuilderThumbnailCache::DefaultSize);
	return Brush;
}

void SCharacterTattooBuilderGallery::SetBrushTexture(FName InPreset, UTexture* InTexture, bool bInRetainTexture)
{
	FSlateBrush& Brush = FindOrAddBrush(InPreset);
	if (!InTexture)
	{
		ClearBrushTexture(InPreset);
		return;
	}
	if (bInRetainTexture)
	{
		BrushTextures.Add(InPreset, TStrongObjectPtr<UTexture>(InTexture));
		CachedThumbnailArtworks.Remove(InPreset);
	}
	else
	{
		BrushTextures.Remove(InPreset);
	}
	Brush.SetResourceObject(InTexture);
	Brush.DrawAs = ESlateBrushDrawType::Image;
	// The brush size is the thumbnail size, never the full artwork's; the scale box fits it into the tile.
	const float Width = FMath::Max(1.f, InTexture->GetSurfaceWidth());
	const float Height = FMath::Max(1.f, InTexture->GetSurfaceHeight());
	const float Fit = float(FCharacterTattooBuilderThumbnailCache::DefaultSize) / FMath::Max(Width, Height);
	Brush.ImageSize = FVector2f(Width * Fit, Height * Fit);
	const TArray<TWeakPtr<SWidget>>* Tiles = PresetTiles.Find(InPreset);
	if (Tiles)
	{
		for (const TWeakPtr<SWidget>& WeakTile : *Tiles)
		{
			if (const TSharedPtr<SWidget> Tile = WeakTile.Pin())
			{
				Tile->Invalidate(EInvalidateWidgetReason::Paint);
			}
		}
	}
}

void SCharacterTattooBuilderGallery::ClearBrushTexture(FName InPreset)
{
	BrushTextures.Remove(InPreset);
	CachedThumbnailArtworks.Remove(InPreset);
	FSlateBrush& Brush = FindOrAddBrush(InPreset);
	Brush.SetResourceObject(nullptr);
	Brush.DrawAs = ESlateBrushDrawType::NoDrawType;
	Brush.ImageSize = FVector2f(FCharacterTattooBuilderThumbnailCache::DefaultSize, FCharacterTattooBuilderThumbnailCache::DefaultSize);
	const TArray<TWeakPtr<SWidget>>* Tiles = PresetTiles.Find(InPreset);
	if (Tiles)
	{
		for (const TWeakPtr<SWidget>& WeakTile : *Tiles)
		{
			if (const TSharedPtr<SWidget> Tile = WeakTile.Pin())
			{
				Tile->Invalidate(EInvalidateWidgetReason::Paint);
			}
		}
	}
}

void SCharacterTattooBuilderGallery::PruneCachedThumbnails()
{
	TArray<FName> EvictedPresets;
	for (const TPair<FName, TWeakObjectPtr<UTexture2D>>& Pair : CachedThumbnailArtworks)
	{
		const UTexture2D* Artwork = Pair.Value.Get();
		if (!Artwork || !ThumbnailCache->Contains(Artwork))
		{
			EvictedPresets.Add(Pair.Key);
		}
	}
	// Forget the request too, so the next brush request re-queues the thumbnail (including the artwork fallback of a preset whose
	// authored thumbnail failed to load).
	for (const FName Preset : EvictedPresets)
	{
		ClearBrushTexture(Preset);
		RequestedThumbnails.Remove(Preset);
	}
}

const FSlateBrush* SCharacterTattooBuilderGallery::GetPresetBrush(FName InPreset)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::GalleryPrivate;
	FSlateBrush& Brush = FindOrAddBrush(InPreset);
	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	const UCharacterTattooBuilderConfig* Config = Tool ? Tool->GetConfig() : nullptr;
	const FCharacterTattooBuilderPreset* Preset = Config ? Config->FindPreset(InPreset) : nullptr;
	if (!Preset)
	{
		return &Brush;
	}
	if (RequestedThumbnails.Contains(InPreset))
	{
		if (Preset->Thumbnail.IsNull() && !PendingThumbnails.Contains(InPreset))
		{
			UTexture2D* Artwork = Preset->Texture.Get();
			if (Artwork && !ThumbnailCache->IsThumbnailCurrent(Artwork))
			{
				RequestedThumbnails.Remove(InPreset);
				ClearBrushTexture(InPreset);
			}
		}
		if (RequestedThumbnails.Contains(InPreset))
		{
			return &Brush;
		}
	}
	RequestedThumbnails.Add(InPreset);

	if (Preset->Thumbnail.IsNull())
	{
		PendingThumbnails.Add(InPreset);
		return &Brush;
	}
	// Authored thumbnail (small asset): async load, the tile shows the checkerboard until it lands.
	if (UTexture2D* Loaded = Preset->Thumbnail.Get())
	{
		SetBrushTexture(InPreset, Loaded, true);
		return &Brush;
	}
	const TWeakPtr<SCharacterTattooBuilderGallery> WeakThis = StaticCastSharedRef<SCharacterTattooBuilderGallery>(AsShared());
	const FSoftObjectPath Path = Preset->Thumbnail.ToSoftObjectPath();
	ThumbnailLoads.Add(GetStreamableManager().RequestAsyncLoad(Path, [WeakThis, InPreset, Path]()
		{
			if (const TSharedPtr<SCharacterTattooBuilderGallery> Pinned = WeakThis.Pin())
			{
				if (UTexture* Thumbnail = Cast<UTexture>(Path.ResolveObject()))
				{
					Pinned->SetBrushTexture(InPreset, Thumbnail, true);
				}
				else
				{
					Pinned->PendingThumbnails.AddUnique(InPreset);
				}
			}
		}));
	return &Brush;
}

void SCharacterTattooBuilderGallery::ProcessThumbnails(int32 InMaxCount)
{
	int32 Done = 0;
	const int32 ProcessLimit = FMath::Min(InMaxCount, PendingThumbnails.Num());
	while (!PendingThumbnails.IsEmpty() && Done < ProcessLimit)
	{
		const FName Preset = PendingThumbnails[0];
		PendingThumbnails.RemoveAt(0);
		if (UTexture2D* Artwork = LoadPresetArtwork(Preset))
		{
			if (Artwork->IsCompiling())
			{
				PendingThumbnails.AddUnique(Preset);
			}
			else if (UTexture* Thumbnail = ThumbnailCache->Get(Artwork))
			{
				SetBrushTexture(Preset, Thumbnail, false);
				CachedThumbnailArtworks.Add(Preset, Artwork);
				PruneCachedThumbnails();
			}
			else if (ThumbnailCache->ShouldRetry(Artwork))
			{
				PendingThumbnails.AddUnique(Preset);
			}
		}
		++Done;
	}
}

void SCharacterTattooBuilderGallery::FlushThumbnails()
{
	// The tick path defers artwork that is still compiling; a flush must not, so finish those builds first.
	TArray<UTexture*> CompilingArtworks;
	for (const FName Preset : PendingThumbnails)
	{
		UTexture2D* Artwork = LoadPresetArtwork(Preset);
		if (Artwork && Artwork->IsCompiling())
		{
			CompilingArtworks.Add(Artwork);
		}
	}
	if (!CompilingArtworks.IsEmpty())
	{
		FTextureCompilingManager::Get().FinishCompilation(CompilingArtworks);
	}
	ProcessThumbnails(MAX_int32);
	for (const TSharedPtr<FStreamableHandle>& Handle : ThumbnailLoads)
	{
		if (Handle.IsValid())
		{
			Handle->WaitUntilComplete();
		}
	}
	ThumbnailLoads.Reset();
}

TSharedRef<SWidget> SCharacterTattooBuilderGallery::MakeTile(FName InPresetId, const FText& InName, const FText& InBadge, const FSlateBrush* InBrush)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::GalleryPrivate;
	const TWeakPtr<SCharacterTattooBuilderGallery> WeakThis = StaticCastSharedRef<SCharacterTattooBuilderGallery>(AsShared());

	return SNew(STile)
		.ViewModel(ViewModel)
		.Brush(InBrush)
		.Name(InName)
		.Badge(InBadge)
		.PresetId(InPresetId)
		.ToolTipText(FText::Format(LOCTEXT("TileTip", "{0} — {1}. Click to add, or drag onto the body or UV map."), InName, InBadge))
		.IsEnabled_Lambda([this]()
			{
				return !ViewModel->IsDragging();
			})
		.IsHighlighted_Lambda([this, InPresetId]()
			{
				return ViewModel->GetPlacementMode() == FCharacterTattooBuilderViewModel::EPlacementMode::Viewport
					&& ViewModel->GetArmedArtwork() != nullptr
					&& ViewModel->GetArmedPreset() == InPresetId;
			})
		.OnActivated_Lambda([this, InPresetId]()
			{
				ActivatePreset(InPresetId);
			})
		.GetDragArtwork([WeakThis, InPresetId]() -> UTexture2D*
			{
				const TSharedPtr<SCharacterTattooBuilderGallery> Pinned = WeakThis.Pin();
				return Pinned.IsValid() ? Pinned->LoadPresetArtwork(InPresetId) : nullptr;
			});
}

bool SCharacterTattooBuilderGallery::IsGalleryDragActive() const
{
	if (ViewModel->IsDragging())
	{
		return true;
	}
	if (!FSlateApplication::IsInitialized() || !FSlateApplication::Get().IsDragDropping())
	{
		return false;
	}
	const TSharedPtr<FDragDropOperation> Operation = FSlateApplication::Get().GetDragDroppingContent();
	return Operation.IsValid() && Operation->IsOfType<UE::CharacterEditToolsEditor::Tattoo::FArtworkDragDropOp>();
}

void SCharacterTattooBuilderGallery::RequestRebuild()
{
	// Never during a drag: the dragged tile would be destroyed under the cursor.
	if (IsGalleryDragActive())
	{
		bRebuildPending = true;
		return;
	}
	Rebuild();
}

void SCharacterTattooBuilderGallery::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	if (bRebuildPending && !IsGalleryDragActive())
	{
		Rebuild();
	}
	ProcessThumbnails(UE::CharacterEditToolsEditor::Tattoo::GalleryPrivate::ThumbnailsPerTick);
}

void SCharacterTattooBuilderGallery::Rebuild()
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::GalleryPrivate;
	bRebuildPending = false;
	if (!Folders.IsValid())
	{
		return;
	}
	++RebuildCount;
	Folders->ClearChildren();
	VisiblePresets.Reset();
	FolderHeaders.Reset();
	PresetTiles.Reset();

	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	if (!Tool)
	{
		return;
	}
	const FSlateFontInfo SmallFont = FAppStyle::GetFontStyle(TEXT("SmallFont"));
	const TArray<FCharacterTattooBuilderPreset> AllPresets = Tool->GetPresets(NAME_None);

	// One folder per tag: config tags in order; tags the config doesn't list follow under their raw name, then presets without a tag
	// (key None). A preset shows in the folder of each of its tags.
	TArray<TPair<FName, FText>> Tags;
	for (const FCharacterTattooBuilderTag& ConfigTag : Tool->GetTags())
	{
		Tags.Emplace(ConfigTag.Name, ConfigTag.DisplayName.IsEmpty() ? FText::FromName(ConfigTag.Name) : ConfigTag.DisplayName);
	}
	auto HasTag = [&Tags](FName InTag)
		{
			return Tags.ContainsByPredicate([InTag](const TPair<FName, FText>& InPair)
				{
					return InPair.Key == InTag;
				});
		};
	bool bHasUntagged = false;
	for (const FCharacterTattooBuilderPreset& Preset : AllPresets)
	{
		bHasUntagged |= Preset.Tags.IsEmpty();
		for (const FName PresetTag : Preset.Tags)
		{
			if (!HasTag(PresetTag))
			{
				Tags.Emplace(PresetTag, FText::FromName(PresetTag));
			}
		}
	}
	if (bHasUntagged)
	{
		Tags.Emplace(NAME_None, LOCTEXT("Untagged", "Untagged"));
	}

	auto AddFolder = [this, &SmallFont](const FText& InHeader, const TSharedRef<SWrapBox>& InTiles, int32 InNumTiles)
		{
			FolderHeaders.Add(InHeader);
			Folders->AddSlot().AutoHeight().Padding(0.f, 2.f)
			[
				SNew(SExpandableArea)
				.InitiallyCollapsed(false)
				.HeaderContent()
				[
					SNew(STextBlock).Text(InHeader)
				]
				.BodyContent()
				[
					InNumTiles > 0
						? StaticCastSharedRef<SWidget>(InTiles)
						: StaticCastSharedRef<SWidget>(SNew(STextBlock).Margin(FMargin(2.f, 4.f)).Font(SmallFont).ColorAndOpacity(FSlateColor::UseSubduedForeground())
							.Text(LOCTEXT("NoMatches", "No matching decals.")))
				]
			];
		};

	for (const TPair<FName, FText>& FolderTag : Tags)
	{
		const TSharedRef<SWrapBox> Tiles = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6.0, 6.0));
		int32 NumWithTag = 0;
		int32 NumTiles = 0;
		for (const FCharacterTattooBuilderPreset& Preset : AllPresets)
		{
			const bool bHasTag = FolderTag.Key.IsNone() ? Preset.Tags.IsEmpty() : Preset.Tags.Contains(FolderTag.Key);
			if (!bHasTag)
			{
				continue;
			}
			++NumWithTag;
			const FText Name = Preset.DisplayName.IsEmpty() ? FText::FromName(Preset.Name) : Preset.DisplayName;
			if (!Matches(Filter, Name, FolderTag.Value, Preset.Texture.GetAssetName()) && !Preset.Name.ToString().Contains(Filter, ESearchCase::IgnoreCase))
			{
				continue;
			}
			VisiblePresets.AddUnique(Preset.Name);
			++NumTiles;
			const TSharedRef<SWidget> Tile = MakeTile(Preset.Name, Name, FolderTag.Value, GetPresetBrush(Preset.Name));
			PresetTiles.FindOrAdd(Preset.Name).Add(Tile);
			Tiles->AddSlot()[Tile];
		}
		if (NumWithTag > 0)
		{
			AddFolder(FText::Format(LOCTEXT("TagHeader", "{0} ({1})"), FolderTag.Value, FText::AsNumber(NumTiles)), Tiles, NumTiles);
		}
	}

	if (AllPresets.IsEmpty())
	{
		Folders->AddSlot().AutoHeight().Padding(2.f, 4.f)
		[
			SNew(STextBlock).Font(SmallFont).ColorAndOpacity(FSlateColor::UseSubduedForeground()).Text(LOCTEXT("NoPresets", "This configuration has no presets."))
		];
	}
}

#undef LOCTEXT_NAMESPACE
