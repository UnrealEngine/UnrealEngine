// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StateStream/StateStreamStatRenderer.h"
#include "StateStream/StateStreamSubsystem.h"
#include "StateStreamDebugRenderer.h"
#include "Engine/World.h"
#include "UnrealClient.h"
#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "HAL/IConsoleManager.h"
#include "Misc/DelayedAutoRegister.h"
#include "StateStreamInterface.h"
#include "StateStreamManager.h"
#include "StateStreamTypeId.h"
#include "StateStream/StateStreamTypes.h"
#include "Engine/Engine.h"

namespace UE::StateStream::Private
{
	/** IStateStreamDebugRenderer implementation for the stat system (FCanvas-based with alternating row backgrounds).
	 *  Matches the visual style of StatsRender2 (stat groups like stat chaos). */
	class FStateStreamStatRenderer : public IStateStreamDebugRenderer
	{
	public:
		FStateStreamStatRenderer(FCanvas* InCanvas, FViewport* InViewport, float InX, float InStartY);

		//~ Begin IStateStreamDebugRenderer interface
		virtual void DrawText(const FStringView& Text, const FColor& Color) override;
		virtual void DrawRow(TConstArrayView<FStringView> Values, const FColor& LabelColor,
			const FColor& ValueColor, int32 Repetition = 1) override;
		virtual void DrawHeader(TConstArrayView<FStringView> ColumnNames, const FColor& Color,
			int32 Repetition = 1) override;
		//~ End IStateStreamDebugRenderer interface

		/** Draw a group name line (no background, no columns) */
		void DrawGroupName(const FStringView& Text, const FColor& Color);

		/** Get the Y value if multiple stat are displayed */
		float GetY() const
		{
			return Y;
		}

	private:
		/** Draw the alternating-color striped background rectangle behind the current row.
		 *  Uses RowIndex parity to pick the background color. Width is the pixel width
		 *  covered by the row's columns (see ComputeRowWidth). */
		void DrawRowBackground(float Width) const;

		/** Compute the total pixel width of a row given the number of values and the
		 *  group repetition count. Matches the layout used by DrawRow/DrawHeader so the
		 *  background tile aligns with the text. */
		float ComputeRowWidth(int32 NumValues, int32 Repetition) const;

		/** Canvas we draw into; lifetime managed by the caller of RenderStatStateStream. */
		FCanvas* Canvas;

		/** Font picked once in the ctor based on viewport size (tiny vs. small). */
		const UFont* Font;

		/** Left edge of the stat block in canvas pixels. Constant after construction. */
		float X;

		/** Current vertical cursor in canvas pixels. Advances by LineHeight after each
		 *  DrawText / DrawRow call so successive rows stack downward. */
		float Y;

		/** Zero-based row counter used to pick the alternating background color. Bumped
		 *  on every DrawText / DrawRow (not DrawHeader, which has no background). */
		int32 RowIndex;

		/** Height of one row in canvas pixels, derived from Font->GetMaxCharHeight(). */
		float LineHeight;

		/** Pixel width reserved for the name (leftmost) column in each group.
		 *  Computed in the ctor from Font + a fixed character count. */
		int32 AfterNameColumnOffset;

		/** Pixel width reserved for each data column after the name column. */
		int32 InterColumnOffset;

		/** Total number of values in the most recently drawn header row, cached so that
		 *  subsequent DrawText calls can size their background to match. */
		int32 CurrentNumDataColumns = 6;

		/** Group-repetition count from the most recent DrawHeader, cached for the same
		 *  reason as CurrentNumDataColumns. */
		int32 CurrentRepetition = 1;

		/** Vertical pixel offset applied to the row background tile so it sits slightly
		 *  below the text baseline (matches StatsRender2's visual alignment). */
		static constexpr float BackgroundYOffset = 2.0f;
	};

	FStateStreamStatRenderer::FStateStreamStatRenderer(FCanvas* InCanvas, FViewport* InViewport, float InX, float InStartY)
			: Canvas(InCanvas), X(InX), Y(InStartY), RowIndex(0)
	{
		// Match StatsRender2 font selection: use viewport size divided by DPI scale (same as StatsRender2)
		const float DPIScale = InCanvas->GetDPIScale();
		const int32 ViewportWidth = static_cast<int32>(InViewport->GetSizeXY().X / DPIScale);
		const bool bUseTinyFont = ViewportWidth < 1280;
		Font = bUseTinyFont ? GEngine->GetTinyFont() : GEngine->GetSmallFont();
		LineHeight = Font->GetMaxCharHeight();

		// StatsRender2 uses MaxDisplayedChars from GStatFonts: Tiny=40, Small=72
		const int32 NameChars = bUseTinyFont ? 40 : 72;
		const int32 DataChars = bUseTinyFont ? 7 : 8;

		int32 Unused = 0;
		int32 NameWidth = 0;
		int32 DataWidth = 0;
		StringSize(Font, NameWidth, Unused, FString::ChrN(NameChars, TEXT('S')));
		StringSize(Font, DataWidth, Unused, FString::ChrN(DataChars, TEXT('W')));
		AfterNameColumnOffset = NameWidth;
		InterColumnOffset = DataWidth;
	}

	void FStateStreamStatRenderer::DrawText(const FStringView& Text, const FColor& Color)
	{
		DrawRowBackground(ComputeRowWidth(CurrentNumDataColumns, CurrentRepetition));
		Canvas->DrawShadowedString(X, Y, Text, Font, Color.ReinterpretAsLinear());
		Y += LineHeight;
		RowIndex++;
	}

	void FStateStreamStatRenderer::DrawRow(TConstArrayView<FStringView> Values, const FColor& LabelColor, const FColor& ValueColor, int32 Repetition)
	{
		const int32 ColsPerGroup = Values.Num() / FMath::Max(1, Repetition);
		// Group width + extra InterColumnOffset gap between groups for readability
		const int32 GroupWidth = AfterNameColumnOffset + InterColumnOffset * FMath::Max(0, ColsPerGroup - 1);
		const int32 GroupStride = GroupWidth + (Repetition > 1 ? InterColumnOffset : 0);

		DrawRowBackground(ComputeRowWidth(Values.Num(), Repetition));

		float GroupX = X;
		for (int32 Group = 0; Group < Repetition; ++Group)
		{
			const int32 BaseIndex = Group * ColsPerGroup;

			// First column of each group: left-justified (name column)
			if (BaseIndex < Values.Num())
			{
				Canvas->DrawShadowedString(GroupX, Y, Values[BaseIndex], Font, LabelColor.ReinterpretAsLinear());
			}

			// Remaining columns: right-justified (data columns)
			float CurrentX = GroupX + AfterNameColumnOffset;
			for (int32 Column = 1; Column < ColsPerGroup && (BaseIndex + Column) < Values.Num(); ++Column)
			{
				int32 TextWidth = 0;
				int32 TextHeight = 0;
				StringSize(Font, TextWidth, TextHeight, Values[BaseIndex + Column]);
				Canvas->DrawShadowedString(CurrentX + InterColumnOffset - TextWidth, Y, Values[BaseIndex + Column], Font, ValueColor.ReinterpretAsLinear());
				CurrentX += InterColumnOffset;
			}

			GroupX += GroupStride;
		}

		Y += LineHeight;
		RowIndex++;
	}

	void FStateStreamStatRenderer::DrawHeader(TConstArrayView<FStringView> ColumnNames, const FColor& Color, int32 Repetition)
	{
		if (ColumnNames.IsEmpty())
		{
			return;
		}

		// ColumnNames is one group, tiled Repetition times
		// Remember layout for subsequent DrawText background width
		const int32 ColsPerGroup = ColumnNames.Num();
		CurrentNumDataColumns = ColsPerGroup * Repetition;
		CurrentRepetition = Repetition;

		const int32 GroupWidth = AfterNameColumnOffset + InterColumnOffset * FMath::Max(0, ColsPerGroup - 1);
		const int32 GroupStride = GroupWidth + (Repetition > 1 ? InterColumnOffset : 0);

		float GroupX = X;
		for (int32 Group = 0; Group < Repetition; ++Group)
		{
			// First column: left-justified (name column)
			Canvas->DrawShadowedString(GroupX, Y, ColumnNames[0], Font, Color.ReinterpretAsLinear());

			// Remaining columns: right-justified (data columns)
			float CurrentX = GroupX + AfterNameColumnOffset;
			for (int32 Column = 1; Column < ColsPerGroup; ++Column)
			{
				int32 TextWidth = 0;
				int32 TextHeight = 0;
				StringSize(Font, TextWidth, TextHeight, ColumnNames[Column]);
				Canvas->DrawShadowedString(CurrentX + InterColumnOffset - TextWidth, Y, ColumnNames[Column], Font, Color.ReinterpretAsLinear());
				CurrentX += InterColumnOffset;
			}

			GroupX += GroupStride;
		}

		Y += LineHeight + LineHeight / 3.0f; // Extra spacing after header, matching StatsRender2
	}

	void FStateStreamStatRenderer::DrawGroupName(const FStringView& Text, const FColor& Color)
	{
		Canvas->DrawShadowedString(X, Y, Text, Font, Color.ReinterpretAsLinear());
		Y += LineHeight;
	}

	float FStateStreamStatRenderer::ComputeRowWidth(int32 NumValues, int32 Repetition) const
	{
		const int32 ColsPerGroup = NumValues / FMath::Max(1, Repetition);
		const int32 GroupWidth = AfterNameColumnOffset + InterColumnOffset * FMath::Max(0, ColsPerGroup - 1);
		const int32 GapWidth = (Repetition > 1) ? InterColumnOffset : 0;
		return static_cast<float>(Repetition * GroupWidth + FMath::Max(0, Repetition - 1) * GapWidth);
	}

	void FStateStreamStatRenderer::DrawRowBackground(float Width) const
	{
		static constexpr FLinearColor BackgroundColors[2] = {
			FLinearColor(0.05f, 0.05f, 0.05f, 0.92f),
			FLinearColor(0.02f, 0.02f, 0.02f, 0.88f)
		};

		FCanvasTileItem BackgroundTile(
			FVector2D(X, Y + BackgroundYOffset),
			FVector2D(Width, LineHeight),
			BackgroundColors[RowIndex & 1]);
		BackgroundTile.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(BackgroundTile);
	}
}

namespace UE::StateStream
{
	int32 RenderStatStateStream(UWorld* World, FViewport* Viewport, FCanvas* Canvas,
		int32 X, int32 Y, const FVector* ViewLocation, const FRotator* ViewRotation)
	{
		if (World && World->GetSubsystem<UStateStreamSubsystem>())
		{
			if (TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> StateStreamManager =
				World->GetSubsystem<UStateStreamSubsystem>()->GetStreamManager())
			{
				// Stamp the current frame so render-command enqueues (on this and the next
				// frame) record their tags; AddDebugElements bails out otherwise. Only where the
				// counts get drawn and reset, so nothing is counted while state stream is disabled.
				IStateStreamDebugRenderer::GetDebugElements().MarkActive();
				IStateStreamDebugRenderer::GetDebugTimings().MarkActive();

				Private::FStateStreamStatRenderer StatRenderer(Canvas, Viewport, static_cast<float>(X), static_cast<float>(Y));

				// Group name (no background, matching stat system style)
				StatRenderer.DrawGroupName(FStringView(TEXT("StateStream [STATGROUP_StateStream]")), FColor::White);

				// The producers' and consumers' timings, before the streams
				IStateStreamDebugRenderer::GetDebugTimings().DrawDebugTimings(StatRenderer);

				// Only the game lane: its producer runs on this thread, so its producer proxies are safe to read here.
				for (IStateStream* Stream : StateStreamManager->GetStateStreams(GetProducerTypeId<UE::StateStream::FGameProducerType>()))
				{
					Stream->GetProducerProxy().RenderDebugData(StatRenderer);
				}

				// Render commands debug elements
				IStateStreamDebugRenderer::GetDebugElements().DrawDebugElements(TEXT("RenderCommands"), StatRenderer);
				IStateStreamDebugRenderer::GetDebugElements().ResetDebugElements();

				return static_cast<int32>(StatRenderer.GetY());
			}
		}
		return Y;
	}

	/**
	 * Stat toggle callback for 'stat statestream'.
	 *  Called on every 'stat statestream [args]' invocation. The engine tracks on/off
	 *  state internally, so we only use this to plumb an optional stream-name filter
	 *  into r.StateStream.DebugExpand.
	 *    stat statestream             -> no CVar change (engine toggles overlay)
	 *    stat statestream *           -> CVar = "*"       (expand every stream)
	 *    stat statestream Primitive   -> CVar = "Primitive" (expand the streams whose name contains it)
	 *    stat statestream Prim,Light  -> CVar = "Prim,Light"
	 *  A filter set here persists like any console-set CVar, until it is set again.
	 */
	bool ToggleStatStateStream(UWorld* World, FCommonViewportClient* ViewportClient, const TCHAR* Stream)
	{
		if (Stream != nullptr)
		{
			FString StreamArg(Stream);
			StreamArg.TrimStartAndEndInline();
			if (!StreamArg.IsEmpty())
			{
				CVarStateStreamDebugExpand.AsVariable()->Set(*StreamArg, ECVF_SetByConsole);
			}
		}
		return true;
	}
}

/**
 * Process-scoped registration of the 'stat statestream' engine stat.
 *  UEngine::EngineStats lives on GEngine, so a single registration covers every
 *  world in the process. FDelayedAutoRegisterHelper fires once at EndOfEngineInit,
 *  which is after GEngine is constructed. No paired unregister: the stat array is
 *  owned by GEngine and dies with it at shutdown. */
static const FDelayedAutoRegisterHelper GStateStreamStatRegistrar(
	EDelayedRegisterRunPhase::EndOfEngineInit,
	[]
	{
		if (GEngine)
		{
			static const FName StatName("STAT_StateStream");
			GEngine->AddEngineStat(
				StatName,
				FName("STATCAT_StateStream"),
				NSLOCTEXT("StateStream", "StatStateStreamDescription", "State Stream debug information"),
				UEngine::FEngineStatRender::CreateStatic(&UE::StateStream::RenderStatStateStream),
				UEngine::FEngineStatToggle::CreateStatic(&UE::StateStream::ToggleStatStateStream),
				false);
		}
	});
