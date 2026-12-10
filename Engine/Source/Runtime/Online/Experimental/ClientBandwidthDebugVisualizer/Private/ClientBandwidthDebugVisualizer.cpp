// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ClientBandwidthDebugVisualizer.h"
#include "BandwidthDebugDelegates.h"
#include "Kismet/KismetRenderingLibrary.h"	
#include "GameFramework/HUD.h"
#include "Engine/Canvas.h"
#include "Engine/Console.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Widgets/SWindow.h"
#include "UnrealEngine.h"

DEFINE_LOG_CATEGORY(LogBandwidthDebugger);

namespace CBDV
{
	static FName GDebugCategoryName = "ClientBandwidth";

	static float GDebugDisplayYPosOverride = -1.0f;
	static FAutoConsoleVariableRef CVarDebugDisplayYPosOverride(
		TEXT("net.Debug.DisplayYPosOverride"),
		GDebugDisplayYPosOverride,
		TEXT("If not -1, the client bandwidth debug display starts drawing at this vertical position instead of below the other debug categories."),
		ECVF_Cheat);

	static float GDebugDisplayScale = 1.0f;
	static FAutoConsoleVariableRef CVarDebugDisplayScale(
		TEXT("net.Debug.DisplayScale"),
		GDebugDisplayScale,
		TEXT("Multiplies the size of the client bandwidth debug display, including text, padding and the allocation chart. Raise it to make the display readable on small screens."),
		ECVF_Cheat);

	float GetDisplayScale()
	{
		return FMath::Max(GDebugDisplayScale, 0.1f);
	}

	// Command to Cycle Debug Categories
	FAutoConsoleCommand FCycleDebugCategory(
		TEXT("net.Debug.Cycle"),
		TEXT("Cycles to the next category or provided category name."),
		FConsoleCommandWithArgsDelegate::CreateStatic([](const TArray<FString>& Args)
			{
				UClientBandwidthDebugVisualizer& Visualizer = UClientBandwidthDebugVisualizer::Get();
				if (Args.IsEmpty())
				{
					Visualizer.CycleToNextCategory(FString());
				}
				else
				{
					Visualizer.CycleToNextCategory(Args[0]);
				}
			}),
		ECVF_Cheat);
}

namespace CBDV::AllocationChart
{
	using UE::ClientBandwidthDelegates::FDebugBandwidthAllocationSnapshot;
	using UE::ClientBandwidthDelegates::FDebugPriorityBucketAllocation;
	using UE::ClientBandwidthDelegates::FDebugServiceAllocation;

	struct FStackedBarSegment
	{
		FString Label;
		FString PriorityName;
		int32 ValueKbps = 0;
		FColor Color;
		int32 UsageKbps = 0;
		int32 GuaranteedKbps = 0;
		int32 ThrottleKbps = 0;
	};

	/** A run of consecutive segments that share a bracket under the bar. */
	struct FStackedBarGroup
	{
		FString Label;
		int32 FirstSegment = 0;
		int32 NumSegments = 0;
		int32 TotalKbps = 0;
	};

	/** One horizontal bar of segments laid end to end, with a budget line and room past it for oversubscription. */
	struct FStackedBarChart
	{
		TArray<FStackedBarSegment> Segments;
		TArray<FStackedBarGroup> Groups;
		TArray<FString> FootnoteLines;
		int32 BudgetKbps = 0;
		int32 TotalKbps = 0;
		/** 0 means there is no measurement to show. */
		int32 MeasuredKbps = 0;
		/** The value at the right edge of the track. */
		int32 ScaleMaxKbps = 1;
	};

	struct FColoredTile
	{
		float X = 0.0f;
		float Y = 0.0f;
		float Width = 0.0f;
		float Height = 0.0f;
		FColor Color;
	};

	// Leaves out red, which marks oversubscription
	const FColor ServicePalette[] = {
		FColor(66, 133, 244),
		FColor(171, 71, 188),
		FColor(251, 188, 5),
		FColor(0, 172, 193),
		FColor(255, 112, 67),
		FColor(158, 157, 36),
		FColor(236, 64, 122),
		FColor(0, 137, 123) };

	const FColor TrackColor(40, 40, 40, 255);
	const FColor OversubscribedColor(200, 40, 40, 255);
	const FColor SecondaryTextColor(160, 160, 160, 255);

	FColor GetServiceColor(int32 ServiceID)
	{
		return ServicePalette[FMath::Abs(ServiceID) % static_cast<int32>(UE_ARRAY_COUNT(ServicePalette))];
	}

	FColor Darken(const FColor& Color)
	{
		return FColor(static_cast<uint8>(Color.R / 2), static_cast<uint8>(Color.G / 2), static_cast<uint8>(Color.B / 2), Color.A);
	}

	FStackedBarChart BuildAllocationChart(const FDebugBandwidthAllocationSnapshot& Snapshot)
	{
		FStackedBarChart Chart;
		Chart.BudgetKbps = FMath::Max(Snapshot.BandwidthBudgetKbps, 0);
		Chart.MeasuredKbps = FMath::Max(Snapshot.MeasuredBandwidthKbps, 0);

		for (const FDebugPriorityBucketAllocation& Bucket : Snapshot.PriorityBuckets)
		{
			FStackedBarGroup& Group = Chart.Groups.AddDefaulted_GetRef();
			Group.Label = Bucket.PriorityName;
			Group.FirstSegment = Chart.Segments.Num();

			for (const FDebugServiceAllocation& Service : Bucket.Services)
			{
				FStackedBarSegment& Segment = Chart.Segments.AddDefaulted_GetRef();
				Segment.Label = Service.ServiceName;
				Segment.PriorityName = Bucket.PriorityName;
				Segment.ValueKbps = FMath::Max(Service.AllotedBandwidthKbps, 0);
				Segment.Color = GetServiceColor(Service.ServiceID);
				Segment.UsageKbps = FMath::Max(Service.BandwidthUtilizedByServiceKbps, 0);
				Segment.GuaranteedKbps = Service.GuaranteedBandwidthInKbps;
				Segment.ThrottleKbps = Service.BandwidthThrottleLimitInKbps;
				Group.TotalKbps += Segment.ValueKbps;
			}

			Group.NumSegments = Chart.Segments.Num() - Group.FirstSegment;
			Chart.TotalKbps += Group.TotalKbps;
		}

		Chart.FootnoteLines.Add(FString::Printf(TEXT("Priority weight factor: %.2f"), Snapshot.PriorityWeightFactor));
		for (const FDebugServiceAllocation& Service : Snapshot.InactiveServices)
		{
			Chart.FootnoteLines.Add(FString::Printf(TEXT("Inactive: %ls (%d Kbps)"), *Service.ServiceName, Service.AllotedBandwidthKbps));
		}

		// A quarter of the budget is always left as space past it, so the budget line sits at 80% unless oversubscription needs more room
		Chart.ScaleMaxKbps = FMath::Max3(Chart.BudgetKbps + Chart.BudgetKbps / 4, Chart.TotalKbps, 1);
		return Chart;
	}

	/**
	 * Lays out the chart below YPos without drawing it, advancing YPos and widening BoxMaxX to fit.
	 * From top to bottom: title, ruler, bar with usage strips, group brackets, then a legend.
	 */
	void LayoutStackedBar(AHUD* HUD, UFont* Font, float Scale, const FStackedBarChart& Chart, float StartX, float& YPos, float& BoxMaxX,
		TArray<FColoredTile>& OutTiles, TArray<FCanvasTextItem>& OutText)
	{
		const float Padding = 5.0f * Scale;
		const float OnePixel = Scale;
		const float TrackX = StartX + Padding;
		const float TrackWidth = 640.0f * Scale;

		auto MeasureText = [HUD, Font, Scale](const FString& Text, float& OutWidth, float& OutHeight)
		{
			OutWidth = 0.0f;
			OutHeight = 0.0f;
			HUD->GetTextSize(Text, OutWidth, OutHeight, Font, Scale);
		};

		auto AddText = [&OutText, Font, Scale](float X, float Y, const FString& Text, const FColor& Color, bool bShadow)
		{
			FCanvasTextItem TextItem(FVector2D(X, Y), FText::FromString(Text), Font, Color);
			TextItem.Scale = FVector2D(Scale, Scale);
			if (bShadow)
			{
				TextItem.EnableShadow(FLinearColor::Black);
			}
			OutText.Add(TextItem);
		};

		auto KbpsToWidth = [&Chart, TrackWidth](int32 Kbps)
		{
			return static_cast<float>(Kbps) / static_cast<float>(Chart.ScaleMaxKbps) * TrackWidth;
		};

		float SampleWidth = 0.0f;
		float LineHeight = 0.0f;
		MeasureText(TEXT("0"), SampleWidth, LineHeight);

		YPos += LineHeight;
		const FString MeasuredText = (Chart.MeasuredKbps > 0) ? FString::Printf(TEXT("%d Kbps"), Chart.MeasuredKbps) : FString(TEXT("none"));
		const FString BudgetText = FString::Printf(TEXT("Allocation    measured %ls    budget %d Kbps    "), *MeasuredText, Chart.BudgetKbps);
		float BudgetTextWidth = 0.0f;
		float BudgetTextHeight = 0.0f;
		MeasureText(BudgetText, BudgetTextWidth, BudgetTextHeight);
		AddText(TrackX, YPos, BudgetText, FColor::White, false);
		AddText(TrackX + BudgetTextWidth, YPos, FString::Printf(TEXT("allocated %d Kbps"), Chart.TotalKbps), (Chart.TotalKbps > Chart.BudgetKbps) ? FColor::Red : FColor::White, false);
		YPos += LineHeight + Padding;

		const float RulerTickY = YPos + LineHeight;
		const float RulerTickHeight = 4.0f * Scale;
		for (int32 Quarter = 0; Quarter <= 4; ++Quarter)
		{
			const int32 TickKbps = Chart.BudgetKbps * Quarter / 4;
			const float TickX = TrackX + KbpsToWidth(TickKbps);
			AddText(TickX, YPos, FString::FromInt(TickKbps), SecondaryTextColor, false);
			OutTiles.Add({ TickX, RulerTickY, OnePixel, RulerTickHeight, SecondaryTextColor });
		}
		YPos = RulerTickY + RulerTickHeight;

		const float BarY = YPos;
		const float BarHeight = LineHeight + 4.0f * Scale;
		const float BudgetX = TrackX + KbpsToWidth(Chart.BudgetKbps);
		OutTiles.Add({ TrackX, BarY, BudgetX - TrackX, BarHeight, TrackColor });

		const float UsageY = BarY + BarHeight + OnePixel;
		const float UsageHeight = 3.0f * Scale;

		TArray<float> SegmentStartX;
		SegmentStartX.Reserve(Chart.Segments.Num() + 1);
		float SegmentX = TrackX;
		for (const FStackedBarSegment& Segment : Chart.Segments)
		{
			SegmentStartX.Add(SegmentX);
			const float SegmentWidth = KbpsToWidth(Segment.ValueKbps);

			// Segments stop at the budget line, past which the oversubscription bar shows the total overage
			const float VisibleWidth = FMath::Clamp(BudgetX - SegmentX, 0.0f, SegmentWidth);
			if (VisibleWidth > OnePixel)
			{
				OutTiles.Add({ SegmentX, BarY, VisibleWidth - OnePixel, BarHeight, Segment.Color });
			}

			// Prefer "Name value", then the value alone, then nothing; the legend always has the exact value
			const FString FullLabel = FString::Printf(TEXT("%ls %d"), *Segment.Label, Segment.ValueKbps);
			const FString ValueLabel = FString::FromInt(Segment.ValueKbps);
			float LabelWidth = 0.0f;
			float LabelHeight = 0.0f;
			MeasureText(FullLabel, LabelWidth, LabelHeight);
			const FString* LabelToDraw = &FullLabel;
			if (LabelWidth + 2.0f * Padding > VisibleWidth)
			{
				MeasureText(ValueLabel, LabelWidth, LabelHeight);
				LabelToDraw = (LabelWidth + 2.0f * Padding <= VisibleWidth) ? &ValueLabel : nullptr;
			}
			if (LabelToDraw)
			{
				AddText(SegmentX + Padding, BarY + 2.0f * Scale, *LabelToDraw, FColor::White, true);
			}

			if (Segment.UsageKbps > 0)
			{
				const float UsageWidth = FMath::Min(KbpsToWidth(Segment.UsageKbps), TrackX + TrackWidth - SegmentX);
				OutTiles.Add({ SegmentX, UsageY, UsageWidth, UsageHeight, Darken(Segment.Color) });
			}

			SegmentX += SegmentWidth;
		}
		SegmentStartX.Add(SegmentX);

		float ContentRight = TrackX + TrackWidth;
		const int32 OversubscribedKbps = Chart.TotalKbps - Chart.BudgetKbps;
		if (OversubscribedKbps > 0)
		{
			const float OversubscribedWidth = KbpsToWidth(OversubscribedKbps);
			OutTiles.Add({ BudgetX, BarY, OversubscribedWidth, BarHeight, OversubscribedColor });

			const FString OversubscribedLabel = FString::Printf(TEXT("+%d over budget"), OversubscribedKbps);
			float OversubscribedLabelWidth = 0.0f;
			float OversubscribedLabelHeight = 0.0f;
			MeasureText(OversubscribedLabel, OversubscribedLabelWidth, OversubscribedLabelHeight);
			if (OversubscribedLabelWidth + 2.0f * Padding <= OversubscribedWidth)
			{
				AddText(BudgetX + Padding, BarY + 2.0f * Scale, OversubscribedLabel, FColor::White, true);
			}
			else
			{
				const float OutsideLabelX = BudgetX + OversubscribedWidth + Padding;
				AddText(OutsideLabelX, BarY + 2.0f * Scale, OversubscribedLabel, OversubscribedColor, true);
				ContentRight = FMath::Max(ContentRight, OutsideLabelX + OversubscribedLabelWidth);
			}
		}

		// Group brackets, pushing a label right when it would overlap the label before it
		const float BracketY = UsageY + UsageHeight + Padding;
		const float BracketEndHeight = 3.0f * Scale;
		float PreviousLabelRight = TNumericLimits<float>::Lowest();
		for (const FStackedBarGroup& Group : Chart.Groups)
		{
			if (Group.NumSegments <= 0)
			{
				continue;
			}

			const float GroupStartX = SegmentStartX[Group.FirstSegment];
			const float GroupWidth = FMath::Max(SegmentStartX[Group.FirstSegment + Group.NumSegments] - GroupStartX - OnePixel, OnePixel);
			OutTiles.Add({ GroupStartX, BracketY, GroupWidth, OnePixel, FColor::White });
			OutTiles.Add({ GroupStartX, BracketY - BracketEndHeight, OnePixel, BracketEndHeight, FColor::White });
			OutTiles.Add({ GroupStartX + GroupWidth - OnePixel, BracketY - BracketEndHeight, OnePixel, BracketEndHeight, FColor::White });

			const FString GroupLabel = FString::Printf(TEXT("%ls %d"), *Group.Label, Group.TotalKbps);
			float GroupLabelWidth = 0.0f;
			float GroupLabelHeight = 0.0f;
			MeasureText(GroupLabel, GroupLabelWidth, GroupLabelHeight);
			const float GroupLabelX = FMath::Max(GroupStartX, PreviousLabelRight);
			AddText(GroupLabelX, BracketY + 2.0f * Scale, GroupLabel, FColor::White, false);
			PreviousLabelRight = GroupLabelX + GroupLabelWidth + 2.0f * Padding;
			ContentRight = FMath::Max(ContentRight, GroupLabelX + GroupLabelWidth);
		}

		OutTiles.Add({ BudgetX, RulerTickY, OnePixel, BracketY - RulerTickY, FColor::White });
		YPos = BracketY + 2.0f * Scale + LineHeight + Padding;

		// The font is proportional, so the legend is laid out in measured columns rather than padded with spaces
		constexpr int32 MaxLegendNameLength = 20;
		constexpr int32 NumLegendColumns = 6;
		struct FLegendRow
		{
			FString Cells[NumLegendColumns];
		};

		TArray<FLegendRow> LegendRows;
		LegendRows.Reserve(Chart.Segments.Num());
		float ColumnWidths[NumLegendColumns] = {};
		for (const FStackedBarSegment& Segment : Chart.Segments)
		{
			FLegendRow& Row = LegendRows.AddDefaulted_GetRef();
			Row.Cells[0] = Segment.Label.Left(MaxLegendNameLength);
			Row.Cells[1] = Segment.PriorityName;
			Row.Cells[2] = FString::Printf(TEXT("%d Kbps"), Segment.ValueKbps);
			Row.Cells[3] = FString::Printf(TEXT("usage %d"), Segment.UsageKbps);
			Row.Cells[4] = (Segment.GuaranteedKbps > 0) ? FString::Printf(TEXT("Guarantee %d"), Segment.GuaranteedKbps) : FString();
			Row.Cells[5] = (Segment.ThrottleKbps > 0) ? FString::Printf(TEXT("Throttle %d"), Segment.ThrottleKbps) : FString();

			for (int32 Column = 0; Column < NumLegendColumns; ++Column)
			{
				float CellWidth = 0.0f;
				float CellHeight = 0.0f;
				MeasureText(Row.Cells[Column], CellWidth, CellHeight);
				ColumnWidths[Column] = FMath::Max(ColumnWidths[Column], CellWidth);
			}
		}

		const float SwatchSize = 0.7f * LineHeight;
		const float LegendTextX = TrackX + SwatchSize + Padding;
		const float ColumnGap = 4.0f * Padding;
		for (int32 RowIndex = 0; RowIndex < LegendRows.Num(); ++RowIndex)
		{
			OutTiles.Add({ TrackX, YPos + 0.15f * LineHeight, SwatchSize, SwatchSize, Chart.Segments[RowIndex].Color });

			float CellX = LegendTextX;
			for (int32 Column = 0; Column < NumLegendColumns; ++Column)
			{
				if (ColumnWidths[Column] <= 0.0f)
				{
					continue;
				}

				if (!LegendRows[RowIndex].Cells[Column].IsEmpty())
				{
					AddText(CellX, YPos, LegendRows[RowIndex].Cells[Column], FColor::White, false);
				}
				ContentRight = FMath::Max(ContentRight, CellX + ColumnWidths[Column]);
				CellX += ColumnWidths[Column] + ColumnGap;
			}
			YPos += LineHeight;
		}

		for (const FString& Footnote : Chart.FootnoteLines)
		{
			float FootnoteWidth = 0.0f;
			float FootnoteHeight = 0.0f;
			MeasureText(Footnote, FootnoteWidth, FootnoteHeight);
			AddText(TrackX, YPos, Footnote, SecondaryTextColor, false);
			ContentRight = FMath::Max(ContentRight, TrackX + FootnoteWidth);
			YPos += LineHeight;
		}

		BoxMaxX = FMath::Max(BoxMaxX, ContentRight);
	}
}

// ---------------------------
// Singleton backing pointer
// ---------------------------
TStrongObjectPtr<UClientBandwidthDebugVisualizer> UClientBandwidthDebugVisualizer::Instance = nullptr;

/// Static Functions
UClientBandwidthDebugVisualizer& UClientBandwidthDebugVisualizer::Get()
{
	if (!Instance)
	{
		Instance = TStrongObjectPtr<UClientBandwidthDebugVisualizer>(NewObject<UClientBandwidthDebugVisualizer>());
	}

	check(Instance);
	return *Instance.Get();
}

/// Member Functions
void UClientBandwidthDebugVisualizer::Initialize()
{
	if (!WorldActorInitialization.IsValid())
	{
		WorldActorInitialization = FWorldDelegates::OnWorldInitializedActors.AddLambda([this](const FActorsInitializedParams& InitializationParams)
			{
				if (InitializationParams.World && !IsRunningCommandlet())
				{
					if (InitializationParams.World->WorldType != EWorldType::Game && InitializationParams.World->WorldType != EWorldType::PIE)
					{
						return;
					}

					if (CurrentWorld.IsValid() && CurrentWorld.Get() != InitializationParams.World)
					{
						// We have a new world, but an old world reference
						CurrentWorld->RemoveOnActorSpawnedHandler(OnActorSpawnedHandle);
					}

					CurrentWorld = InitializationParams.World;
					OnActorSpawnedHandle = CurrentWorld->GetOnBeginPlayEvent().AddUObject(this, &UClientBandwidthDebugVisualizer::ClientPlayerControllerCollection);
				}
			});
	}

	if (!AddDebugTextHandle.IsValid())
	{
		AddDebugTextHandle = IClientBandwidthGlobalDelegates::BindToTextAdditionForDebugDisplay([this](FStringView CategoryName, FStringView TextToPrint, float Scale, FColor Color, bool bIsSubHeader)
			{
				AddDebugMessageToVisualizer(CategoryName, TextToPrint, Scale, Color, bIsSubHeader);
			});
	}

	if (!AddDebugAllocationHandle.IsValid())
	{
		AddDebugAllocationHandle = IClientBandwidthGlobalDelegates::BindToBandwidthAllocationAdditionForDebugDisplay([this](FStringView CategoryName, const UE::ClientBandwidthDelegates::FDebugBandwidthAllocationSnapshot& Snapshot)
			{
				AddBandwidthAllocationToVisualizer(CategoryName, Snapshot);
			});
	}

	if (!ClearDebugTextHandle.IsValid())
	{
		ClearDebugTextHandle = IClientBandwidthGlobalDelegates::BindToClearDebugInfoForTick([this](FStringView CategoryName)
			{
				ClearCategory(CategoryName);
			});
	}

	if (!ConsoleAutocomplete.IsValid())
	{
		ConsoleAutocomplete = UConsole::RegisterConsoleAutoCompleteEntries.AddLambda([](TArray<FAutoCompleteCommand>& AutoCompleteList)
			{
				const UConsoleSettings* ConsoleSettings = GetDefault<UConsoleSettings>();

				AutoCompleteList.AddDefaulted();
				FAutoCompleteCommand& AutoCompleteCommand = AutoCompleteList.Last();

				AutoCompleteCommand.Command = TEXT("showdebug ClientBandwidth");
				AutoCompleteCommand.Desc = TEXT("Toggles display of Client Bandwidth Debug Information.");
				AutoCompleteCommand.Color = ConsoleSettings->AutoCompleteCommandColor;
			});
	}
}

void UClientBandwidthDebugVisualizer::Shutdown()
{
	IClientBandwidthGlobalDelegates::UnbindAllToTextAdditionForDebugDisplay(AddDebugTextHandle);
	IClientBandwidthGlobalDelegates::UnbindAllToBandwidthAllocationAdditionForDebugDisplay(AddDebugAllocationHandle);
	IClientBandwidthGlobalDelegates::UnbindAllToClearDebugInfoForTick(ClearDebugTextHandle);

	if (CurrentWorld.IsValid())
	{
		// We have a new world, but an old world reference
		CurrentWorld->RemoveOnActorSpawnedHandler(OnActorSpawnedHandle);
	}

	FWorldDelegates::OnWorldInitializedActors.Remove(WorldActorInitialization);
	UConsole::RegisterConsoleAutoCompleteEntries.Remove(ConsoleAutocomplete);

	if (Instance)
	{
		Instance.Reset();
	}
}

void UClientBandwidthDebugVisualizer::ClientPlayerControllerCollection(bool bHasBegun)
{
	if (CurrentWorld.IsValid() && !IsRunningCommandlet())
	{
		// We are not guaranteed the controller passed is the first/clients controller
		if (APlayerController* ClientPC = Cast<APlayerController>(CurrentWorld->GetFirstPlayerController()))
		{
			if (ClientPlayerController.Get() != ClientPC)
			{
				ClientPlayerController = ClientPC;
			}
			else if (ClientPlayerController.Get() == ClientPC)
			{
				// we have already bound to this controller's HUD
				return;
			}

			AHUD* PlayerHUD = Cast<AHUD>(ClientPlayerController->GetHUD());

			if (PlayerHUD && !PlayerHUD->OnShowDebugInfo.IsBoundToObject(this))
			{
				PlayerHUD->OnShowDebugInfo.AddUObject(this, &UClientBandwidthDebugVisualizer::DisplayDebugInformation);

			}
		}
	}
}

void UClientBandwidthDebugVisualizer::ClearCategory(const FStringView& CategoryName)
{
	const FString CategoryString(CategoryName);
	TArray<UE::ClientBandwidthDebug::FDebugTextInformation>* DebugTextList = DebugPrintText.Find(CategoryString);
	if (DebugTextList)
	{
		DebugTextList->Empty();
	}

	DebugAllocationSnapshots.Remove(CategoryString);
}

void UClientBandwidthDebugVisualizer::DisplayDebugInformation(AHUD* HUD, UCanvas* Canvas, const FDebugDisplayInfo& DisplayInfo, float& YL, float& YPos)
{
	if (CBDV::GDebugDisplayYPosOverride != -1.0f)
	{
		YPos = CBDV::GDebugDisplayYPosOverride;
	}

	if (DisplayInfo.IsDisplayOn(CBDV::GDebugCategoryName))
	{
		const float DisplayScale = CBDV::GetDisplayScale();
		const float TextPadding = 5.0f * DisplayScale;
		UFont* Font = GEngine->GetMediumFont();
		float StartXPos = Canvas->DisplayDebugManager.GetXPos();
		float BoxMaxX = StartXPos;
		float BoxMinY = YPos;
		TArray<FCanvasTextItem> TextToDraw;

		FString TitleText = FString(CurrentCategory);
		TitleText += TEXT(" Debug Information:");

		const float ScaleDenominator = (static_cast<float>(Canvas->SizeY) * Canvas->GetDPIScale());
		const float MeasuredTextScale = (ScaleDenominator > 0.0f) ? static_cast<float>(Canvas->SizeX) / ScaleDenominator : 1.0f;
		const float BaseScaling = FMath::Max(MeasuredTextScale, 1.0f) * DisplayScale;
		float SafeScaling = BaseScaling;

		//Top Padding
		YPos += TextPadding;

		//Calculate Text positioning and space needed for background box for the title
		FCanvasTextItem TitleTextItem(FVector2D(StartXPos + TextPadding, YPos), FText::FromString(TitleText), Font, FColor::Yellow);
		TitleTextItem.Scale = FVector2D(SafeScaling, SafeScaling);
		TextToDraw.Add(TitleTextItem);

		float TitleTextWidth = 0.0f;
		float TitleTextHeight = 0.0f;
		HUD->GetTextSize(TitleText, TitleTextWidth, TitleTextHeight, Font, SafeScaling);

		BoxMaxX = (TitleTextWidth + StartXPos > BoxMaxX) ? TitleTextWidth + StartXPos : BoxMaxX;
		YPos += TitleTextHeight;

		// Calculate Text positioning and space needed for background box
		FString CurrentCategoryString = FString(CurrentCategory);
		TArray<UE::ClientBandwidthDebug::FDebugTextInformation>* DebugTextList = DebugPrintText.Find(CurrentCategoryString);
		if (!DebugTextList)
		{
			UE_LOGF(LogBandwidthDebugger, Error, "Bandwidth Debugger attempted to display with an invalid Current Category: %ls", *CurrentCategoryString);
			return;
		}

		for (UE::ClientBandwidthDebug::FDebugTextInformation& TextInfo : *DebugTextList)
		{
			float TextScaleToUse = (TextInfo.Scale != 0.0f) ? TextInfo.Scale : MeasuredTextScale;
			SafeScaling = FMath::Max(TextScaleToUse, 1.0f) * DisplayScale;

			if (TextInfo.bIsSubHeader)
			{
				YPos += YL * DisplayScale;
			}

			FCanvasTextItem TextItem(FVector2D(StartXPos + TextPadding, YPos), FText::FromString(TextInfo.Text), Font, TextInfo.TextColor);
			TextItem.Scale = FVector2D(SafeScaling, SafeScaling);
			TextToDraw.Add(TextItem);

			float TextWidth = 0.0f;
			float TextHeight = 0.0f;
			HUD->GetTextSize(TextInfo.Text, TextWidth, TextHeight, Font, SafeScaling);

			BoxMaxX = (TextWidth + StartXPos > BoxMaxX) ? TextWidth + StartXPos : BoxMaxX;
			YPos += TextHeight;
		}

		TArray<CBDV::AllocationChart::FColoredTile> ChartTiles;
		const TSharedPtr<const UE::ClientBandwidthDelegates::FDebugBandwidthAllocationSnapshot>* AllocationSnapshot = DebugAllocationSnapshots.Find(CurrentCategoryString);
		if (AllocationSnapshot && AllocationSnapshot->IsValid())
		{
			const CBDV::AllocationChart::FStackedBarChart Chart = CBDV::AllocationChart::BuildAllocationChart(**AllocationSnapshot);
			CBDV::AllocationChart::LayoutStackedBar(HUD, Font, BaseScaling, Chart, StartXPos, YPos, BoxMaxX, ChartTiles, TextToDraw);
		}

		BoxMaxX += TextPadding;
		YPos += TextPadding;

		// Send Draw Instructions
		UTexture* DefaultTexture = Cast<UTexture>(Canvas->DefaultTexture.Get());
		Canvas->SetDrawColor(FColor(0,0,0,192));
		Canvas->DrawTile(DefaultTexture, StartXPos, BoxMinY, BoxMaxX, YPos - BoxMinY, 0.0f, 0.0f, 1.0f, 1.0f, EBlendMode::BLEND_Translucent);

		for (const CBDV::AllocationChart::FColoredTile& Tile : ChartTiles)
		{
			Canvas->SetDrawColor(Tile.Color);
			Canvas->DrawTile(DefaultTexture, Tile.X, Tile.Y, Tile.Width, Tile.Height, 0.0f, 0.0f, 1.0f, 1.0f, EBlendMode::BLEND_Translucent);
		}

		Canvas->SetDrawColor(FColor::White);

		for (FCanvasTextItem& TextItem : TextToDraw)
		{
			Canvas->DrawItem(TextItem);
		}
	}
}

void UClientBandwidthDebugVisualizer::AddDebugMessageToVisualizer(FStringView CategoryName, FStringView TextToPrint, float Scale, FColor Color, bool bIsSubHeader)
{
	TArray<UE::ClientBandwidthDebug::FDebugTextInformation>& TextList = DebugPrintText.FindOrAdd(FString(CategoryName));
	UE::ClientBandwidthDebug::FDebugTextInformation TextInfo;
	TextInfo.Text = FString(TextToPrint); 
	TextInfo.Scale = Scale;
	TextInfo.TextColor = Color;
	TextInfo.bIsSubHeader = bIsSubHeader;
	TextList.Add(TextInfo);

	if (CurrentCategory.IsEmpty())
	{
		// Makes sure the String VIew is the stored string in DebugPrintText
		CurrentCategory = *DebugPrintText.FindKey(TextList);
	}
}

void UClientBandwidthDebugVisualizer::AddBandwidthAllocationToVisualizer(FStringView CategoryName, const UE::ClientBandwidthDelegates::FDebugBandwidthAllocationSnapshot& Snapshot)
{
	const FString CategoryString(CategoryName);
	DebugAllocationSnapshots.Add(CategoryString, MakeShared<const UE::ClientBandwidthDelegates::FDebugBandwidthAllocationSnapshot>(Snapshot));

	// The category needs a text entry, even an empty one, so it can be cycled to and displayed
	DebugPrintText.FindOrAdd(CategoryString);
	if (CurrentCategory.IsEmpty())
	{
		CurrentCategory = DebugPrintText.Get(DebugPrintText.FindId(CategoryString)).Key;
	}
}

void UClientBandwidthDebugVisualizer::CycleToNextCategory(const FString& JumpCategory)
{
	if ((!JumpCategory.IsEmpty() && DebugPrintText.Find(JumpCategory)))
	{
		CurrentCategory = JumpCategory;
	}
	else
	{
		TArray<FString> CategoryList;
		DebugPrintText.GetKeys(CategoryList);
		if (!CategoryList.IsEmpty())
		{
			int32 CurrentIndex = CategoryList.IndexOfByKey(CurrentCategory);

			if (CurrentIndex == INDEX_NONE)
			{
				CurrentIndex = 0;
			}

			int32 NextIndex = (CurrentIndex + 1) % CategoryList.Num();
			FSetElementId NextCategoryId = DebugPrintText.FindId(CategoryList[NextIndex]);
			CurrentCategory = DebugPrintText.Get(NextCategoryId).Key;
		}
	}
}