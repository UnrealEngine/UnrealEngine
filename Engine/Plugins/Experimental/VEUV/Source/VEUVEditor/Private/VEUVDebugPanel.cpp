// Copyright Epic Games, Inc. All Rights Reserved.

#include "VEUVDebugPanel.h"
#include "Async/Async.h"
#include "DrawDebugHelpers.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Rendering/DrawElementTypes.h"
#include "Styling/CoreStyle.h"
#include "Engine/Engine.h"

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

void SVEUVViewport::SetMeshData(TArray<FMeshVertex>&& InVertices, TArray<uint32>&& InIndices)
{
	Vertices = MoveTemp(InVertices);
	Indices = MoveTemp(InIndices);
}

void SVEUVViewport::ClearMeshData()
{
	Vertices.Reset();
	Indices.Reset();
}

void SVEUVViewport::FitToContent()
{
	ViewOffset = FVector2f(0.0f, 0.0f);
	ViewZoom = 1.0f;

	if (Vertices.IsEmpty())
	{
		return;
	}

	FVector2f UVMin(FLT_MAX, FLT_MAX);
	FVector2f UVMax(-FLT_MAX, -FLT_MAX);
	
	for (const FMeshVertex& V : Vertices)
	{
		UVMin.X = FMath::Min(UVMin.X, V.UV.X);
		UVMin.Y = FMath::Min(UVMin.Y, V.UV.Y);
		UVMax.X = FMath::Max(UVMax.X, V.UV.X);
		UVMax.Y = FMath::Max(UVMax.Y, V.UV.Y);
	}

	FVector2f UVExtent = UVMax - UVMin;
	
	float MaxExtent = FMath::Max(UVExtent.X, UVExtent.Y);
	if (MaxExtent > FLT_EPSILON)
	{
		ViewZoom = 0.9f / MaxExtent;
		FVector2f UVCenter = (UVMin + UVMax) * 0.5f;
		ViewOffset.X = 0.5f - UVCenter.X * ViewZoom;
		ViewOffset.Y = 0.5f - UVCenter.Y * ViewZoom;
	}
}

int32 SVEUVViewport::OnPaint(
	const FPaintArgs& Args, const FGeometry& AllottedGeometry,
	const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
	int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled
) const
{
	if (Vertices.IsEmpty())
	{
		return LayerId;
	}

	FVector2f LocalSize(AllottedGeometry.GetLocalSize().X, AllottedGeometry.GetLocalSize().Y);
	
	// Minimum viable size
	float Scale = FMath::Min(LocalSize.X, LocalSize.Y);
	if (Scale < 1.0f)
	{
		return LayerId;
	}

	FVector2f Origin(AllottedGeometry.AbsolutePosition.X, AllottedGeometry.AbsolutePosition.Y);
	Origin.X += (LocalSize.X - Scale) * 0.5f;
	Origin.Y += (LocalSize.Y - Scale) * 0.5f;

	// We render the UVs as a single vertex set
	TArray<FSlateVertex> SlateVerts;
	SlateVerts.SetNumUninitialized(Vertices.Num());

	// Build slate vertices
	for (int32 i = 0; i < Vertices.Num(); i++)
	{
		const FMeshVertex& Vertex = Vertices[i];
		
		FSlateVertex& SlateVertex = SlateVerts[i];
		SlateVertex.Position.X = (Vertex.UV.X * ViewZoom + ViewOffset.X) * Scale + Origin.X;
		SlateVertex.Position.Y = (Vertex.UV.Y * ViewZoom + ViewOffset.Y) * Scale + Origin.Y;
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

	return LayerId + 1;
}

FVector2D SVEUVViewport::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	return FVector2D(512, 512);
}

FReply SVEUVViewport::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	// Pan handler
	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton ||
		MouseEvent.GetEffectingButton() == EKeys::MiddleMouseButton ||
		MouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
	{
		bIsPanning = true;
		PanStart = FVector2f(MouseEvent.GetScreenSpacePosition().X, MouseEvent.GetScreenSpacePosition().Y);
		PanOffsetStart = ViewOffset;
		
		return FReply::Handled().CaptureMouse(SharedThis(this));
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
	
	return FReply::Unhandled();
}

FReply SVEUVViewport::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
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
	FVector2f Size(Geometry.GetLocalSize().X, Geometry.GetLocalSize().Y);
	float Scale = FMath::Max(1.0f, FMath::Min(Size.X, Size.Y));
	FVector2f Center = (Size - FVector2f(Scale, Scale)) * 0.5f;
	return (Local - Center) / Scale;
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
						SetVisualizationMode(EVisualizationMode::UVLayout); 
						return FReply::Handled();
					})
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(2)
			[
				SNew(SButton)
				.Text(FText::FromString(TEXT("Charts")))
				.OnClicked_Lambda([this]
					{
						SetVisualizationMode(EVisualizationMode::Charts); 
						return FReply::Handled();
					})
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(2)
			[
				SNew(SButton)
				.Text(FText::FromString(TEXT("Stats")))
				.OnClicked_Lambda([this]
					{
						SetVisualizationMode(EVisualizationMode::Stats); 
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
	RebuildMeshData();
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
		for (const VEUV::FDebugCapture::FDebugSample& S : Capture->Samples)
		{
			DrawDebugPoint(DebugWorld, S.Position, 6.5f, S.Color, true, -1.0f, SDPG_Foreground);
		}

		// Draw voxel wireframe boxes
		for (int32 I = 0; I < Capture->VoxelBoxCenters.Num(); I++)
		{
			DrawDebugBox(DebugWorld, Capture->VoxelBoxCenters[I], Capture->VoxelBoxExtents[I], FColor::Cyan, true);
		}
	});
}

void SVEUVDebugPanel::SetVisualizationMode(EVisualizationMode Mode)
{
	CurrentMode = Mode;
	RebuildMeshData();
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

	// TODO: Move this elsewhere
	if (CurrentMode == EVisualizationMode::Stats)
	{
		Viewport->ClearMeshData();
		StatsText->SetText(FText::FromString(Capture->Result.Stats.ToString()));
		return;
	}

	// Build per-vertex colors
	TArray<FColor> VertexColors;
	VertexColors.SetNumZeroed(Capture->Result.VertexUVs.Num());

	// Handle mode
	if (CurrentMode == EVisualizationMode::Charts)
	{
		for (int32 i = 0; i < Capture->Result.OutputMesh.Faces.Num(); i++)
		{
			const FIntVector& Face = Capture->Result.OutputMesh.Faces[i];
			int32 ChartIdx = Capture->Result.FaceChartIndices.IsValidIndex(i) ? Capture->Result.FaceChartIndices[i] : INDEX_NONE;
			FColor Color = ChartToColor(ChartIdx);
			VertexColors[Face.X] = Color;
			VertexColors[Face.Y] = Color;
			VertexColors[Face.Z] = Color;
		}
	}
	else
	{
		for (int32 i = 0; i < Capture->Result.VertexUVs.Num(); i++)
		{
			VertexColors[i] = UVToColor(Capture->Result.VertexUVs[i]);
		}
	}

	// Build vertex buffer
	TArray<SVEUVViewport::FMeshVertex> Vertices;
	Vertices.SetNumUninitialized(Capture->Result.VertexUVs.Num());
	for (int32 I = 0; I < Capture->Result.VertexUVs.Num(); I++)
	{
		Vertices[I] = { Capture->Result.VertexUVs[I], VertexColors[I] };
	}

	// Build index buffer
	TArray<uint32> Indices;
	Indices.SetNumUninitialized(Capture->Result.OutputMesh.Faces.Num() * 3);
	for (int32 i = 0; i < Capture->Result.OutputMesh.Faces.Num(); i++)
	{
		const FIntVector& Face = Capture->Result.OutputMesh.Faces[i];
		Indices[i * 3 + 0] = static_cast<uint32>(Face.X);
		Indices[i * 3 + 1] = static_cast<uint32>(Face.Y);
		Indices[i * 3 + 2] = static_cast<uint32>(Face.Z);
	}

	// Update mesh data
	Viewport->SetMeshData(MoveTemp(Vertices), MoveTemp(Indices));
	Viewport->FitToContent();

	// Stats
	StatsText->SetText(FText::FromString(FString::Printf(
		TEXT("%d faces, %d charts, %.1f ms total"),
		Capture->Result.OutputMesh.Faces.Num(), Capture->Result.Charts.Num(), Capture->Result.Stats.TotalMs
	)));
}
