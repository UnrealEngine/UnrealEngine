// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ManagedStorageHudPanel.h"

#include "CanvasItem.h"
#include "Containers/ArrayView.h"
#include "Debug/DebugDrawService.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "HAL/IConsoleManager.h"
#include "HAL/IPlatformFileManagedStorageWrapper.h"
#include "Misc/PersistentCVarSettings.h"

namespace UE::ManagedStorage
{

static bool GManagedStorageShowDebugHud = false;
static FAutoConsoleVariableRef CVar_ManagedStorageShowDebugHud(
	TEXT("ManagedStorage.Hud.Show"),
	GManagedStorageShowDebugHud,
	TEXT("Show the persistent storage debug hud."),
	ECVF_Default);

static int32 GManagedStorageHudPos = 2;
static FAutoConsoleVariableRef CVar_ManagedStorageHudPos(
	TEXT("ManagedStorage.Hud.Pos"),
	GManagedStorageHudPos,
	TEXT("Position of the persistent storage debug hud. 0=centre, 1=top-left, 2=top-right, 3=bottom-left, 4=bottom-right."),
	ECVF_Default);

static int32 GManagedStorageHudScale = 80;
static FAutoConsoleVariableRef CVar_ManagedStorageHudScale(
	TEXT("ManagedStorage.Hud.Scale"),
	GManagedStorageHudScale,
	TEXT("Scale of the persistent storage debug hud as a percentage. 100 = normal size, 50 = half size."),
	ECVF_Default);

static int32 GManagedStorageHudOpacityBackground = 75;
static FAutoConsoleVariableRef CVar_ManagedStorageHudOpacityBackground(
	TEXT("ManagedStorage.Hud.Opacity.Background"),
	GManagedStorageHudOpacityBackground,
	TEXT("Background opacity of the persistent storage debug hud, 0-100."),
	ECVF_Default);

static int32 GManagedStorageHudOpacityText = 100;
static FAutoConsoleVariableRef CVar_ManagedStorageHudOpacityText(
	TEXT("ManagedStorage.Hud.Opacity.Text"),
	GManagedStorageHudOpacityText,
	TEXT("Text opacity of the persistent storage debug hud, 0-100."),
	ECVF_Default);

static int32 GManagedStorageHudHoverOpacityScale = 25;
static FAutoConsoleVariableRef CVar_ManagedStorageHudHoverOpacityScale(
	TEXT("ManagedStorage.Hud.Opacity.MouseOver"),
	GManagedStorageHudHoverOpacityScale,
	TEXT("Opacity of the whole persistent storage debug hud as a percentage while the mouse is over it, so it stops obscuring the UI behind it. 100 = normal opacity, 0 = fully hidden."),
	ECVF_Default);

static bool GManagedStorageHudShowMeters = true;
static FAutoConsoleVariableRef CVar_ManagedStorageHudShowMeters(
	TEXT("ManagedStorage.Hud.ShowMeters"),
	GManagedStorageHudShowMeters,
	TEXT("Show the per-category fill meters in the persistent storage debug hud. When off the hud is text only."),
	ECVF_Default);

static bool GManagedStorageHudOnlyOverBudget = false;
static FAutoConsoleVariableRef CVar_ManagedStorageHudOnlyOverBudget(
	TEXT("ManagedStorage.Hud.OnlyOverBudget"),
	GManagedStorageHudOnlyOverBudget,
	TEXT("Hide categories that are within budget, leaving only the ones that have exceeded a quota."),
	ECVF_Default);

static int32 GManagedStorageHudDetail = 0;
static FAutoConsoleVariableRef CVar_ManagedStorageHudDetail(
	TEXT("ManagedStorage.Hud.Detail"),
	GManagedStorageHudDetail,
	TEXT("Detail level of the persistent storage debug hud. 0=condensed, 1=extended (adds each category's soft quota and directories)."),
	ECVF_Default);

static int32 GManagedStorageHudMinOptionalOverageMiB = 0;
static FAutoConsoleVariableRef CVar_ManagedStorageHudMinOptionalOverageMiB(
	TEXT("ManagedStorage.Hud.MinOptionalOverageMiB"),
	GManagedStorageHudMinOptionalOverageMiB,
	TEXT("A category exceeding only its soft quota is not reported as over budget until it does so by more than this many MiB. Matches the MinOptionalOverage argument the analytics report passes to GenerateOverBudgetCategoryStats."),
	ECVF_Default);

#if !UE_BUILD_SHIPPING

/**
 * The presentation cvars persisted across sessions, managed by the panel's FPersistentCVarSettings. The names
 * double as the keys written to its config section.
 *
 * Two cvars are deliberately absent. ManagedStorage.Hud.Show is left out so a debug hud left on does not silently
 * reappear next session. ManagedStorage.Hud.MinOptionalOverageMiB is left out because it is a project-configured
 * threshold rather than a display preference: persisting it would let one console tweak silently override the
 * project default forever, and the reset command restores a cvar's built-in default rather than its ini value.
 */
static const TCHAR* const GHudPersistentCVarNames[] =
{
	TEXT("ManagedStorage.Hud.Pos"),
	TEXT("ManagedStorage.Hud.Scale"),
	TEXT("ManagedStorage.Hud.Opacity.Background"),
	TEXT("ManagedStorage.Hud.Opacity.Text"),
	TEXT("ManagedStorage.Hud.Opacity.MouseOver"),
	TEXT("ManagedStorage.Hud.ShowMeters"),
	TEXT("ManagedStorage.Hud.OnlyOverBudget"),
	TEXT("ManagedStorage.Hud.Detail"),
};

#endif // !UE_BUILD_SHIPPING

/** Horizontal gap between the columns of a row, in natural (unscaled) units. */
static constexpr float GColumnGap = 14.0f;

/** Natural (unscaled) width of a fill meter, and the gap between the text block and the meter column. */
static constexpr float GMeterWidth = 140.0f;
static constexpr float GMeterGap = 12.0f;

/** Height of a fill meter as a fraction of the line height, so it sits centered within its row. */
static constexpr float GMeterHeightRatio = 0.6f;

/** The threshold (as a 0-1 percent) that needs to be met before we shrink the width of the panel. */
static constexpr float GBoxWidthShrinkThreshold = 0.90f;

/** Returns Color with its alpha multiplied by OpacityScale. Used to fade the whole hud uniformly while the mouse is over it. */
static FLinearColor WithScaledAlpha(FLinearColor Color, float OpacityScale)
{
	Color.A *= OpacityScale;
	return Color;
}

/**
 * Draws an axis-aligned line as a translucent tile.
 * FCanvasLineItem cannot be used for faded lines because FBatchedElements::AddLine forces the color's
 * alpha to 1 ("legacy code relies on Color.A being ignored"). Tiles honor alpha, so hud lines drawn this
 * way fade with the rest of the hud on hover.
 */
static void DrawTranslucentLine(UCanvas* Canvas, FVector2D Start, FVector2D End, float Thickness, const FLinearColor& Color)
{
	const FVector2D Min(FMath::Min(Start.X, End.X), FMath::Min(Start.Y, End.Y));
	const FVector2D Size(
		FMath::Max(FMath::Abs(End.X - Start.X), Thickness),
		FMath::Max(FMath::Abs(End.Y - Start.Y), Thickness));

	FCanvasTileItem Line(Min, Size, Color);
	Line.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(Line);
}

/** Draws a rectangle outline using four translucent line tiles (see DrawTranslucentLine). */
static void DrawTranslucentBox(UCanvas* Canvas, FVector2D Min, FVector2D Size, float Thickness, const FLinearColor& Color)
{
	const FVector2D Max = Min + Size;
	DrawTranslucentLine(Canvas, FVector2D(Min.X, Min.Y), FVector2D(Max.X, Min.Y), Thickness, Color);
	DrawTranslucentLine(Canvas, FVector2D(Min.X, Max.Y), FVector2D(Max.X, Max.Y), Thickness, Color);
	DrawTranslucentLine(Canvas, FVector2D(Min.X, Min.Y), FVector2D(Min.X, Max.Y), Thickness, Color);
	DrawTranslucentLine(Canvas, FVector2D(Max.X, Min.Y), FVector2D(Max.X, Max.Y), Thickness, Color);
}

/** Resolves the top-left corner of the hud box from the anchor position (ManagedStorage.Hud.Pos) and the view and box dimensions. */
static FVector2D ResolveHudBoxPosition(int32 AnchorPos, float ViewWidth, float ViewHeight, float BoxWidth, float BoxHeight, float Margin)
{
	switch (AnchorPos)
	{
		case 0: // centre
			return FVector2D((ViewWidth - BoxWidth) * 0.5f, (ViewHeight - BoxHeight) * 0.5f);
		case 2: // top-right
			return FVector2D(ViewWidth - BoxWidth - Margin, Margin);
		case 3: // bottom-left
			return FVector2D(Margin, ViewHeight - BoxHeight - Margin);
		case 4: // bottom-right
			return FVector2D(ViewWidth - BoxWidth - Margin, ViewHeight - BoxHeight - Margin);
		default: // 1 = top-left
			return FVector2D(Margin, Margin);
	}
}

/**
 * Returns the opacity multiplier applied to the whole hud this frame. While the cursor is over the box the hud
 * fades to ManagedStorage.Hud.Opacity.MouseOver so it stops obscuring the UI behind it; otherwise it returns 1.
 */
static float ComputeHudHoverScale(float BoxX, float BoxY, float BoxWidth, float BoxHeight, float DPIScale)
{
	bool bMouseOverHud = false;
	if (GEngine != nullptr && GEngine->GameViewport != nullptr)
	{
		FVector2D MousePosition;
		if (GEngine->GameViewport->GetMousePosition(MousePosition))
		{
			MousePosition /= DPIScale;
			bMouseOverHud =
				MousePosition.X >= BoxX && MousePosition.X <= BoxX + BoxWidth &&
				MousePosition.Y >= BoxY && MousePosition.Y <= BoxY + BoxHeight;
		}
	}

	return bMouseOverHud
		? float(FMath::Clamp(GManagedStorageHudHoverOpacityScale, 0, 100)) / 100.0f
		: 1.0f;
}

/** Natural (unscaled) width of Text in Font. */
static float MeasureTextWidth(UCanvas* Canvas, const UFont* Font, const FString& Text)
{
	float TextWidth = 0.0f;
	float TextHeight = 0.0f;
	Canvas->TextSize(Font, Text, TextWidth, TextHeight);
	return TextWidth;
}

/** Color of a line's text before the hud opacity scale is applied. */
static FLinearColor GetStatLineColor(EStatLineType Type)
{
	switch (Type)
	{
	case EStatLineType::Error:
		return FLinearColor::Red;

	case EStatLineType::Warning:
		return FLinearColor(1.0f, 0.75f, 0.18f, 1.0f);

	default:
		return FLinearColor::White;
	}
}

/** Color of a fill meter's used portion before the hud opacity scale is applied. */
static FLinearColor GetMeterFillColor(EStatLineType Type)
{
	switch (Type)
	{
	case EStatLineType::Error:
		return FLinearColor(1.0f, 0.25f, 0.25f, 0.9f);

	case EStatLineType::Warning:
		return FLinearColor(1.0f, 0.75f, 0.18f, 0.9f);

	default:
		return FLinearColor(0.5f, 1.0f, 1.0f, 0.85f);
	}
}

/** Formats a byte count for display, scaling to whichever of B, KiB, MiB or GiB keeps it readable. */
static FString FormatSize(int64 NumBytes)
{
	constexpr double BytesPerKiB = 1024.0;
	constexpr double BytesPerMiB = 1024.0 * 1024.0;
	constexpr double BytesPerGiB = 1024.0 * 1024.0 * 1024.0;

	const double Size = double(NumBytes);
	if (Size >= BytesPerGiB)
	{
		return FString::Printf(TEXT("%.2f GiB"), Size / BytesPerGiB);
	}
	if (Size >= BytesPerMiB)
	{
		return FString::Printf(TEXT("%.1f MiB"), Size / BytesPerMiB);
	}
	if (Size >= BytesPerKiB)
	{
		return FString::Printf(TEXT("%.1f KiB"), Size / BytesPerKiB);
	}

	return FString::Printf(TEXT("%" INT64_FMT " B"), NumBytes);
}

/** ManagedStorage.Hud.MinOptionalOverageMiB as bytes. */
static int64 GetMinOptionalOverage()
{
	return int64(FMath::Max(GManagedStorageHudMinOptionalOverageMiB, 0)) * 1024 * 1024;
}

/**
 * One category's budget numbers, read once so that every part of its row agrees. Used sizes are mutated by the
 * background scan and by any thread writing a managed file, so re-reading them per column could report a
 * percentage, an overage and a meter fill that disagree with each other.
 */
struct FCategorySnapshot
{
	int64 UsedSize = 0;
	int64 Quota = -1;
	int64 OptionalQuota = 0;

	/** Bytes over budget, or zero when the category is within budget. */
	int64 Overage = 0;

	EStatLineType Severity = EStatLineType::Info;

	/** A category with no hard quota is still bounded by its soft quota if it has one. */
	bool HasHardQuota() const
	{
		return Quota >= 0;
	}

	/**
	 * True only when nothing bounds the category. This is not the same as GetMeterScale() being zero: a hard quota
	 * of zero bounds the category at nothing, which is the opposite of unlimited.
	 */
	bool IsUnlimited() const
	{
		return !HasHardQuota() && OptionalQuota <= 0;
	}

	/** What the meter and the percentage are measured against. Zero when the category is unlimited or capped at nothing. */
	int64 GetMeterScale() const
	{
		return HasHardQuota() ? Quota : OptionalQuota;
	}
};

/**
 * Reads one category's budget state.
 *
 * The overage rule mirrors FPersistentStorageCategory::CategoryStat::GetBudgetOverage so the hud agrees with
 * GenerateOverBudgetCategoryStats and the analytics report built on it. Exceeding the hard quota is an error;
 * exceeding only the soft quota is a warning.
 */
static FCategorySnapshot SnapshotCategory(const FPersistentStorageCategory& Category, int64 MinOptionalOverage)
{
	FCategorySnapshot Snapshot;
	Snapshot.UsedSize = Category.GetUsedSize();
	Snapshot.Quota = Category.GetCategoryQuota();
	Snapshot.OptionalQuota = Category.GetCategoryOptionalQuota();

	if (Snapshot.Quota >= 0 && Snapshot.UsedSize > Snapshot.Quota)
	{
		Snapshot.Overage = Snapshot.UsedSize - Snapshot.Quota;
		Snapshot.Severity = EStatLineType::Error;
	}
	else if (Snapshot.OptionalQuota > 0
		&& Snapshot.UsedSize > Snapshot.OptionalQuota
		&& Snapshot.UsedSize - Snapshot.OptionalQuota > MinOptionalOverage)
	{
		Snapshot.Overage = Snapshot.UsedSize - Snapshot.OptionalQuota;
		Snapshot.Severity = EStatLineType::Warning;
	}

	return Snapshot;
}

/** Builds the row for one category: name, used against whichever quota bounds it, percentage, and any overage. */
static FStatLine MakeCategoryLine(const FString& CategoryName, const FCategorySnapshot& Snapshot)
{
	const int64 MeterScale = Snapshot.GetMeterScale();

	FStatLine::FCells Cells;
	Cells.Emplace(CategoryName);

	if (Snapshot.IsUnlimited())
	{
		Cells.Emplace(FString::Printf(TEXT("%s / unlimited"), *FormatSize(Snapshot.UsedSize)));
		Cells.Emplace(FString());
	}
	else
	{
		Cells.Emplace(FString::Printf(TEXT("%s / %s%s"),
			*FormatSize(Snapshot.UsedSize),
			*FormatSize(MeterScale),
			Snapshot.HasHardQuota() ? TEXT("") : TEXT(" soft")));

		// A quota of zero leaves no scale to express a percentage of.
		Cells.Emplace(MeterScale > 0
			? FString::Printf(TEXT("%.0f%%"), 100.0 * double(Snapshot.UsedSize) / double(MeterScale))
			: FString());
	}

	Cells.Emplace(Snapshot.Overage > 0 ? FString::Printf(TEXT("%s over"), *FormatSize(Snapshot.Overage)) : FString());

	FStatLine Line(MoveTemp(Cells), Snapshot.Severity);

	if (!Snapshot.IsUnlimited())
	{
		// Clamped at zero so that a negative used size, which would mean the manager's accounting has drifted,
		// reads as an empty meter. Left unclamped it would collide with the negative "no meter" sentinel and drop
		// the meter from the row entirely, hiding exactly the kind of bug this hud exists to surface.
		// A quota of zero has no scale to divide by, so any usage at all fills the meter.
		Line.MeterFraction = MeterScale > 0
			? FMath::Max(0.0f, float(double(Snapshot.UsedSize) / double(MeterScale)))
			: (Snapshot.UsedSize > 0 ? 1.0f : 0.0f);

		// The tick is only meaningful when the soft quota sits somewhere inside a larger, non-zero hard quota.
		if (Snapshot.Quota > 0 && Snapshot.OptionalQuota > 0)
		{
			Line.MeterSoftFraction = float(double(Snapshot.OptionalQuota) / double(Snapshot.Quota));
		}
	}

	return Line;
}

/**
 * Collects the lines to draw this frame.
 *
 * This deliberately avoids FPersistentStorageManager::GenerateCategoryStats, which deep-copies every category's
 * whole file-size map under a read lock. The accessors used here are either const after init or read a single
 * atomic, so gathering is lock free and cheap enough to run every frame.
 */
static void GatherStatLines(TArray<FStatLine>& OutLines)
{
#if !PLATFORM_USE_PLATFORM_FILE_MANAGED_STORAGE_WRAPPER
	OutLines.Emplace(
		TEXT("Managed storage is not compiled into this target (PLATFORM_USE_PLATFORM_FILE_MANAGED_STORAGE_WRAPPER=0). Sizes read zero."),
		EStatLineType::Warning);
#endif

	if (!FPersistentStorageManager::IsReady())
	{
		OutLines.Emplace(TEXT("Persistent storage manager is not ready."), EStatLineType::Warning);
		return;
	}

	const FPersistentStorageManager& Manager = FPersistentStorageManager::Get();
	const TArrayView<const FPersistentStorageCategory> Categories = Manager.GetCategories().GetCategories();

	if (Categories.IsEmpty())
	{
		OutLines.Emplace(TEXT("No persistent storage categories are configured."), EStatLineType::Warning);
		return;
	}

	const int64 MinOptionalOverage = GetMinOptionalOverage();

	// Snapshot everything up front so the header totals are consistent with the rows they summarize.
	TArray<FCategorySnapshot, TInlineAllocator<16>> Snapshots;
	Snapshots.Reserve(Categories.Num());

	int64 TotalUsedSize = 0;
	int32 NumOverBudget = 0;
	for (const FPersistentStorageCategory& Category : Categories)
	{
		const FCategorySnapshot Snapshot = SnapshotCategory(Category, MinOptionalOverage);
		TotalUsedSize += Snapshot.UsedSize;
		NumOverBudget += (Snapshot.Overage > 0) ? 1 : 0;
		Snapshots.Add(Snapshot);
	}

	OutLines.Emplace(FString::Printf(TEXT("Persistent Storage: %s used across %d categories"),
		*FormatSize(TotalUsedSize), Categories.Num()));

	if (NumOverBudget > 0)
	{
		OutLines.Emplace(
			FString::Printf(TEXT("%d of %d categories over budget"), NumOverBudget, Categories.Num()),
			EStatLineType::Error);
	}

	// Initialize kicks off an async scan of the root directories, so used sizes climb for a while after boot and
	// read as zero before it starts. Say so rather than presenting an empty budget as an accurate one.
	if (!Manager.IsInitialized())
	{
		OutLines.Emplace(TEXT("Manager is not initialized yet, sizes are incomplete."), EStatLineType::Warning);
	}

	OutLines.Emplace(FString());

	const bool bExtended = GManagedStorageHudDetail > 0;
	for (int32 CategoryIndex = 0; CategoryIndex < Categories.Num(); ++CategoryIndex)
	{
		const FPersistentStorageCategory& Category = Categories[CategoryIndex];
		const FCategorySnapshot& Snapshot = Snapshots[CategoryIndex];

		if (GManagedStorageHudOnlyOverBudget && Snapshot.Overage == 0)
		{
			continue;
		}

		OutLines.Emplace(MakeCategoryLine(Category.GetCategoryName(), Snapshot));

		if (!bExtended)
		{
			continue;
		}

		// The soft quota is only drawn as a tick on the meter, so spell it out when the hud is expanded.
		if (Snapshot.HasHardQuota() && Snapshot.OptionalQuota > 0)
		{
			OutLines.Emplace(FString::Printf(TEXT("    soft quota %s"), *FormatSize(Snapshot.OptionalQuota)));
		}

		for (const FString& Directory : Category.GetDirectories())
		{
			OutLines.Emplace(FString::Printf(TEXT("    %s"), *Directory));
		}
	}
}

/**
 * Measures the natural (unscaled) width of each column across every row in the panel.
 *
 * Widths are shared by all rows rather than by runs of adjacent rows, because the extended detail level
 * interleaves single-line directory entries between the category rows and those rows still need to line up.
 */
static void BuildColumnWidths(UCanvas* Canvas, const UFont* Font, TConstArrayView<FStatLine> Lines, TArray<float>& OutColumnWidths)
{
	for (const FStatLine& Line : Lines)
	{
		if (!Line.HasMultipleEntries())
		{
			continue;
		}

		if (OutColumnWidths.Num() < Line.Cells.Num())
		{
			OutColumnWidths.SetNumZeroed(Line.Cells.Num());
		}

		for (int32 ColumnIndex = 0; ColumnIndex < Line.Cells.Num(); ++ColumnIndex)
		{
			OutColumnWidths[ColumnIndex] = FMath::Max(OutColumnWidths[ColumnIndex], MeasureTextWidth(Canvas, Font, Line.Cells[ColumnIndex]));
		}
	}
}

/** Natural (unscaled) width of a full row of columns, gaps included. */
static float GetColumnRowWidth(TConstArrayView<float> ColumnWidths)
{
	float Width = 0.0f;
	for (float ColumnWidth : ColumnWidths)
	{
		Width += ColumnWidth;
	}

	return Width + GColumnGap * float(FMath::Max(ColumnWidths.Num() - 1, 0));
}

/**
 * Draws hud text with the shadow and scale settings shared by every line. Empty text is skipped, so spacer rows
 * and the cells of a row that has nothing to report cost nothing.
 */
static void DrawStatText(UCanvas* Canvas, const UFont* Font, const FString& Text, FVector2D Position, float ScaleFactor, const FLinearColor& Color)
{
	if (Text.IsEmpty())
	{
		return;
	}

	FCanvasTextItem TextItem(Position, FText::FromString(Text), Font, Color);
	TextItem.EnableShadow(FLinearColor(0.0f, 0.0f, 0.0f, Color.A));
	TextItem.Scale = FVector2D(ScaleFactor, ScaleFactor);
	Canvas->DrawItem(TextItem);
}

/**
 * Draws one category's fill meter: a framed track, the used portion filled in the severity color, and a tick
 * mark at the soft quota when there is one. An over-budget fill is clamped to the full track; the color is what
 * reports the overage.
 */
static void DrawMeter(
	UCanvas* Canvas,
	FVector2D Origin,
	FVector2D Size,
	const FStatLine& Line,
	float BackgroundAlpha,
	float OpacityScale)
{
	const FLinearColor FrameColor = WithScaledAlpha(FLinearColor(0.25f, 0.25f, 0.25f, 0.4f), OpacityScale);

	FCanvasTileItem Track(Origin, Size, FLinearColor(0.03f, 0.05f, 0.05f, BackgroundAlpha));
	Track.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(Track);

	const double FillWidth = Size.X * double(FMath::Clamp(Line.MeterFraction, 0.0f, 1.0f));
	if (FillWidth > 0.0)
	{
		FCanvasTileItem Fill(Origin, FVector2D(FillWidth, Size.Y), WithScaledAlpha(GetMeterFillColor(Line.Type), OpacityScale));
		Fill.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(Fill);
	}

	if (Line.MeterSoftFraction > 0.0f && Line.MeterSoftFraction < 1.0f)
	{
		const double TickX = Origin.X + Size.X * double(Line.MeterSoftFraction);
		DrawTranslucentLine(
			Canvas,
			FVector2D(TickX, Origin.Y),
			FVector2D(TickX, Origin.Y + Size.Y),
			1.0f,
			WithScaledAlpha(FLinearColor(1.0f, 0.75f, 0.18f, 0.9f), OpacityScale));
	}

	DrawTranslucentBox(Canvas, Origin, Size, 1.0f, FrameColor);
}

FManagedStorageHudPanel::FManagedStorageHudPanel()
{
#if !UE_BUILD_SHIPPING
	HudSettings = MakeUnique<UE::FPersistentCVarSettings>(
		TEXT("ManagedStorage.DebugHud"),
		GHudPersistentCVarNames,
		TEXT("ManagedStorage.Hud.ResetSettings"),
		TEXT("Clear the saved persistent storage debug hud settings and restore the built-in defaults."));
#endif // !UE_BUILD_SHIPPING

	// Render through the debug draw service. The service invokes the callback during the viewport draw, when the
	// viewport debug canvas is valid, so there is no viewport binding to miss and no transient canvas to query at
	// the wrong time.
	//
	// The callback only fires for views whose show flag is set. The game build uses the "Game" flag, which is
	// always accessible and set on game and PIE views. The editor build uses "Editor" so the hud still draws in
	// editor viewports.
#if WITH_EDITOR
	const TCHAR* ShowFlagName = TEXT("Editor");
#else
	const TCHAR* ShowFlagName = TEXT("Game");
#endif // WITH_EDITOR

	DebugDrawDelegateHandle = UDebugDrawService::Register(
		ShowFlagName, FDebugDrawDelegate::CreateRaw(this, &FManagedStorageHudPanel::OnDebugDraw));
}

FManagedStorageHudPanel::~FManagedStorageHudPanel()
{
	UDebugDrawService::Unregister(DebugDrawDelegateHandle);
}

void FManagedStorageHudPanel::OnDebugDraw(UCanvas* Canvas, APlayerController*)
{
	OnDraw(Canvas);
}

void FManagedStorageHudPanel::OnDraw(UCanvas* Canvas)
{
	if (!GManagedStorageShowDebugHud)
	{
		return;
	}

	TArray<FStatLine> Lines;
	GatherStatLines(Lines);
	if (Lines.IsEmpty())
	{
		return;
	}

	const float ScaleFactor = float(FMath::Max(GManagedStorageHudScale, 1)) / 100.0f;

	const UFont* Font = GEngine->GetSmallFont();
	const float LineHeight = Font->GetMaxCharHeight() * ScaleFactor;
	const float LineSpacing = 1.0f * ScaleFactor;
	const float Padding = 6.0f * ScaleFactor;
	const float Margin = 30.0f;

	// Canvas->TextSize returns natural (unscaled) dimensions; text renders at ScaleFactor size via TextItem.Scale.
	TArray<float> ColumnWidths;
	BuildColumnWidths(Canvas, Font, Lines, ColumnWidths);

	float MaxTextWidth = GetColumnRowWidth(ColumnWidths) * ScaleFactor;
	for (const FStatLine& Line : Lines)
	{
		if (!Line.HasMultipleEntries() && !Line.Cells.IsEmpty())
		{
			MaxTextWidth = FMath::Max(MaxTextWidth, MeasureTextWidth(Canvas, Font, Line.Cells[0]) * ScaleFactor);
		}
	}

	bool bAnyMeter = false;
	for (const FStatLine& Line : Lines)
	{
		bAnyMeter |= Line.HasMeter();
	}

	const bool bDrawMeters = GManagedStorageHudShowMeters && bAnyMeter;
	const float MeterWidth = GMeterWidth * ScaleFactor;
	const float MeterGap = GMeterGap * ScaleFactor;
	const float MeterAreaWidth = bDrawMeters ? MeterGap + MeterWidth : 0.0f;

	const float TotalTextHeight = float(Lines.Num()) * LineHeight + float(FMath::Max(Lines.Num() - 1, 0)) * LineSpacing;

	// Grow to fit new content immediately, but only shrink once it is meaningfully narrower (see GBoxWidthShrinkThreshold).
	const float DesiredBoxWidth = MaxTextWidth + MeterAreaWidth + Padding * 2.0f;
	if (DesiredBoxWidth > StableBoxWidth || DesiredBoxWidth < StableBoxWidth * GBoxWidthShrinkThreshold)
	{
		StableBoxWidth = DesiredBoxWidth;
	}
	const float BoxWidth = StableBoxWidth;
	const float BoxHeight = Padding + TotalTextHeight + Padding;

	const float ViewW = float(Canvas->ClipX);
	const float ViewH = float(Canvas->ClipY);
	const FVector2D BoxPosition = ResolveHudBoxPosition(GManagedStorageHudPos, ViewW, ViewH, BoxWidth, BoxHeight, Margin);
	const float BoxX = float(BoxPosition.X);
	const float BoxY = float(BoxPosition.Y);

	// Fade the whole hud out while the cursor is over it, so it stops obscuring the UI behind it.
	// HoverScale multiplies every element's alpha (background, border, text, meters) below.
	const float HoverScale = ComputeHudHoverScale(BoxX, BoxY, BoxWidth, BoxHeight, Canvas->GetDPIScale());

	const float DefaultPanelAlpha = 0.82f;
	const float DefaultMeterBackgroundAlpha = 0.9f;
	const float PanelAlpha = float(FMath::Clamp(GManagedStorageHudOpacityBackground, 0, 100)) / 100.0f;
	const float MeterBackgroundAlpha = FMath::Clamp(PanelAlpha * (DefaultMeterBackgroundAlpha / DefaultPanelAlpha), 0.0f, 1.0f) * HoverScale;

	// Text opacity is independent of the background opacity, but still fades with the rest of the hud on hover.
	const float TextScale = HoverScale * float(FMath::Clamp(GManagedStorageHudOpacityText, 0, 100)) / 100.0f;

	FCanvasTileItem Background(
		FVector2D(BoxX, BoxY),
		FVector2D(BoxWidth, BoxHeight),
		WithScaledAlpha(FLinearColor(0.08f, 0.08f, 0.08f, PanelAlpha), HoverScale));
	Background.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(Background);

	DrawTranslucentBox(Canvas, FVector2D(BoxX, BoxY), FVector2D(BoxWidth, BoxHeight), 1.0f, WithScaledAlpha(FLinearColor::Black, HoverScale));

	// Meters sit flush against the panel's right edge. BoxWidth is never narrower than the width the content asked
	// for, so this cannot collide with the text block even while the shrink hysteresis holds the panel wide.
	const float MeterX = BoxX + BoxWidth - Padding - MeterWidth;
	const float MeterHeight = LineHeight * GMeterHeightRatio;

	float DrawY = BoxY + Padding;
	for (const FStatLine& Line : Lines)
	{
		const FLinearColor TextColor = WithScaledAlpha(GetStatLineColor(Line.Type), TextScale);

		if (Line.HasMultipleEntries())
		{
			float DrawX = BoxX + Padding;
			for (int32 ColumnIndex = 0; ColumnIndex < Line.Cells.Num(); ++ColumnIndex)
			{
				DrawStatText(Canvas, Font, Line.Cells[ColumnIndex], FVector2D(DrawX, DrawY), ScaleFactor, TextColor);
				DrawX += (ColumnWidths[ColumnIndex] + GColumnGap) * ScaleFactor;
			}
		}
		else if (!Line.Cells.IsEmpty())
		{
			DrawStatText(Canvas, Font, Line.Cells[0], FVector2D(BoxX + Padding, DrawY), ScaleFactor, TextColor);
		}

		if (bDrawMeters && Line.HasMeter())
		{
			DrawMeter(
				Canvas,
				FVector2D(MeterX, DrawY + (LineHeight - MeterHeight) * 0.5f),
				FVector2D(MeterWidth, MeterHeight),
				Line,
				MeterBackgroundAlpha,
				HoverScale);
		}

		DrawY += LineHeight + LineSpacing;
	}
}

} // namespace UE::ManagedStorage
