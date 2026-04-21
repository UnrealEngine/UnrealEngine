// Copyright Epic Games, Inc. All Rights Reserved.

#include "VEUVDebugPanel.h"
#include "Async/Async.h"
#include "DrawDebugHelpers.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/SBoxPanel.h"
#include "Rendering/DrawElementTypes.h"
#include "Styling/CoreStyle.h"
#include "Engine/Engine.h"
#include "Editor.h"
#include "LevelEditorViewport.h"

namespace
{
	float UVPhase(float X)
	{
		float P1 = FMath::Cos(PI / 2.0f + X * PI * 10.0f);
		float P2 = FMath::Pow(FMath::Cos(PI + X * PI * 20.0f), 20.0f);
		return FMath::Max(0.0f, P1 * P2);
	}

	FColor UVToColor(FVector2f UV)
	{
		float Phase = FMath::Max(UVPhase(UV.X * 20), UVPhase(UV.Y * 20));
		FLinearColor Base(UV.X, UV.Y, 0.0f, 1.0f);
		FLinearColor Grid(0.75f, 0.75f, 0.75f, 1.0f);
		FLinearColor Result = FMath::Lerp(Base, Grid, Phase);
		return Result.ToFColor(true);
	}

	uint32 MurmurMix(uint32 Hash)
	{
		Hash ^= Hash >> 16;
		Hash *= 0x85ebca6b;
		Hash ^= Hash >> 13;
		Hash *= 0xc2b2ae35;
		Hash ^= Hash >> 16;
		return Hash;
	}

	FColor ChartToColor(int32 Index)
	{
		if (Index == INDEX_NONE)
		{
			return FColor::Black;
		}
	
		uint32 Hash = MurmurMix(static_cast<uint32>(Index) + 1);
		
		return FColor(
			static_cast<uint8>((Hash >> 0) & 0xFF),
			static_cast<uint8>((Hash >> 8) & 0xFF),
			static_cast<uint8>((Hash >> 16) & 0xFF),
			255
		);
	}
}

void SVEUVViewport::Construct(const FArguments&)
{
	SetClipping(EWidgetClipping::ClipToBounds);
}

void SVEUVViewport::BuildMesh(TSharedPtr<VEUV::FDebugCapture> InCapture, EVEUVVisualizationMode Mode)
{
	Capture = InCapture;
	const VEUV::FResult& Result = Capture->Result;

	// Build per-vertex colors
	TArray<FColor> VertexColors;
	VertexColors.SetNumZeroed(Result.VertexUVs.Num());

	if (Mode == EVEUVVisualizationMode::Charts)
	{
		bool bHasSelection = (LastHit.ChartIndex != INDEX_NONE);

		for (int32 i = 0; i < Result.OutputMesh.Faces.Num(); i++)
		{
			const FIntVector& Face = Result.OutputMesh.Faces[i];
			int32 ChartIdx = Result.FaceChartIndices.IsValidIndex(i) ? Result.FaceChartIndices[i] : INDEX_NONE;
			FColor Color = ChartToColor(ChartIdx);

			if (bHasSelection && ChartIdx != LastHit.ChartIndex)
			{
				Color.R = Color.R / 4;
				Color.G = Color.G / 4;
				Color.B = Color.B / 4;
			}

			VertexColors[Face.X] = Color;
			VertexColors[Face.Y] = Color;
			VertexColors[Face.Z] = Color;
		}
	}
	else
	{
		// Just visualize the UVs
		for (int32 i = 0; i < Result.VertexUVs.Num(); i++)
		{
			VertexColors[i] = UVToColor(Result.VertexUVs[i]);
		}
	}

	// Build vertex buffer
	Vertices.SetNumUninitialized(Result.VertexUVs.Num());
	for (int32 i = 0; i < Result.VertexUVs.Num(); i++)
	{
		Vertices[i] = { Result.VertexUVs[i], VertexColors[i] };
	}

	// Build index buffer
	Indices.SetNumUninitialized(Result.OutputMesh.Faces.Num() * 3);
	for (int32 i = 0; i < Result.OutputMesh.Faces.Num(); i++)
	{
		const FIntVector& Face = Result.OutputMesh.Faces[i];
		Indices[i * 3 + 0] = static_cast<uint32>(Face.X);
		Indices[i * 3 + 1] = static_cast<uint32>(Face.Y);
		Indices[i * 3 + 2] = static_cast<uint32>(Face.Z);
	}
}

void SVEUVViewport::ClearMeshData()
{
	Vertices.Reset();
	Indices.Reset();
	Capture.Reset();
}

void SVEUVViewport::FitToContent()
{
	ViewOffset = FVector2f(0.0f, 0.0f);
	ViewZoom = 1.0f;

	if (Vertices.IsEmpty())
	{
		return;
	}

	FVector2f UVMin(0.0f, 0.0f);
	FVector2f UVMax(1.0f, 1.0f);

	for (const FMeshVertex& V : Vertices)
	{
		UVMin.X = FMath::Min(UVMin.X, V.UV.X);
		UVMin.Y = FMath::Min(UVMin.Y, V.UV.Y);
		UVMax.X = FMath::Max(UVMax.X, V.UV.X);
		UVMax.Y = FMath::Max(UVMax.Y, V.UV.Y);
	}

	FVector2f UVExtent = UVMax - UVMin;
	if (UVExtent.X < FLT_EPSILON || UVExtent.Y < FLT_EPSILON)
	{
		return;
	}

	FVector2f LocalSize(GetCachedGeometry().GetLocalSize().X, GetCachedGeometry().GetLocalSize().Y);
	float Scale = FMath::Max(1.0f, FMath::Min(LocalSize.X, LocalSize.Y));
	float NormWidth = LocalSize.X / Scale;
	float NormHeight = LocalSize.Y / Scale;

	constexpr float Margin = 0.05f;
	float AvailableWidth = NormWidth - Margin * 2.0f;
	float AvailableHeight = NormHeight - Margin * 2.0f;

	ViewZoom = FMath::Max(0.01f, FMath::Min(AvailableWidth / UVExtent.X, AvailableHeight / UVExtent.Y));
	ViewOffset.X = Margin - UVMin.X * ViewZoom;
	ViewOffset.Y = Margin - UVMin.Y * ViewZoom;
}

bool SVEUVViewport::HitTest(const FGeometry& Geometry, FVector2f ScreenPos, FVEUVHitResult& OutHit) const
{
	if (!Capture.IsValid() || Indices.IsEmpty())
	{
		return false;
	}

	float Scale = FMath::Max(1.0f, FMath::Min(Geometry.GetLocalSize().X, Geometry.GetLocalSize().Y));
	FVector2f Local = FVector2f(Geometry.AbsoluteToLocal(FVector2D(ScreenPos.X, ScreenPos.Y)));
	FVector2f Norm = Local / Scale;
	FVector2f UV = (Norm - ViewOffset) / ViewZoom;

	OutHit.UV = UV;

	const TArray<FIntVector>& Faces = Capture->Result.OutputMesh.Faces;
	const TArray<FVector2f>& UVs = Capture->Result.VertexUVs;

	for (int32 i = 0; i < Faces.Num(); i++)
	{
		const FIntVector& Face = Faces[i];

		FVector Bary = FMath::GetBaryCentric2D(
			FVector2D(UV),
			FVector2D(UVs[Face.X]),
			FVector2D(UVs[Face.Y]),
			FVector2D(UVs[Face.Z])
		);

		if (Bary.X >= 0.0f && Bary.Y >= 0.0f && Bary.Z >= 0.0f)
		{
			OutHit.FaceIndex = i;
			OutHit.ChartIndex = Capture->Result.FaceChartIndices.IsValidIndex(i) ? Capture->Result.FaceChartIndices[i] : INDEX_NONE;
			return true;
		}
	}

	return false;
}

int32 SVEUVViewport::DrawGrid(
	FSlateWindowElementList& OutDrawElements,
	int32 LayerId,
	float Scale,
	FVector2f Origin,
	FVector2f AbsOrigin,
	FVector2f ViewportSize) const
{
	auto DrawLine = [&](FVector2f A, FVector2f B, const FLinearColor& Color, float Thickness = 1.0f)
	{
		FSlateDrawElement::MakeLines(
			OutDrawElements, LayerId, FPaintGeometry(),
			{ FVector2D(A), FVector2D(B) }, 
			ESlateDrawEffect::None, Color, true, Thickness
		);
	};
	
	// Bounds min
	FVector2f ViewMin;
	ViewMin.X = ((AbsOrigin.X - Origin.X) / Scale - ViewOffset.X) / ViewZoom;
	ViewMin.Y = ((AbsOrigin.Y - Origin.Y) / Scale - ViewOffset.Y) / ViewZoom;
	
	// Bounds max
	FVector2f ViewMax;
	ViewMax.X = ((AbsOrigin.X + ViewportSize.X - Origin.X) / Scale - ViewOffset.X) / ViewZoom;
	ViewMax.Y = ((AbsOrigin.Y + ViewportSize.Y - Origin.Y) / Scale - ViewOffset.Y) / ViewZoom;

	float Extent = FMath::Max(ViewMax.X - ViewMin.X, ViewMax.Y - ViewMin.Y);
	
	// Standard pacing
	float StepPacing = Extent / 16.0f;
	float GridStep = FMath::Pow(10.0f, FMath::FloorToFloat(FMath::LogX(10.0f, StepPacing)));
	
	// Entirely arbitrary "niceness"
	if (StepPacing / GridStep > 5.0f)
	{
		GridStep *= 5.0f;
	}
	else if (StepPacing / GridStep > 2.0f)
	{
		GridStep *= 2.0f;
	}

	FLinearColor GridColor(0.15f, 0.15f, 0.15f, 1.0f);
	FLinearColor UnitBoxColor(0.4f, 0.4f, 0.4f, 1.0f);
	FLinearColor XAxisColor = FLinearColor::Red;
	FLinearColor YAxisColor = FLinearColor::Green;

	// Horizontal grid lines
	for (float X = FMath::FloorToFloat(ViewMin.X / GridStep) * GridStep; X <= ViewMax.X; X += GridStep)
	{
		DrawLine(UVToScreen(FVector2f(X, ViewMin.Y), Scale, Origin), UVToScreen(FVector2f(X, ViewMax.Y), Scale, Origin), GridColor);
	}

	// Vertical grid lines
	for (float Y = FMath::FloorToFloat(ViewMin.Y / GridStep) * GridStep; Y <= ViewMax.Y; Y += GridStep)
	{
		DrawLine(UVToScreen(FVector2f(ViewMin.X, Y), Scale, Origin), UVToScreen(FVector2f(ViewMax.X, Y), Scale, Origin), GridColor);
	}

	// UV 0-1 corners
	FVector2f C00 = UVToScreen(FVector2f(0, 0), Scale, Origin);
	FVector2f C10 = UVToScreen(FVector2f(1, 0), Scale, Origin);
	FVector2f C11 = UVToScreen(FVector2f(1, 1), Scale, Origin);
	FVector2f C01 = UVToScreen(FVector2f(0, 1), Scale, Origin);
	DrawLine(C00, C10, UnitBoxColor, 2.0f);
	DrawLine(C10, C11, UnitBoxColor, 2.0f);
	DrawLine(C11, C01, UnitBoxColor, 2.0f);
	DrawLine(C01, C00, UnitBoxColor, 2.0f);

	// X-Axis
	DrawLine(UVToScreen(FVector2f(ViewMin.X, 0), Scale, Origin), UVToScreen(FVector2f(ViewMax.X, 0), Scale, Origin), XAxisColor, 1.5f);

	// Y-Axis
	DrawLine(UVToScreen(FVector2f(0, ViewMin.Y), Scale, Origin), UVToScreen(FVector2f(0, ViewMax.Y), Scale, Origin), YAxisColor, 1.5f);

	return LayerId + 1;
}

int32 SVEUVViewport::OnPaint(
	const FPaintArgs& Args, const FGeometry& AllottedGeometry,
	const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
	int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled
) const
{
	if (Vertices.IsEmpty() || !Capture.IsValid())
	{
		return LayerId;
	}

	FVector2f AbsOrigin(AllottedGeometry.AbsolutePosition.X, AllottedGeometry.AbsolutePosition.Y);
	FVector2f AbsSize(AllottedGeometry.GetAbsoluteSize().X, AllottedGeometry.GetAbsoluteSize().Y);
	
	// Use min dimension for 1:1 aspect ratio, but center in the full viewport
	float Scale = FMath::Min(AbsSize.X, AbsSize.Y);
	if (Scale < 1.0f)
	{
		return LayerId;
	}

	FVector2f Origin(AllottedGeometry.AbsolutePosition.X, AllottedGeometry.AbsolutePosition.Y);

	// Pass full viewport size so grid can extend beyond the square
	LayerId = DrawGrid(OutDrawElements, LayerId, Scale, Origin, AbsOrigin, AbsSize);

	// We render the UVs as a single vertex set
	TArray<FSlateVertex> SlateVerts;
	SlateVerts.SetNumUninitialized(Vertices.Num());

	// Build slate vertices
	for (int32 i = 0; i < Vertices.Num(); i++)
	{
		const FMeshVertex& Vertex = Vertices[i];

		FVector2f ScreenPos = UVToScreen(Vertex.UV, Scale, Origin);
		
		FSlateVertex& SlateVertex = SlateVerts[i];
		SlateVertex.Position.X = ScreenPos.X;
		SlateVertex.Position.Y = ScreenPos.Y;
		SlateVertex.TexCoords[0] = 0.0f;
		SlateVertex.TexCoords[1] = 0.0f;
		SlateVertex.TexCoords[2] = 1.0f;
		SlateVertex.TexCoords[3] = 1.0f;
		SlateVertex.Color = Vertex.Color;
		SlateVertex.MaterialTexCoords = FVector2f(0.0f, 0.0f);
		SlateVertex.PixelSize[0] = 1;
		SlateVertex.PixelSize[1] = 1;
	}

	// Get default resource
	const FSlateBrush*   WhiteBrush     = FCoreStyle::Get().GetDefaultBrush();
	FSlateResourceHandle ResourceHandle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(*WhiteBrush);

	// Render it
	FSlateDrawElement::MakeCustomVerts(
		OutDrawElements, LayerId, ResourceHandle,
		SlateVerts, Indices,
		nullptr, 0, 0,
		ESlateDrawEffect::PreMultipliedAlpha
	);
	
	// Draw per-chart EV lines
	for (const VEUV::FDebugCapture::FChartEVDebug& EV : Capture->ChartEVs)
	{
		FVector2f Center = UVToScreen(EV.Mean, Scale, Origin);
		FVector2f End0 = UVToScreen(EV.Mean + EV.EV0, Scale, Origin);
		FVector2f End1 = UVToScreen(EV.Mean + EV.EV1, Scale, Origin);

		FSlateDrawElement::MakeLines(
			OutDrawElements, LayerId + 1, FPaintGeometry(),
			{ FVector2D(Center), FVector2D(End0) }, 
			ESlateDrawEffect::None, FLinearColor(0, 1, 1), true, 2.0f
		);
		
		FSlateDrawElement::MakeLines(
			OutDrawElements, LayerId + 1, FPaintGeometry(),
			{ FVector2D(Center), FVector2D(End1) }, 
			ESlateDrawEffect::None, FLinearColor(1, 0, 1), true, 2.0f
		);
	}

	// Draw hit point crosshair
	if (LastHit.FaceIndex != INDEX_NONE)
	{
		FVector2f HitScreen = UVToScreen(LastHit.UV, Scale, Origin);
		
		constexpr float Arm = 8.0f;
		FSlateDrawElement::MakeLines(
			OutDrawElements, LayerId + 2, FPaintGeometry(),
			{ FVector2D(HitScreen.X - Arm, HitScreen.Y), FVector2D(HitScreen.X + Arm, HitScreen.Y) },
			ESlateDrawEffect::None, FLinearColor::White, true, 2.0f
		);
		
		FSlateDrawElement::MakeLines(
			OutDrawElements, LayerId + 2, FPaintGeometry(),
			{ FVector2D(HitScreen.X, HitScreen.Y - Arm), FVector2D(HitScreen.X, HitScreen.Y + Arm) },
			ESlateDrawEffect::None, FLinearColor::White, true, 2.0f
		);
	}
	
	return LayerId + 3;
}

FVector2D SVEUVViewport::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	return FVector2D(FLT_MAX, FLT_MAX);
}

FReply SVEUVViewport::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	// Hit test
	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		FVector2f ScreenPos(MouseEvent.GetScreenSpacePosition().X, MouseEvent.GetScreenSpacePosition().Y);
		
		FVEUVHitResult Hit;
		if (HitTest(MyGeometry, ScreenPos, Hit))
		{
			LastHit = Hit;
		}
		else
		{
			LastHit = FVEUVHitResult();
		}
		
		OnSelectionChanged.ExecuteIfBound(LastHit);
		bIsDraggingSelection = true;
		
		return FReply::Handled().CaptureMouse(SharedThis(this));
	}

	// Pan
	if (MouseEvent.GetEffectingButton() == EKeys::MiddleMouseButton ||
		MouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
	{
		bIsPanning = true;
		PanStart = FVector2f(MouseEvent.GetScreenSpacePosition().X, MouseEvent.GetScreenSpacePosition().Y);
		PanOffsetStart = ViewOffset;
		
		return FReply::Handled().CaptureMouse(SharedThis(this));
	}

	return FReply::Unhandled();
}

FReply SVEUVViewport::OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		FVector2f ScreenPos(MouseEvent.GetScreenSpacePosition().X, MouseEvent.GetScreenSpacePosition().Y);
		
		FVEUVHitResult Hit;
		if (HitTest(MyGeometry, ScreenPos, Hit))
		{
			LastHit = Hit;
			OnSelectionChanged.ExecuteIfBound(LastHit);
			OnDoubleClick.ExecuteIfBound(LastHit);
		}
		
		return FReply::Handled();
	}

	return FReply::Unhandled();
}

FReply SVEUVViewport::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (bIsPanning)
	{
		bIsPanning = false;
		return FReply::Handled().ReleaseMouseCapture();
	}

	if (bIsDraggingSelection)
	{
		bIsDraggingSelection = false;
		return FReply::Handled().ReleaseMouseCapture();
	}
	
	return FReply::Unhandled();
}

FReply SVEUVViewport::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	// Hit handler
	if (bIsDraggingSelection)
	{
		FVector2f ScreenPos(MouseEvent.GetScreenSpacePosition().X, MouseEvent.GetScreenSpacePosition().Y);
		
		FVEUVHitResult Hit;
		if (HitTest(MyGeometry, ScreenPos, Hit))
		{
			LastHit = Hit;
		}
		else
		{
			LastHit = FVEUVHitResult();
		}
		
		OnSelectionChanged.ExecuteIfBound(LastHit);
		Invalidate(EInvalidateWidgetReason::Paint);
		
		return FReply::Handled();
	}

	// Pan handler
	if (bIsPanning)
	{
		FVector2f Current(MouseEvent.GetScreenSpacePosition().X, MouseEvent.GetScreenSpacePosition().Y);
		float Scale = FMath::Max(1.0f, FMath::Min(MyGeometry.GetLocalSize().X, MyGeometry.GetLocalSize().Y));

		FVector2f Delta = (Current - PanStart) / (Scale * MyGeometry.Scale);
		ViewOffset = PanOffsetStart + Delta;
		return FReply::Handled();
	}
	
	return FReply::Unhandled();
}


static FVector2f ScreenToNormalized(const FGeometry& Geometry, FVector2f ScreenPos)
{
	FVector2f Local = FVector2f(Geometry.AbsoluteToLocal(FVector2D(ScreenPos.X, ScreenPos.Y)));
	float Scale = FMath::Max(1.0f, FMath::Min(Geometry.GetLocalSize().X, Geometry.GetLocalSize().Y));
	return Local / Scale;
}

FReply SVEUVViewport::OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{	
	FVector2f NormPos = ScreenToNormalized(MyGeometry, FVector2f(MouseEvent.GetScreenSpacePosition()));
	FVector2f UVBefore = (NormPos - ViewOffset) / ViewZoom;

	float ZoomDelta = MouseEvent.GetWheelDelta() > 0 ? 1.1f : 1.0f / 1.1f;
	ViewZoom = FMath::Clamp(ViewZoom * ZoomDelta, 0.01f, 1000.0f);

	ViewOffset = NormPos - UVBefore * ViewZoom;

	return FReply::Handled();
}

void SVEUVDebugPanel::Construct(const FArguments&)
{
	CaptureAddedHandle = VEUV::FDebugHistory::Get().OnCaptureAdded.AddRaw(this, &SVEUVDebugPanel::OnCaptureAdded);

	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot().AutoWidth().Padding(2)
			[
				SNew(SButton)
				.Text(FText::FromString(TEXT("UV Layout")))
				.OnClicked_Lambda([this]
					{
						SetVisualizationMode(EVEUVVisualizationMode::UVLayout); 
						return FReply::Handled();
					})
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(2)
			[
				SNew(SButton)
				.Text(FText::FromString(TEXT("Charts")))
				.OnClicked_Lambda([this]
					{
						SetVisualizationMode(EVEUVVisualizationMode::Charts); 
						return FReply::Handled();
					})
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(2)
			[
				SNew(SButton)
				.Text(FText::FromString(TEXT("Stats")))
				.OnClicked_Lambda([this]
					{
						SetVisualizationMode(EVEUVVisualizationMode::Stats); 
						return FReply::Handled();
					})
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(2)
			[
				SNew(SButton)
				.Text(FText::FromString(TEXT("Clear")))
				.OnClicked_Lambda([this]
				{
					VEUV::FDebugHistory::Get().Clear();
					RefreshCaptureList();
					Viewport->ClearMeshData();
					SelectedCaptureIndex = INDEX_NONE;
					StatsText->SetText(FText::FromString(TEXT("Cleared")));
					DrawWorldDebug();
					return FReply::Handled();
				})
			]

			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				SNullWidget::NullWidget
			]

			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]
				{
					return bShowSamples ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
				{
					bShowSamples = (State == ECheckBoxState::Checked); 
					DrawWorldDebug();
				})
				[SNew(STextBlock).Text(FText::FromString(TEXT("Show Samples")))]
			]

			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]
				{
					return bShowVoxels ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
				{
					bShowVoxels = (State == ECheckBoxState::Checked); 
					DrawWorldDebug();
				})
				[SNew(STextBlock).Text(FText::FromString(TEXT("Show Voxels")))]
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2)
			[
				SNew(STextBlock).Text(FText::FromString(TEXT("Build:")))
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(2)
			[
				SAssignNew(BuildComboBox, SComboBox<TSharedPtr<int32>>)
				.OptionsSource(&ComboBoxSource)
				.OnGenerateWidget(this, &SVEUVDebugPanel::GenerateComboBoxRow)
				.OnSelectionChanged(this, &SVEUVDebugPanel::OnComboBoxSelectionChanged)
				[
					SNew(STextBlock).Text(this, &SVEUVDebugPanel::GetSelectedComboBoxText)
				]
			]
		]

		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		.Padding(4)
		[
			SAssignNew(Viewport, SVEUVViewport)
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4)
		[
			SAssignNew(StatsText, STextBlock)
			.Text(FText::FromString(TEXT("Enable VEUV.Debug.CaptureEnabled to capture builds")))
		]
	];

	// Bind selection callback
	Viewport->OnSelectionChanged.BindLambda([this](const FVEUVHitResult& Hit)
	{
		if (CurrentMode == EVEUVVisualizationMode::Charts && Hit.ChartIndex != LastSelectedChart)
		{
			RebuildMeshData();
			LastSelectedChart = Hit.ChartIndex;
		}

		DrawWorldDebug();

		// Force editor viewports to repaint so debug lines are visible immediately
		if (GEditor)
		{
			for (FLevelEditorViewportClient* VC : GEditor->GetLevelViewportClients())
			{
				if (VC)
				{
					VC->Invalidate();
				}
			}
		}
	});

	// Bind double click to move editor camera to hit point
	Viewport->OnDoubleClick.BindLambda([this](const FVEUVHitResult& Hit)
	{
		if (Hit.FaceIndex == INDEX_NONE || !Captures.IsValidIndex(SelectedCaptureIndex))
		{
			return;
		}

		const TSharedPtr<VEUV::FDebugCapture>& Capture = Captures[SelectedCaptureIndex];
		const FIntVector& Face = Capture->Result.OutputMesh.Faces[Hit.FaceIndex];

		FVector A(Capture->Result.OutputMesh.Vertices[Face.X]);
		FVector B(Capture->Result.OutputMesh.Vertices[Face.Y]);
		FVector C(Capture->Result.OutputMesh.Vertices[Face.Z]);

		FVector Bary = FMath::GetBaryCentric2D(
			FVector2D(Hit.UV),
			FVector2D(Capture->Result.VertexUVs[Face.X]),
			FVector2D(Capture->Result.VertexUVs[Face.Y]),
			FVector2D(Capture->Result.VertexUVs[Face.Z])
		);

		FVector LocalPos = A * Bary.X + B * Bary.Y + C * Bary.Z;
		FVector WorldPos = Capture->Config.DebugWorldTransform.TransformPosition(LocalPos);

		if (GEditor)
		{
			for (FLevelEditorViewportClient* ViewportClient : GEditor->GetLevelViewportClients())
			{
				if (ViewportClient && ViewportClient->IsPerspective())
				{
					ViewportClient->SetViewLocationForOrbiting(WorldPos, 512.0f);
					ViewportClient->Invalidate();
					break;
				}
			}
		}
	});

	RefreshCaptureList();
	if (Captures.Num() > 0)
	{
		SelectCapture(Captures.Num() - 1);
	}
}

SVEUVDebugPanel::~SVEUVDebugPanel()
{
	// Remove listener
	VEUV::FDebugHistory::Get().OnCaptureAdded.Remove(CaptureAddedHandle);

	// Flush debug lines
	UWorld* DebugWorld = GEngine ? GEngine->GetWorldContexts()[0].World() : nullptr;
	if (DebugWorld)
	{
		FlushPersistentDebugLines(DebugWorld);
	}
}

void SVEUVDebugPanel::OnCaptureAdded()
{
	AsyncTask(ENamedThreads::GameThread, [this]
	{
		RefreshCaptureList();
		
		if (Captures.Num() > 0)
		{
			// Select it
			int32 Last = Captures.Num() - 1;
			SelectCapture(Last);
			
			// Update selection
			if (BuildComboBox.IsValid() && ComboBoxSource.IsValidIndex(Last))
			{
				BuildComboBox->SetSelectedItem(ComboBoxSource[Last]);
			}
		}
	});
}

void SVEUVDebugPanel::RefreshCaptureList()
{
	Captures = VEUV::FDebugHistory::Get().GetCaptures();
	RebuildComboBoxSource();
}

void SVEUVDebugPanel::RebuildComboBoxSource()
{
	ComboBoxSource.Reset();
	
	for (int32 i = 0; i < Captures.Num(); i++)
	{
		ComboBoxSource.Add(MakeShared<int32>(i));
	}
	
	if (BuildComboBox.IsValid())
	{
		BuildComboBox->RefreshOptions();
	}
}

void SVEUVDebugPanel::OnComboBoxSelectionChanged(TSharedPtr<int32> InItem, ESelectInfo::Type)
{
	if (InItem.IsValid())
	{
		SelectCapture(*InItem);
	}
}

TSharedRef<SWidget> SVEUVDebugPanel::GenerateComboBoxRow(TSharedPtr<int32> InItem)
{
	int32 CaptureIndex = *InItem;
	
	FString Label;
	if (Captures.IsValidIndex(CaptureIndex))
	{
		const TSharedPtr<VEUV::FDebugCapture>& Capture = Captures[CaptureIndex];
		
		// Decorative label
		Label = FString::Printf(
			TEXT("#%d - %s (%d charts, %.0f ms)"),
			CaptureIndex, *Capture->Timestamp.ToString(TEXT("%H:%M:%S")), 
			Capture->Result.Charts.Num(), Capture->Result.Stats.TotalMs
		);
	}
	
	return SNew(STextBlock).Text(FText::FromString(Label));
}

FText SVEUVDebugPanel::GetSelectedComboBoxText() const
{
	if (Captures.IsValidIndex(SelectedCaptureIndex))
	{
		const TSharedPtr<VEUV::FDebugCapture>& Capture = Captures[SelectedCaptureIndex];
		
		return FText::FromString(FString::Printf(
			TEXT("#%d - %s (%d charts, %.0f ms)"),
			SelectedCaptureIndex, *Capture->Timestamp.ToString(TEXT("%H:%M:%S")), 
			Capture->Result.Charts.Num(), Capture->Result.Stats.TotalMs
		));
	}
	
	return FText::FromString(TEXT("No captures"));
}

void SVEUVDebugPanel::SelectCapture(int32 Index)
{
	SelectedCaptureIndex = Index;
	Viewport->LastHit = FVEUVHitResult();
	
	RebuildMeshData();
	Viewport->FitToContent();
	
	DrawWorldDebug();
}

void SVEUVDebugPanel::DrawWorldDebug()
{
	AsyncTask(ENamedThreads::GameThread, [this]
	{
		UWorld* DebugWorld = GEngine ? GEngine->GetWorldContexts()[0].World() : nullptr;
		if (!DebugWorld)
		{
			return;
		}

		// Clear existing
		FlushPersistentDebugLines(DebugWorld);

		if (!Captures.IsValidIndex(SelectedCaptureIndex))
		{
			return;
		}

		const TSharedPtr<VEUV::FDebugCapture>& Capture = Captures[SelectedCaptureIndex];

		// Draw sample points
		if (bShowSamples)
		{
			for (const VEUV::FDebugCapture::FDebugSample& S : Capture->Samples)
			{
				DrawDebugPoint(DebugWorld, S.Position, 6.5f, S.Color, true, -1.0f, SDPG_Foreground);
			}
		}

		// Draw voxel boxes
		if (bShowVoxels)
		{
			if (CurrentMode == EVEUVVisualizationMode::Charts)
			{
				int32 SelectedChart = Viewport->LastHit.ChartIndex;
				bool bHasSelection = (SelectedChart != INDEX_NONE);

				for (int32 ChartIdx = 0; ChartIdx < Capture->Result.Charts.Num(); ChartIdx++)
				{
					if (bHasSelection && ChartIdx != SelectedChart)
					{
						continue;
					}

					FColor ChartColor = ChartToColor(ChartIdx);

					for (int32 VoxelIndex : Capture->Result.Charts[ChartIdx].VoxelIndices)
					{
						const VEUV::FDebugCapture::FVoxelDebug& Voxel = Capture->Voxels[VoxelIndex];
						DrawDebugSolidBox(DebugWorld, Voxel.Center, Voxel.Extent, FColor(ChartColor.R, ChartColor.G, ChartColor.B, 32), true);
						DrawDebugBox(DebugWorld, Voxel.Center, Voxel.Extent, ChartColor, true, -1.0f, bHasSelection ? SDPG_Foreground : 0);
					}
				}
			}
			else
			{
				for (const VEUV::FDebugCapture::FVoxelDebug& Voxel : Capture->Voxels)
				{
					DrawDebugBox(DebugWorld, Voxel.Center, Voxel.Extent, FColor(180, 180, 180), true);
				}
			}
		}

		// Draw hit point in world space
		if (Viewport->LastHit.FaceIndex != INDEX_NONE && Viewport->LastHit.FaceIndex < Capture->Result.OutputMesh.Faces.Num())
		{
			const FIntVector& Face = Capture->Result.OutputMesh.Faces[Viewport->LastHit.FaceIndex];
			FVector2f HitUV = Viewport->LastHit.UV;

			// Get world-space triangle vertices
			FVector A(Capture->Result.OutputMesh.Vertices[Face.X]);
			FVector B(Capture->Result.OutputMesh.Vertices[Face.Y]);
			FVector C(Capture->Result.OutputMesh.Vertices[Face.Z]);

			// Compute barycentric from UV hit
			FVector Bary = FMath::GetBaryCentric2D(
				FVector2D(HitUV),
				FVector2D(Capture->Result.VertexUVs[Face.X]),
				FVector2D(Capture->Result.VertexUVs[Face.Y]),
				FVector2D(Capture->Result.VertexUVs[Face.Z])
			);

			FVector LocalPos = A * Bary.X + B * Bary.Y + C * Bary.Z;
			FVector WorldPos = Capture->Config.DebugWorldTransform.TransformPosition(LocalPos);

			constexpr float LineLen = 10000.0f;
			FColor MutedR(255, 80, 80);
			FColor MutedG(80, 255, 80);
			FColor MutedB(80, 80, 255);

			DrawDebugLine(DebugWorld, WorldPos - FVector(LineLen, 0, 0), WorldPos + FVector(LineLen, 0, 0), MutedR, true, -1.0f, SDPG_Foreground, 5.5f);
			DrawDebugLine(DebugWorld, WorldPos - FVector(0, LineLen, 0), WorldPos + FVector(0, LineLen, 0), MutedG, true, -1.0f, SDPG_Foreground, 5.5f);
			DrawDebugLine(DebugWorld, WorldPos - FVector(0, 0, LineLen), WorldPos + FVector(0, 0, LineLen), MutedB, true, -1.0f, SDPG_Foreground, 5.5f);
			DrawDebugSphere(DebugWorld, WorldPos, 24.0f, 12, FColor::White, true, -1.0f, SDPG_Foreground, 5.0f);
		}
	});
}

void SVEUVDebugPanel::SetVisualizationMode(EVEUVVisualizationMode Mode)
{
	CurrentMode = Mode;
	RebuildMeshData();
	Viewport->FitToContent();
	DrawWorldDebug();
}

void SVEUVDebugPanel::RebuildMeshData()
{
	if (!Captures.IsValidIndex(SelectedCaptureIndex))
	{
		Viewport->ClearMeshData();
		StatsText->SetText(FText::FromString(TEXT("No capture selected")));
		return;
	}

	const TSharedPtr<VEUV::FDebugCapture>& Capture = Captures[SelectedCaptureIndex];

	if (CurrentMode == EVEUVVisualizationMode::Stats)
	{
		Viewport->ClearMeshData();
		StatsText->SetText(FText::FromString(Capture->Result.Stats.ToString()));
		return;
	}

	Viewport->BuildMesh(Capture, CurrentMode);

	StatsText->SetText(FText::FromString(FString::Printf(
		TEXT("%d faces, %d charts, %.1f ms total"),
		Capture->Result.OutputMesh.Faces.Num(), Capture->Result.Charts.Num(), Capture->Result.Stats.TotalMs
	)));
}
