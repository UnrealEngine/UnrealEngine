// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TattooBuilder/Widgets/SCharacterTattooBuilderUVCanvas.h"

#include "Engine/Texture2D.h"
#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif
#include "Framework/Commands/UIAction.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UICommandList.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "TattooBuilder/CharacterTattooBuilderArtworkDragDrop.h"
#include "TattooBuilder/CharacterTattooBuilderCommands.h"
#include "TattooBuilder/CharacterTattooBuilderViewModel.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderUtils.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SCharacterTattooBuilderUVCanvas"

namespace UE::CharacterEditToolsEditor::Tattoo::Private
{
	class FPanHoldKeyInputProcessor : public IInputProcessor
	{
	public:
		explicit FPanHoldKeyInputProcessor(const FKey& InPanHoldKey)
			: PanHoldKey(InPanHoldKey)
		{
			if (FSlateApplication::IsInitialized())
			{
				ActivationStateChangedHandle = FSlateApplication::Get().OnApplicationActivationStateChanged().AddLambda([this](bool bIsActive)
					{
						if (!bIsActive)
						{
							bPanHoldKeyDown = false;
						}
					});
			}
		}

		virtual ~FPanHoldKeyInputProcessor() override
		{
			if (FSlateApplication::IsInitialized() && ActivationStateChangedHandle.IsValid())
			{
				FSlateApplication::Get().OnApplicationActivationStateChanged().Remove(ActivationStateChangedHandle);
			}
		}

		virtual void Tick(const float, FSlateApplication&, TSharedRef<ICursor>) override
		{
		}

		virtual bool HandleKeyDownEvent(FSlateApplication&, const FKeyEvent& InKeyEvent) override
		{
			if (InKeyEvent.GetKey() == PanHoldKey)
			{
				bPanHoldKeyDown = true;
			}
			return false;
		}

		virtual bool HandleKeyUpEvent(FSlateApplication&, const FKeyEvent& InKeyEvent) override
		{
			if (InKeyEvent.GetKey() == PanHoldKey)
			{
				bPanHoldKeyDown = false;
			}
			return false;
		}

		bool IsPanHoldKeyDown() const
		{
			return bPanHoldKeyDown;
		}

	private:
		FKey PanHoldKey;
		FDelegateHandle ActivationStateChangedHandle;
		bool bPanHoldKeyDown = false;
	};

	namespace UVUtils = UE::CharacterEditTools::Tattoo::UVUtils;

	static double GetArtworkAspect(const UTexture2D* InArtwork)
	{
		if (!InArtwork)
		{
			return 1.0;
		}
#if WITH_EDITORONLY_DATA
		const FTextureSource& Source = InArtwork->GetPartial<FTextureBuildData>().Source;
		if (Source.IsValid() && Source.GetSizeX() > 0 && Source.GetSizeY() > 0)
		{
			return static_cast<double>(Source.GetSizeY()) / Source.GetSizeX();
		}
#endif
		const int32 SizeX = InArtwork->GetSizeX();
		const int32 SizeY = InArtwork->GetSizeY();
		return SizeX > 0 && SizeY > 0 ? static_cast<double>(SizeY) / SizeX : 1.0;
	}

	static FVector2f ToF(const FVector2D& InValue)
	{
		return FVector2f(static_cast<float>(InValue.X), static_cast<float>(InValue.Y));
	}

	/** Cross and dot of the press and pointer arms around the centre → signed angle in degrees (no ±180 jump). */
	static double SignedAngleDegrees(const FVector2D& InA, const FVector2D& InB)
	{
		const double Cross = InA.X * InB.Y - InA.Y * InB.X;
		const double Dot = InA.X * InB.X + InA.Y * InB.Y;
		return FMath::RadiansToDegrees(FMath::Atan2(Cross, Dot));
	}

	/** Maximum footprint triangles per draw call, limiting each batch to a manageable size. */
	static constexpr int32 FootprintTrianglesPerBatch = 8192;

	/** InPoint inside the triangle (A, B, C), either winding, edges included. */
	static bool PointInTriangle(const FVector2f& InPoint, const FVector2f& InA, const FVector2f& InB, const FVector2f& InC)
	{
		auto Side = [](const FVector2d& InP, const FVector2d& InEdgeA, const FVector2d& InEdgeB)
		{
			return (InEdgeB.X - InEdgeA.X) * (InP.Y - InEdgeA.Y) - (InEdgeB.Y - InEdgeA.Y) * (InP.X - InEdgeA.X);
		};
		const FVector2d Point(InPoint);
		const FVector2d A(InA);
		const FVector2d B(InB);
		const FVector2d C(InC);
		const double Area = Side(A, B, C);
		// The footprint generator drops triangles whose absolute UV area is at most 1e-16.
		if (FMath::Abs(Area) * 0.5 <= 1e-16)
		{
			return false;
		}
		const double D0 = Side(Point, A, B);
		const double D1 = Side(Point, B, C);
		const double D2 = Side(Point, C, A);
		const bool bNegative = D0 < 0.f || D1 < 0.f || D2 < 0.f;
		const bool bPositive = D0 > 0.f || D1 > 0.f || D2 > 0.f;
		return !(bNegative && bPositive);
	}

	/** Edges of a triangle soup used by exactly one triangle (its outline), as segment pairs; corners matched within 1e-6 UV. */
	static void FootprintOutline(TConstArrayView<FVector2f> InCorners, TArray<FVector2f>& OutSegments)
	{
		OutSegments.Reset();
		auto Quantize = [](const FVector2f& InPoint)
		{
			return FIntPoint(FMath::RoundToInt(InPoint.X * 1e6f), FMath::RoundToInt(InPoint.Y * 1e6f));
		};
		TMap<TPair<FIntPoint, FIntPoint>, int32> Counts;
		TArray<TPair<TPair<FIntPoint, FIntPoint>, int32>> Order;
		for (int32 Index = 0; Index + 2 < InCorners.Num(); Index += 3)
		{
			for (int32 Edge = 0; Edge < 3; ++Edge)
			{
				const int32 A = Index + Edge;
				const int32 B = Index + (Edge + 1) % 3;
				const FIntPoint QA = Quantize(InCorners[A]);
				const FIntPoint QB = Quantize(InCorners[B]);
				const bool bSwap = QB.X < QA.X || (QB.X == QA.X && QB.Y < QA.Y);
				const TPair<FIntPoint, FIntPoint> Key = bSwap ? TPair<FIntPoint, FIntPoint>(QB, QA) : TPair<FIntPoint, FIntPoint>(QA, QB);
				int32& Count = Counts.FindOrAdd(Key, 0);
				if (Count++ == 0)
				{
					Order.Emplace(Key, A);
				}
			}
		}
		for (const TPair<TPair<FIntPoint, FIntPoint>, int32>& Entry : Order)
		{
			if (Counts.FindChecked(Entry.Key) == 1)
			{
				const int32 A = Entry.Value;
				const int32 B = (A % 3 == 2) ? A - 2 : A + 1;
				OutSegments.Add(InCorners[A]);
				OutSegments.Add(InCorners[B]);
			}
		}
	}

	/**
	 * The outline of a triangle soup chained into polylines (closed loops repeat their first point), so the selection outline is one
	 * MakeLines per loop instead of one per boundary segment. Endpoints are matched within 1e-6 UV.
	 */
	static void FootprintOutlineLoops(TConstArrayView<FVector2f> InCorners, TArray<TArray<FVector2f>>& OutLoops)
	{
		OutLoops.Reset();
		TArray<FVector2f> Segments;
		FootprintOutline(InCorners, Segments);
		const int32 NumSegments = Segments.Num() / 2;
		auto Quantize = [](const FVector2f& InPoint)
		{
			return FIntPoint(FMath::RoundToInt(InPoint.X * 1e6f), FMath::RoundToInt(InPoint.Y * 1e6f));
		};
		TMultiMap<FIntPoint, int32> ByEndpoint;
		for (int32 Segment = 0; Segment < NumSegments; ++Segment)
		{
			ByEndpoint.Add(Quantize(Segments[Segment * 2]), Segment);
			ByEndpoint.Add(Quantize(Segments[Segment * 2 + 1]), Segment);
		}
		TBitArray<> Used(false, NumSegments);
		TArray<int32> Candidates;
		for (int32 Start = 0; Start < NumSegments; ++Start)
		{
			if (Used[Start])
			{
				continue;
			}
			Used[Start] = true;
			TArray<FVector2f>& Loop = OutLoops.AddDefaulted_GetRef();
			Loop.Add(Segments[Start * 2]);
			Loop.Add(Segments[Start * 2 + 1]);
			// Walk forward from the end point while an unused segment continues it.
			for (;;)
			{
				const FIntPoint End = Quantize(Loop.Last());
				Candidates.Reset();
				ByEndpoint.MultiFind(End, Candidates);
				int32 Next = INDEX_NONE;
				for (const int32 Candidate : Candidates)
				{
					if (!Used[Candidate])
					{
						Next = Candidate;
						break;
					}
				}
				if (Next == INDEX_NONE)
				{
					break;
				}
				Used[Next] = true;
				const bool bForward = Quantize(Segments[Next * 2]) == End;
				Loop.Add(Segments[Next * 2 + (bForward ? 1 : 0)]);
			}
		}
	}
}

const FVector2D SCharacterTattooBuilderUVCanvas::Handles[SCharacterTattooBuilderUVCanvas::NumHandles] =
{
	FVector2D(0.5, -0.18),
	FVector2D(0.0, 0.0), FVector2D(1.0, 0.0), FVector2D(1.0, 1.0), FVector2D(0.0, 1.0),
	FVector2D(0.5, 0.0), FVector2D(1.0, 0.5), FVector2D(0.5, 1.0), FVector2D(0.0, 0.5),
};

const FVector2D SCharacterTattooBuilderUVCanvas::FlippedRotateHandle(0.5, 1.18);

void SCharacterTattooBuilderUVCanvas::Construct(const FArguments& InArgs)
{
	Model = InArgs._Model;
	ViewModel = InArgs._ViewModel;
	check(ViewModel.IsValid());
	if (FSlateApplication::IsInitialized())
	{
		PanHoldKeyInputProcessor = MakeShared<UE::CharacterEditToolsEditor::Tattoo::Private::FPanHoldKeyInputProcessor>(ViewModel->GetInputSettings().PanHoldKey);
		FSlateApplication::Get().RegisterInputPreProcessor(PanHoldKeyInputProcessor);
	}
	ViewChangedHandle = ViewModel->OnViewChanged().AddSP(this, &SCharacterTattooBuilderUVCanvas::HandleViewChanged);
	if (UCharacterEditTattooBuilderTool* Tool = Model.Get())
	{
		// Footprints become ready later (GetStampFootprints launches missing projections): redraw when outputs or previews land.
		OutputsUpdatedHandle = Tool->OnOutputsUpdatedNative.AddSPLambda(this, [this](int64)
			{
				HandleModelOutputChanged();
			});
		PreviewReadyHandle = Tool->OnStampPreviewReadyNative.AddSPLambda(this, [this](FName)
			{
				HandleModelOutputChanged();
			});
		ChangedHandle = Tool->OnChanged.AddSPLambda(this, [this](FConstStructView)
			{
				HandleModelOutputChanged();
			});
	}
	ModelSelectionChangedHandle = ViewModel->OnModelSelectionChanged().AddSPLambda(this, [this](const FGuid&, FName)
		{
			HandleModelOutputChanged();
		});
	SetCanTick(false);
	BindCommands();
}

TSharedPtr<SCharacterTattooBuilderUVCanvas> SCharacterTattooBuilderUVCanvasView::GetCanvas() const
{
	return Canvas;
}

void SCharacterTattooBuilderUVCanvas::BindCommands()
{
	const FCharacterTattooBuilderCommands& Commands = FCharacterTattooBuilderCommands::Get();
	CommandList = MakeShared<FUICommandList>();
	ViewModel->MapLayerCommands(CommandList.ToSharedRef());
	// W/S/A/D and the arrows on the selected layer (UV or stamp), Hide outfit and Footprints: the same commands as the viewport.
	ViewModel->MapTransformCommands(CommandList.ToSharedRef());
	ViewModel->MapMoveCommands(CommandList.ToSharedRef());
	CommandList->MapAction(Commands.FitView,
		FExecuteAction::CreateSP(this, &SCharacterTattooBuilderUVCanvas::FitActiveView),
		FCanExecuteAction::CreateLambda([this]()
			{
				return DragMode == EDragMode::None;
			}));
	CommandList->MapAction(Commands.CancelGesture,
		FExecuteAction::CreateSP(this, &SCharacterTattooBuilderUVCanvas::CancelGesture),
		FCanExecuteAction::CreateLambda([this]()
			{
				return DragMode != EDragMode::None;
			}));
}

void SCharacterTattooBuilderUVCanvas::FitActiveView()
{
	ViewModel->ResetView(GetActiveSurface());
}

SCharacterTattooBuilderUVCanvas::~SCharacterTattooBuilderUVCanvas()
{
	if (PanHoldKeyInputProcessor.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(PanHoldKeyInputProcessor);
	}
	if (UCharacterEditTattooBuilderTool* Tool = Model.GetEvenIfUnreachable())
	{
		Tool->OnOutputsUpdatedNative.Remove(OutputsUpdatedHandle);
		Tool->OnStampPreviewReadyNative.Remove(PreviewReadyHandle);
		Tool->OnChanged.Remove(ChangedHandle);
	}
	if (ViewModel.IsValid())
	{
		ViewModel->OnViewChanged().Remove(ViewChangedHandle);
		ViewModel->OnModelSelectionChanged().Remove(ModelSelectionChangedHandle);
		if (DragMode == EDragMode::Pan)
		{
			ViewModel->SetDragging(false);
		}
		else if (DragMode != EDragMode::None)
		{
			// The widget goes away mid-drag (panel closed): drop the live edit rather than leaving it uncommitted.
			if (UCharacterEditTattooBuilderTool* Tool = Model.Get())
			{
				Tool->CancelPreview();
			}
			ViewModel->SetDragging(false);
		}
	}
}

SCharacterTattooBuilderUVCanvas::EDragMode SCharacterTattooBuilderUVCanvas::GetDragMode() const
{
	return DragMode;
}

int32 SCharacterTattooBuilderUVCanvas::GetFootprintQueryCount() const
{
	return FootprintQueries;
}

bool SCharacterTattooBuilderUVCanvas::SupportsKeyboardFocus() const
{
	return true;
}

const TSharedPtr<FUICommandList>& SCharacterTattooBuilderUVCanvas::GetCommandList() const
{
	return CommandList;
}

bool SCharacterTattooBuilderUVCanvas::FFootprintBatchKey::operator==(const FFootprintBatchKey& InOther) const
{
	return Generation == InOther.Generation && Transform == InOther.Transform && Origin == InOther.Origin && Side == InOther.Side && Draws == InOther.Draws;
}

FName SCharacterTattooBuilderUVCanvas::GetActiveSurface() const
{
	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	return Tool ? Tool->GetActiveSurface() : NAME_None;
}

double SCharacterTattooBuilderUVCanvas::GetSide(const FVector2D& InLocalSize) const
{
	const double Zoom = ViewModel->GetView(GetActiveSurface()).Zoom;
	return FMath::Max(1.0, FMath::Min(InLocalSize.X - 32.0, InLocalSize.Y - 32.0)) * Zoom;
}

FVector2D SCharacterTattooBuilderUVCanvas::GetOrigin(const FVector2D& InLocalSize) const
{
	return (InLocalSize - FVector2D(GetSide(InLocalSize))) * 0.5 + ViewModel->GetView(GetActiveSurface()).Pan;
}

FVector2D SCharacterTattooBuilderUVCanvas::LocalToUV(const FVector2D& InLocalSize, const FVector2D& InLocal) const
{
	return (InLocal - GetOrigin(InLocalSize)) / GetSide(InLocalSize);
}

FVector2D SCharacterTattooBuilderUVCanvas::UVToLocal(const FVector2D& InLocalSize, const FVector2D& InUV) const
{
	return GetOrigin(InLocalSize) + InUV * GetSide(InLocalSize);
}

FVector2D SCharacterTattooBuilderUVCanvas::ScreenToUV(const FGeometry& InGeometry, const FVector2D& InScreen) const
{
	return LocalToUV(FVector2D(InGeometry.GetLocalSize()), FVector2D(InGeometry.AbsoluteToLocal(FVector2f(InScreen))));
}

int32 SCharacterTattooBuilderUVCanvas::FindHandleAt(const FVector2D& InLocalSize, const FCharacterTattooBuilderLayer& InLayer, const FVector2D& InLocal) const
{
	// The nearest handle within the radius wins; iteration order resolves distance ties.
	int32 Best = INDEX_NONE;
	double BestDistance = HandlePickRadius;
	for (int32 Index = 0; Index < NumHandles; ++Index)
	{
		const FVector2D HandleUV = UE::CharacterEditTools::Tattoo::UVUtils::HandlePoint(InLayer.UV.Center, InLayer.UV.Size, InLayer.UV.RotationDegrees, GetHandle(InLocalSize, InLayer, Index));
		const double Distance = FVector2D::Distance(UVToLocal(InLocalSize, HandleUV), InLocal);
		if (Distance < BestDistance)
		{
			BestDistance = Distance;
			Best = Index;
		}
	}
	return Best;
}

bool SCharacterTattooBuilderUVCanvas::IsRotateHandleFlipped(const FVector2D& InLocalSize, const FCharacterTattooBuilderLayer& InLayer) const
{
	namespace UVUtils = UE::CharacterEditTools::Tattoo::UVUtils;
	// Reachable = the whole pick disc inside the widget. Flip only when the usual handle is not reachable and the flipped one is.
	auto Reachable = [this, &InLocalSize, &InLayer](const FVector2D& InHandle)
	{
		const FVector2D Local = UVToLocal(InLocalSize, UVUtils::HandlePoint(InLayer.UV.Center, InLayer.UV.Size, InLayer.UV.RotationDegrees, InHandle));
		return Local.X >= HandlePickRadius && Local.Y >= HandlePickRadius && Local.X <= InLocalSize.X - HandlePickRadius && Local.Y <= InLocalSize.Y - HandlePickRadius;
	};
	return !Reachable(Handles[RotateHandleIndex]) && Reachable(FlippedRotateHandle);
}

FVector2D SCharacterTattooBuilderUVCanvas::GetHandle(const FVector2D& InLocalSize, const FCharacterTattooBuilderLayer& InLayer, int32 InIndex) const
{
	check(InIndex >= 0 && InIndex < NumHandles);
	return InIndex == RotateHandleIndex && IsRotateHandleFlipped(InLocalSize, InLayer) ? FlippedRotateHandle : Handles[InIndex];
}

bool SCharacterTattooBuilderUVCanvas::GetEditableSelection(FCharacterTattooBuilderLayer& OutLayer) const
{
	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	if (!Tool || !Tool->GetLayer(Tool->GetSelectedLayer(), OutLayer))
	{
		return false;
	}
	return OutLayer.Kind == ECharacterTattooBuilderLayerKind::UV && OutLayer.UV.Surface == Tool->GetActiveSurface() && OutLayer.bVisible;
}

void SCharacterTattooBuilderUVCanvas::ZoomAt(const FVector2D& InLocalSize, const FVector2D& InLocal, float InWheelDelta)
{
	const FName Surface = GetActiveSurface();
	const FVector2D Anchor = LocalToUV(InLocalSize, InLocal);
	const FVector2D Range = ViewModel->GetZoomRange();

	FCharacterTattooBuilderViewModel::FCanvasView View = ViewModel->GetView(Surface);
	View.Zoom = static_cast<float>(FMath::Clamp(View.Zoom * FMath::Pow(ViewModel->GetZoomStep(), static_cast<double>(InWheelDelta)), Range.X, Range.Y));
	// Keep the UV under the cursor fixed: Local = (Size - Side') / 2 + Pan' + Anchor * Side'.
	const double NewSide = FMath::Max(1.0, FMath::Min(InLocalSize.X - 32.0, InLocalSize.Y - 32.0)) * View.Zoom;
	View.Pan = InLocal - Anchor * NewSide - (InLocalSize - FVector2D(NewSide)) * 0.5;
	ViewModel->SetView(Surface, View);
}

void SCharacterTattooBuilderUVCanvas::CancelGesture()
{
	if (DragMode == EDragMode::Pan)
	{
		FCharacterTattooBuilderViewModel::FCanvasView View = ViewModel->GetView(PanSurface);
		View.Pan = PanAtStart;
		DragMode = EDragMode::None;
		ViewModel->SetDragging(false);
		ViewModel->SetView(PanSurface, View);
	}
	else if (DragMode != EDragMode::None)
	{
		DragMode = EDragMode::None;
		DragHandle = INDEX_NONE;
		ViewModel->SetDragging(false);
		if (UCharacterEditTattooBuilderTool* Tool = Model.Get())
		{
			Tool->CancelPreview();
		}
	}
	Invalidate(EInvalidateWidgetReason::Paint);
}

FVector2D SCharacterTattooBuilderUVCanvas::ComputeDesiredSize(float) const
{
	return FVector2D(200.0, 200.0);
}

void SCharacterTattooBuilderUVCanvas::HandleViewChanged()
{
	// Toggles (Footprints) and other view state may change what the footprint source returns.
	InvalidateFootprints();
	Invalidate(EInvalidateWidgetReason::Paint);
}

void SCharacterTattooBuilderUVCanvas::HandleModelOutputChanged()
{
	InvalidateFootprints();
	Invalidate(EInvalidateWidgetReason::Paint);
}

void SCharacterTattooBuilderUVCanvas::InvalidateFootprints()
{
	bFootprintsDirty = true;
	bCachedBatchesValid = false;
}

void SCharacterTattooBuilderUVCanvas::SetFootprintSource(TFunction<bool(FName, TArray<FCharacterTattooBuilderStampFootprint>&)> InSource)
{
	FootprintSource = MoveTemp(InSource);
	InvalidateFootprints();
}

const FSlateBrush* SCharacterTattooBuilderUVCanvas::GetTextureBrush(TNotNull<UTexture2D*> InTexture) const
{
	FSlateBrush& Brush = Brushes.FindOrAdd(InTexture);
	if (Brush.GetResourceObject() != InTexture)
	{
		Brush.SetResourceObject(InTexture);
		Brush.DrawAs = ESlateBrushDrawType::Image;
		Brush.ImageSize = FVector2f(FMath::Max(1, InTexture->GetSizeX()), FMath::Max(1, InTexture->GetSizeY()));
	}
	return &Brush;
}

void SCharacterTattooBuilderUVCanvas::LayoutLabels(TConstArrayView<FCharacterTattooBuilderCanvasLabel> InLabels, double InSide,
	TFunctionRef<FVector2D(const FText&)> InMeasure, TArray<FLabelLayout>& OutLayout)
{
	OutLayout.Reset();

	// Level per group: 0 = long text, 1 = short text, -1 = hidden. Every member must fit the chosen shared label form.
	TMap<int32, int32> Levels;
	for (const FCharacterTattooBuilderCanvasLabel& Label : InLabels)
	{
		const double Available = Label.Width * InSide * 1.35;
		const bool bLongFits = !Label.LongText.IsEmpty() && InMeasure(Label.LongText).X + 10.0 <= Available;
		const bool bShortFits = !Label.ShortText.IsEmpty() && InMeasure(Label.ShortText).X + 10.0 <= Available;
		int32& GroupModes = Levels.FindOrAdd(Label.Group, 3);
		GroupModes &= (bLongFits ? 1 : 0) | (bShortFits ? 2 : 0);
	}
	for (TPair<int32, int32>& Pair : Levels)
	{
		Pair.Value = (Pair.Value & 1) != 0 ? 0 : (Pair.Value & 2) != 0 ? 1 : -1;
	}

	auto TextOf = [&InLabels, &Levels](int32 InIndex) -> const FText&
	{
		const FCharacterTattooBuilderCanvasLabel& Label = InLabels[InIndex];
		return Levels.FindChecked(Label.Group) == 0 ? Label.LongText : Label.ShortText;
	};
	// A group whose every label nests inside a label of a lower group (UV width span contained, same row) refines that group and,
	// while it shows, hides the coarser group. Higher groups run first, so a hidden group hides nothing.
	auto Nests = [](const FCharacterTattooBuilderCanvasLabel& InInner, const FCharacterTattooBuilderCanvasLabel& InOuter)
	{
		constexpr float Tolerance = 1e-4f;
		const float InnerHalf = InInner.Width * 0.5f;
		const float OuterHalf = InOuter.Width * 0.5f;
		return InInner.UV.X - InnerHalf >= InOuter.UV.X - OuterHalf - Tolerance && InInner.UV.X + InnerHalf <= InOuter.UV.X + OuterHalf + Tolerance
			&& FMath::Abs(InInner.UV.Y - InOuter.UV.Y) <= FMath::Min(InnerHalf, OuterHalf);
	};
	auto Refines = [&InLabels, &Nests](int32 InFine, int32 InCoarse)
	{
		bool bAny = false;
		for (const FCharacterTattooBuilderCanvasLabel& Inner : InLabels)
		{
			if (Inner.Group != InFine)
			{
				continue;
			}
			bAny = true;
			const bool bNested = InLabels.ContainsByPredicate([&Inner, &Nests, InCoarse](const FCharacterTattooBuilderCanvasLabel& InOuter)
				{
					return InOuter.Group == InCoarse && Nests(Inner, InOuter);
				});
			if (!bNested)
			{
				return false;
			}
		}
		return bAny;
	};
	TArray<int32> Groups;
	Levels.GetKeys(Groups);
	Groups.Sort([](int32 InA, int32 InB)
		{
			return InA > InB;
		});
	for (const int32 Fine : Groups)
	{
		if (Levels.FindChecked(Fine) < 0)
		{
			continue;
		}
		for (const int32 Coarse : Groups)
		{
			if (Coarse < Fine && Levels.FindChecked(Coarse) >= 0 && Refines(Fine, Coarse))
			{
				Levels.FindChecked(Coarse) = -1;
			}
		}
	}

	for (int32 Index = 0; Index < InLabels.Num(); ++Index)
	{
		if (Levels.FindChecked(InLabels[Index].Group) >= 0)
		{
			FLabelLayout& Layout = OutLayout.AddDefaulted_GetRef();
			Layout.Label = Index;
			Layout.Text = TextOf(Index);
			Layout.UV = FVector2D(InLabels[Index].UV);
		}
	}
}

void SCharacterTattooBuilderUVCanvas::GetLabelLayout(const FVector2D& InLocalSize, TArray<FLabelLayout>& OutLayout) const
{
	OutLayout.Reset();
	const FName Surface = GetActiveSurface();
	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	const UCharacterTattooBuilderConfig* Config = Tool ? Tool->GetConfig() : nullptr;
	const FCharacterTattooBuilderSurfaceConfig* SurfaceConfig = Config ? Config->FindSurface(Surface) : nullptr;
	if (!SurfaceConfig || SurfaceConfig->CanvasLabels.IsEmpty() || !ViewModel->IsLabelsShown(Surface))
	{
		return;
	}
	LayoutLabels(SurfaceConfig->CanvasLabels, GetSide(InLocalSize), OutLayout);
}

void SCharacterTattooBuilderUVCanvas::LayoutLabels(TConstArrayView<FCharacterTattooBuilderCanvasLabel> InLabels, double InSide, TArray<FLabelLayout>& OutLayout)
{
	const FSlateFontInfo Font = FAppStyle::GetFontStyle(TEXT("SmallFont"));
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	LayoutLabels(InLabels, InSide, [&Measure, &Font](const FText& InText)
		{
			return FVector2D(Measure->Measure(InText, Font));
		}, OutLayout);
}

int32 SCharacterTattooBuilderUVCanvas::PaintAtlasBackground(const FSlateBrush* InGuide, const FVector2D& InOrigin, double InSide, const FGeometry& InGeometry,
	FSlateWindowElementList& OutDrawElements, int32 InLayerId)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Private;

	if (InGuide)
	{
		FSlateDrawElement::MakeBox(OutDrawElements, InLayerId, InGeometry.ToPaintGeometry(ToF(FVector2D(InSide)), FSlateLayoutTransform(ToF(InOrigin))),
			InGuide, ESlateDrawEffect::None, FLinearColor::White);
		return InLayerId + 1;
	}

	const FSlateBrush* White = FAppStyle::GetBrush(TEXT("WhiteBrush"));
	const FLinearColor Dark = FStyleColors::Recessed.GetSpecifiedColor();
	const FLinearColor Light = FStyleColors::Panel.GetSpecifiedColor();
	for (int32 Y = 0; Y < 16; ++Y)
	{
		for (int32 X = 0; X < 16; ++X)
		{
			FSlateDrawElement::MakeBox(OutDrawElements, InLayerId, InGeometry.ToPaintGeometry(ToF(FVector2D(InSide / 16.0 + 1.0)),
				FSlateLayoutTransform(ToF(InOrigin + FVector2D(X, Y) * InSide / 16.0))), White, ESlateDrawEffect::None, (((X + Y) % 2) != 0) ? Dark : Light);
		}
	}
	return InLayerId + 1;
}

int32 SCharacterTattooBuilderUVCanvas::PaintMeshWireframe(TConstArrayView<FVector2f> InTriangles, const FVector2D& InOrigin, double InSide,
	const FGeometry& InGeometry, FSlateWindowElementList& OutDrawElements, int32 InLayerId)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Private;

	if (InTriangles.Num() < 3)
	{
		return InLayerId;
	}
	auto ToLocal = [&InOrigin, InSide](const FVector2f& InUV)
	{
		return ToF(InOrigin + FVector2D(InUV) * InSide);
	};
	const FLinearColor MeshColor = FStyleColors::Foreground.GetSpecifiedColor().CopyWithNewOpacity(0.3f);
	for (int32 Index = 0; Index + 2 < InTriangles.Num(); Index += 3)
	{
		FSlateDrawElement::MakeLines(OutDrawElements, InLayerId, InGeometry.ToPaintGeometry(),
			{ ToLocal(InTriangles[Index]), ToLocal(InTriangles[Index + 1]), ToLocal(InTriangles[Index + 2]), ToLocal(InTriangles[Index]) },
			ESlateDrawEffect::None, MeshColor, true, 0.65f);
	}
	return InLayerId + 1;
}

int32 SCharacterTattooBuilderUVCanvas::PaintLabels(TConstArrayView<FLabelLayout> InLayout, const FVector2D& InOrigin, double InSide, const FGeometry& InGeometry,
	FSlateWindowElementList& OutDrawElements, int32 InLayerId)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Private;

	if (InLayout.IsEmpty())
	{
		return InLayerId;
	}
	const FSlateBrush* White = FAppStyle::GetBrush(TEXT("WhiteBrush"));
	const FSlateFontInfo Font = FAppStyle::GetFontStyle(TEXT("SmallFont"));
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const FLinearColor Box = FStyleColors::Background.GetSpecifiedColor().CopyWithNewOpacity(0.9f);
	const FLinearColor TextColor = FStyleColors::Foreground.GetSpecifiedColor();
	for (const FLabelLayout& Label : InLayout)
	{
		const FVector2f Extent = FVector2f(Measure->Measure(Label.Text, Font)) + FVector2f(10.f, 4.f);
		const FVector2f Position = ToF(InOrigin + Label.UV * InSide) - Extent * 0.5f;
		FSlateDrawElement::MakeBox(OutDrawElements, InLayerId, InGeometry.ToPaintGeometry(Extent, FSlateLayoutTransform(Position)), White, ESlateDrawEffect::None, Box);
		FSlateDrawElement::MakeText(OutDrawElements, InLayerId + 1, InGeometry.ToPaintGeometry(Extent, FSlateLayoutTransform(Position + FVector2f(5.f, 2.f))),
			Label.Text, Font, ESlateDrawEffect::None, TextColor);
	}
	return InLayerId + 2;
}

void SCharacterTattooBuilderUVCanvas::GetAmbiguousOverlayRegions(TArray<FBox2f>& OutRegions) const
{
	OutRegions.Reset();
	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	FCharacterTattooBuilderLayer Selected;
	if (!Tool || !GetEditableSelection(Selected))
	{
		return;
	}
	const FCharacterTattooBuilderLayerIssue Issue = Tool->GetLayerIssue(Selected.Id);
	if (Issue.Issue != ECharacterTattooBuilderLayerIssueReason::AmbiguousOverlap || Issue.Surface != Selected.UV.Surface)
	{
		return;
	}
	if (const UCharacterTattooBuilderSurfaceData* Data = ViewModel->GetBodySurfaceData(Selected.UV.Surface))
	{
		OutRegions = Data->AmbiguousTargetRegions;
	}
}

TConstArrayView<FVector2f> SCharacterTattooBuilderUVCanvas::GetMeshTriangles() const
{
	const FName Surface = GetActiveSurface();
	if (!ViewModel->IsMeshShown(Surface))
	{
		return {};
	}
	const UCharacterTattooBuilderSurfaceData* Data = ViewModel->GetSurfaceData(Surface);
	if (!Data)
	{
		return {};
	}
	// Older assets have no AuthoringTriangleUVs: the transfer's source corners are the same authoring triangulation on the canonical body.
	return Data->AuthoringTriangleUVs.IsEmpty() ? TConstArrayView<FVector2f>(Data->TransferSourceUVs) : TConstArrayView<FVector2f>(Data->AuthoringTriangleUVs);
}

void SCharacterTattooBuilderUVCanvas::GetFootprints(TArray<FCharacterTattooBuilderStampFootprint>& OutFootprints) const
{
	OutFootprints = GetCachedFootprints();
}

const TArray<FCharacterTattooBuilderStampFootprint>& SCharacterTattooBuilderUVCanvas::GetCachedFootprints() const
{
	static const TArray<FCharacterTattooBuilderStampFootprint> None;
	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	if (!Tool || !ViewModel->IsFootprintsShown())
	{
		return None;
	}
	const FName Surface = GetActiveSurface();
	if (!bFootprintsDirty && Surface == CachedFootprintSurface && Tool->GetRevision() == CachedFootprintRevision)
	{
		return CachedFootprints;
	}

	CachedFootprints.Reset();
	CachedFootprintSurface = Surface;
	CachedFootprintRevision = Tool->GetRevision();
	++FootprintGeneration;
	++FootprintQueries;
	bCachedBatchesValid = false;
	// False only means some projections are still pending: the ready ones are drawn now, and the cache stays dirty so the next paint
	// asks again (the projection's completion also invalidates it through OnStampPreviewReady / OnOutputsUpdated).
	const bool bReady = FootprintSource ? FootprintSource(Surface, CachedFootprints) : Tool->GetStampFootprints(Surface, CachedFootprints);
	bFootprintsDirty = !bReady;
	CachedFootprints.RemoveAll([Surface](const FCharacterTattooBuilderStampFootprint& InFootprint)
		{
			return InFootprint.Surface != Surface || InFootprint.CanvasUVs.Num() < 3;
		});
	CachedOutlines.Reset();
	CachedOutlines.SetNum(CachedFootprints.Num());
	CachedOutlineReady.Init(false, CachedFootprints.Num());
	return CachedFootprints;
}

const TArray<TArray<FVector2f>>& SCharacterTattooBuilderUVCanvas::GetCachedOutline(int32 InIndex) const
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Private;

	if (!CachedOutlineReady[InIndex])
	{
		FootprintOutlineLoops(CachedFootprints[InIndex].CanvasUVs, CachedOutlines[InIndex]);
		CachedOutlineReady[InIndex] = true;
	}
	return CachedOutlines[InIndex];
}

FGuid SCharacterTattooBuilderUVCanvas::FindFootprintAt(const FVector2D& InUV) const
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Private;

	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	if (!Tool)
	{
		return FGuid();
	}
	const TArray<FCharacterTattooBuilderStampFootprint>& Footprints = GetCachedFootprints();
	const FVector2f Point = ToF(InUV);
	FGuid Best;
	int32 BestIndex = INDEX_NONE;
	for (const FCharacterTattooBuilderStampFootprint& Footprint : Footprints)
	{
		FCharacterTattooBuilderLayer Layer;
		const int32 Index = Tool->GetLayerIndex(Footprint.LayerId);
		if (Index <= BestIndex || !Tool->GetLayer(Footprint.LayerId, Layer) || !Layer.bVisible || Layer.Opacity <= 0.f || !Layer.Artwork
			|| Layer.Kind != ECharacterTattooBuilderLayerKind::Stamp)
		{
			continue;
		}
		for (int32 Corner = 0; Corner + 2 < Footprint.CanvasUVs.Num(); Corner += 3)
		{
			if (PointInTriangle(Point, Footprint.CanvasUVs[Corner], Footprint.CanvasUVs[Corner + 1], Footprint.CanvasUVs[Corner + 2]))
			{
				Best = Footprint.LayerId;
				BestIndex = Index;
				break;
			}
		}
	}
	return Best;
}

int32 SCharacterTattooBuilderUVCanvas::PaintLayers(const FCharacterTattooBuilderState& InWorking, FName InSurface, const FGeometry& InGeometry,
	const FVector2D& InOrigin, double InSide, FSlateWindowElementList& OutDrawElements, int32 InLayerId) const
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Private;

	const TArray<FCharacterTattooBuilderStampFootprint>& Footprints = GetCachedFootprints();
	FSlateRenderer* Renderer = FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer() : nullptr;
	const bool bCanDrawFootprints = Renderer && !Footprints.IsEmpty();
	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	const FGuid Selected = Tool ? Tool->GetSelectedLayer() : FGuid();
	TArray<int32> StackIndex;
	TArray<int32> Order;

	if (bCanDrawFootprints)
	{
		// Keep only drawable footprints, ordered by their position in the mixed layer stack.
		StackIndex.Reserve(Footprints.Num());
		for (int32 Index = 0; Index < Footprints.Num(); ++Index)
		{
			const int32 Stack = InWorking.Layers.IndexOfByPredicate([&Footprints, Index](const FCharacterTattooBuilderLayer& InLayer)
				{
					return InLayer.Id == Footprints[Index].LayerId;
				});
			StackIndex.Add(Stack);
			const FCharacterTattooBuilderLayer* Layer = Stack != INDEX_NONE ? &InWorking.Layers[Stack] : nullptr;
			if (Layer && Layer->bVisible && Layer->Opacity > 0.f && Layer->Artwork)
			{
				Order.Add(Index);
			}
		}
		Order.StableSort([&StackIndex](int32 InA, int32 InB)
			{
				return StackIndex[InA] < StackIndex[InB];
			});

		// Window-space vertices are rebuilt only when the footprints, the paint transform, the view or drawn layers changed.
		FFootprintBatchKey Key;
		Key.Generation = FootprintGeneration;
		Key.Transform = InGeometry.GetAccumulatedRenderTransform();
		Key.Origin = ToF(InOrigin);
		Key.Side = static_cast<float>(InSide);
		for (const int32 Index : Order)
		{
			Key.Draws.Emplace(Index, InWorking.Layers[StackIndex[Index]].Opacity);
		}
		if (!bCachedBatchesValid || !(Key == CachedBatchKey))
		{
			CachedBatches.Reset();
			for (const int32 FootprintIndex : Order)
			{
				const FCharacterTattooBuilderStampFootprint& Footprint = Footprints[FootprintIndex];
				const float Opacity = InWorking.Layers[StackIndex[FootprintIndex]].Opacity;
				const int32 NumTriangles = Footprint.CanvasUVs.Num() / 3;
				const bool bHasArtworkUVs = Footprint.ArtworkUVs.Num() == Footprint.CanvasUVs.Num();
				const bool bHasFeather = Footprint.Feather.Num() == Footprint.CanvasUVs.Num();
				for (int32 First = 0; First < NumTriangles; First += FootprintTrianglesPerBatch)
				{
					const int32 Count = FMath::Min(FootprintTrianglesPerBatch, NumTriangles - First);
					FFootprintBatch& NewBatch = CachedBatches.AddDefaulted_GetRef();
					NewBatch.Footprint = FootprintIndex;
					NewBatch.Vertices.Reserve(Count * 3);
					NewBatch.Indices.Reserve(Count * 3);
					for (int32 Corner = First * 3; Corner < (First + Count) * 3; ++Corner)
					{
						const float Alpha = FMath::Clamp(Opacity * (bHasFeather ? Footprint.Feather[Corner] : 1.f), 0.f, 1.f);
						const FColor Tint(255, 255, 255, static_cast<uint8>(FMath::RoundToInt(Alpha * 255.f)));
						NewBatch.Indices.Add(static_cast<SlateIndex>(NewBatch.Vertices.Num()));
						NewBatch.Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Key.Transform, Key.Origin + Footprint.CanvasUVs[Corner] * Key.Side,
							bHasArtworkUVs ? Footprint.ArtworkUVs[Corner] : FVector2f::ZeroVector, Tint));
					}
				}
			}
			CachedBatchKey = MoveTemp(Key);
			bCachedBatchesValid = true;
		}
	}

	int32 LayerId = InLayerId;
	int32 Batch = 0;
	int32 OrderIndex = 0;
	for (int32 Stack = 0; Stack < InWorking.Layers.Num(); ++Stack)
	{
		const FCharacterTattooBuilderLayer& Layer = InWorking.Layers[Stack];
		if (Layer.Kind == ECharacterTattooBuilderLayerKind::UV)
		{
			if (Layer.UV.Surface != InSurface || !Layer.bVisible || Layer.Opacity <= 0.f || !Layer.Artwork)
			{
				continue;
			}
			const FVector2D Extent = Layer.UV.Size * InSide;
			FSlateDrawElement::MakeRotatedBox(OutDrawElements, LayerId++,
				InGeometry.ToPaintGeometry(ToF(Extent), FSlateLayoutTransform(ToF(InOrigin + Layer.UV.Center * InSide - Extent * 0.5))),
				GetTextureBrush(Layer.Artwork), ESlateDrawEffect::None, FMath::DegreesToRadians(Layer.UV.RotationDegrees), TOptional<FVector2f>(),
				FSlateDrawElement::RelativeToElement, FLinearColor(1.f, 1.f, 1.f, Layer.Opacity));
			continue;
		}
		if (!bCanDrawFootprints || OrderIndex >= Order.Num() || StackIndex[Order[OrderIndex]] != Stack)
		{
			continue;
		}

		const int32 FootprintIndex = Order[OrderIndex++];
		const FCharacterTattooBuilderStampFootprint& Footprint = Footprints[FootprintIndex];
		const FSlateResourceHandle Handle = Renderer->GetResourceHandle(*GetTextureBrush(Layer.Artwork));
		for (; Batch < CachedBatches.Num() && CachedBatches[Batch].Footprint == FootprintIndex; ++Batch)
		{
			FSlateDrawElement::MakeCustomVerts(OutDrawElements, LayerId, Handle, CachedBatches[Batch].Vertices, CachedBatches[Batch].Indices, nullptr, 0, 0);
		}

		// Outline: the selected stamp in the selection colour; an ambiguous-overlap footprint in the warning colour.
		// One MakeLines per outline loop.
		const bool bSelected = Footprint.LayerId == Selected;
		if (bSelected || Footprint.bAmbiguousOverlap)
		{
			const FLinearColor Color = bSelected ? FStyleColors::Primary.GetSpecifiedColor() : FStyleColors::Warning.GetSpecifiedColor();
			TArray<FVector2f> Points;
			for (const TArray<FVector2f>& Loop : GetCachedOutline(FootprintIndex))
			{
				Points.Reset(Loop.Num());
				for (const FVector2f& Point : Loop)
				{
					Points.Add(CachedBatchKey.Origin + Point * CachedBatchKey.Side);
				}
				FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, InGeometry.ToPaintGeometry(), Points, ESlateDrawEffect::None, Color, true, bSelected ? 1.5f : 1.f);
			}
		}
		LayerId += 2;
	}
	return LayerId;
}

FVector2D SCharacterTattooBuilderUVCanvas::GetDropSize(const UTexture2D* InArtwork, FName InPresetId) const
{
	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	const UCharacterTattooBuilderConfig* Config = Tool ? Tool->GetConfig() : nullptr;
	const FCharacterTattooBuilderPreset* Preset = Config && !InPresetId.IsNone()
		? Config->Presets.FindByPredicate([InPresetId](const FCharacterTattooBuilderPreset& InPreset)
			{
				return InPreset.Name == InPresetId;
			}) : nullptr;
	const double Width = Preset ? Preset->DefaultUVWidth : FCharacterTattooBuilderPreset().DefaultUVWidth;
	const double Aspect = UE::CharacterEditToolsEditor::Tattoo::Private::GetArtworkAspect(InArtwork);
	return FVector2D(Width, Width * Aspect);
}

bool SCharacterTattooBuilderUVCanvas::DropArtworkAt(UTexture2D* InArtwork, FName InPresetId, const FVector2D& InUV)
{
	UCharacterEditTattooBuilderTool* Tool = Model.Get();
	if (!Tool || DragMode != EDragMode::None)
	{
		return false;
	}
	const FName Surface = GetActiveSurface();
	FText Error;
	FGuid Added;
	if (!InPresetId.IsNone())
	{
		Added = Tool->AddPresetLayer(InPresetId, Surface, InUV, Error);
	}
	else
	{
		FCharacterTattooBuilderUVPlacement Placement;
		Placement.Surface = Surface;
		Placement.Center = InUV;
		Placement.Size = GetDropSize(InArtwork, NAME_None);
		Added = Tool->AddUVLayer(InArtwork, Placement, /*bInMatchTextureAspect*/ true, Error);
	}
	if (!Added.IsValid())
	{
		ViewModel->ReportError(Error);
		return false;
	}
	ViewModel->ReportError(FText::GetEmpty());
	if (Tool->GetSelectedLayer() != Added && !Tool->SetSelectedLayer(Added, Error))
	{
		ViewModel->ReportError(Error);
	}
	ViewModel->SyncFromModel();
	Invalidate(EInvalidateWidgetReason::Paint);
	return true;
}

bool SCharacterTattooBuilderUVCanvas::GetDropPreview(FVector2D& OutCenter, FVector2D& OutSize) const
{
	UTexture2D* Artwork = DropArtwork.Get();
	if (!Artwork)
	{
		return false;
	}
	OutCenter = DropUV;
	OutSize = GetDropSize(Artwork, DropPreset);
	return true;
}

bool SCharacterTattooBuilderUVCanvas::AcceptsDrop(const TSharedPtr<UE::CharacterEditToolsEditor::Tattoo::FArtworkDragDropOp>& InOperation) const
{
	// Only a tile of this session: the op's view-model must still be alive and be this canvas's.
	if (!InOperation.IsValid() || !Model.IsValid() || DragMode != EDragMode::None)
	{
		return false;
	}
	const TSharedPtr<FCharacterTattooBuilderViewModel> OperationViewModel = InOperation->GetViewModel();
	return OperationViewModel.IsValid() && OperationViewModel == ViewModel;
}

bool SCharacterTattooBuilderUVCanvas::UpdateDropPreview(const FGeometry& InGeometry, const FDragDropEvent& InEvent)
{
	const TSharedPtr<UE::CharacterEditToolsEditor::Tattoo::FArtworkDragDropOp> Operation = InEvent.GetOperationAs<UE::CharacterEditToolsEditor::Tattoo::FArtworkDragDropOp>();
	if (!AcceptsDrop(Operation))
	{
		return false;
	}
	const FVector2D UV = ScreenToUV(InGeometry, FVector2D(InEvent.GetScreenSpacePosition()));
	const bool bOverAtlas = UV.X >= 0.0 && UV.X <= 1.0 && UV.Y >= 0.0 && UV.Y <= 1.0;
	// Over the atlas: the ghost replaces the decorator and the cursor grabs; elsewhere on the canvas: no drop here.
	Operation->SetDecoratorVisibility(!bOverAtlas);
	Operation->SetCursorOverride(bOverAtlas ? EMouseCursor::GrabHand : EMouseCursor::SlashedCircle);
	if (bOverAtlas)
	{
		DropArtwork = Operation->GetArtwork();
		DropPreset = Operation->GetPresetId();
		DropUV = UV;
	}
	else
	{
		DropArtwork.Reset();
	}
	Invalidate(EInvalidateWidgetReason::Paint);
	return bOverAtlas;
}

void SCharacterTattooBuilderUVCanvas::OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	UpdateDropPreview(MyGeometry, DragDropEvent);
}

FReply SCharacterTattooBuilderUVCanvas::OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	return UpdateDropPreview(MyGeometry, DragDropEvent) ? FReply::Handled() : FReply::Unhandled();
}

void SCharacterTattooBuilderUVCanvas::OnDragLeave(const FDragDropEvent& DragDropEvent)
{
	DropArtwork.Reset();
	if (const TSharedPtr<UE::CharacterEditToolsEditor::Tattoo::FArtworkDragDropOp> Operation = DragDropEvent.GetOperationAs<UE::CharacterEditToolsEditor::Tattoo::FArtworkDragDropOp>())
	{
		Operation->SetDecoratorVisibility(true);
		Operation->SetCursorOverride(TOptional<EMouseCursor::Type>());
	}
	Invalidate(EInvalidateWidgetReason::Paint);
}

FReply SCharacterTattooBuilderUVCanvas::OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	DropArtwork.Reset();
	Invalidate(EInvalidateWidgetReason::Paint);
	const TSharedPtr<UE::CharacterEditToolsEditor::Tattoo::FArtworkDragDropOp> Operation = DragDropEvent.GetOperationAs<UE::CharacterEditToolsEditor::Tattoo::FArtworkDragDropOp>();
	if (!AcceptsDrop(Operation))
	{
		return FReply::Unhandled();
	}
	const FVector2D UV = ScreenToUV(MyGeometry, FVector2D(DragDropEvent.GetScreenSpacePosition()));
	if (UV.X < 0.0 || UV.X > 1.0 || UV.Y < 0.0 || UV.Y > 1.0)
	{
		return FReply::Unhandled();
	}
	DropArtworkAt(Operation->GetArtwork(), Operation->GetPresetId(), UV);
	// Handled even when the model refused (the reason is on the status line): the op must not fall through to a viewport drop.
	return FReply::Handled().SetUserFocus(SharedThis(this));
}

int32 SCharacterTattooBuilderUVCanvas::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Private;

	// Brushes of collected artwork (e.g. a library tile's texture after the drop) are dropped.
	for (auto It = Brushes.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}

	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	const FVector2D LocalSize(AllottedGeometry.GetLocalSize());
	const double Side = GetSide(LocalSize);
	const FVector2D Origin = GetOrigin(LocalSize);
	const FName Surface = GetActiveSurface();
	const FSlateBrush* White = FAppStyle::GetBrush(TEXT("WhiteBrush"));
	const FLinearColor SelectionColor = FStyleColors::Primary.GetSpecifiedColor();
	const FLinearColor HandleColor = FStyleColors::Foreground.GetSpecifiedColor();
	auto ToLocal = [&Origin, Side](const FVector2D& InUV)
	{
		return ToF(Origin + InUV * Side);
	};

	// 1. Background.
	OutDrawElements.PushClip(FSlateClippingZone(AllottedGeometry));
	FSlateDrawElement::MakeBox(OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(), White, ESlateDrawEffect::None, FStyleColors::Background.GetSpecifiedColor());

	if (!Tool)
	{
		OutDrawElements.PopClip();
		return LayerId;
	}

	// 2. Clip to the atlas square.
	const FVector2D ScreenStart(AllottedGeometry.LocalToAbsolute(ToF(Origin)));
	const FVector2D ScreenEnd(AllottedGeometry.LocalToAbsolute(ToF(Origin + FVector2D(Side))));
	OutDrawElements.PushClip(FSlateClippingZone(FSlateRect(ScreenStart.X, ScreenStart.Y, ScreenEnd.X, ScreenEnd.Y)));

	// 3. Guide texture, else a 16 x 16 checkerboard.
	UTexture2D* Guide = ViewModel->AreGuidesShown() ? ViewModel->GetGuideTexture(Surface) : nullptr;
	LayerId = PaintAtlasBackground(Guide ? GetTextureBrush(Guide) : nullptr, Origin, Side, AllottedGeometry, OutDrawElements, LayerId);

	// 4. UV layers and stamp footprints interleaved in the mixed stack order (bottom first).
	const FCharacterTattooBuilderState Working = Tool->GetWorkingState();
	LayerId = PaintLayers(Working, Surface, AllottedGeometry, Origin, Side, OutDrawElements, LayerId);

	// 4c. Drop ghost of a library tile hovering over the atlas.
	{
		FVector2D DropCenter;
		FVector2D DropSize;
		if (GetDropPreview(DropCenter, DropSize))
		{
			const FVector2D Extent = DropSize * Side;
			const FVector2D TopLeft = Origin + DropCenter * Side - Extent * 0.5;
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(ToF(Extent), FSlateLayoutTransform(ToF(TopLeft))),
				GetTextureBrush(DropArtwork.Get()), ESlateDrawEffect::None, FLinearColor(1.f, 1.f, 1.f, 0.6f));
			FSlateDrawElement::MakeLines(OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(),
				{ ToF(TopLeft), ToF(TopLeft + FVector2D(Extent.X, 0.0)), ToF(TopLeft + Extent), ToF(TopLeft + FVector2D(0.0, Extent.Y)), ToF(TopLeft) },
				ESlateDrawEffect::None, SelectionColor, true, 1.f);
		}
	}

	// 5a. Ambiguous regions of the current body, hatched, while the selected layer is flagged for touching one.
	{
		TArray<FBox2f> Regions;
		GetAmbiguousOverlayRegions(Regions);
		const FLinearColor Warning = FStyleColors::Warning.GetSpecifiedColor();
		for (const FBox2f& Region : Regions)
		{
			const FVector2f Min = ToLocal(FVector2D(Region.Min));
			const FVector2f Max = ToLocal(FVector2D(Region.Max));
			const FVector2f Extent = FVector2f::Max(Max - Min, FVector2f(1.f));
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(Extent, FSlateLayoutTransform(Min)), White,
				ESlateDrawEffect::None, Warning.CopyWithNewOpacity(0.2f));
			const FVector2D ClipStart(AllottedGeometry.LocalToAbsolute(Min));
			const FVector2D ClipEnd(AllottedGeometry.LocalToAbsolute(Min + Extent));
			OutDrawElements.PushClip(FSlateClippingZone(FSlateRect(ClipStart.X, ClipStart.Y, ClipEnd.X, ClipEnd.Y)));
			constexpr float Spacing = 6.f;
			for (float Offset = -Extent.Y; Offset < Extent.X; Offset += Spacing)
			{
				FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, AllottedGeometry.ToPaintGeometry(),
					{ Min + FVector2f(Offset, Extent.Y), Min + FVector2f(Offset + Extent.Y, 0.f) }, ESlateDrawEffect::None, Warning.CopyWithNewOpacity(0.8f), true, 1.f);
			}
			OutDrawElements.PopClip();
			FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, AllottedGeometry.ToPaintGeometry(),
				{ Min, FVector2f(Max.X, Min.Y), Max, FVector2f(Min.X, Max.Y), Min }, ESlateDrawEffect::None, Warning, true, 1.5f);
		}
		if (!Regions.IsEmpty())
		{
			LayerId += 2;
		}
	}

	// 5b. Authoring-UV triangle wireframe ("Mesh"): faint, thin lines keep the mesh guide unobtrusive.
	{
		LayerId = PaintMeshWireframe(GetMeshTriangles(), Origin, Side, AllottedGeometry, OutDrawElements, LayerId);
	}

	// 5c. Guide edges (island boundaries) from the surface data: a dark 3.4 px pass under a light 1.6 px one.
	if (ViewModel->IsUVWireframeShown())
	{
		if (const UCharacterTattooBuilderSurfaceData* Data = ViewModel->GetSurfaceData(Surface); Data && Data->GuideEdges.Num() >= 2)
		{
			for (int32 Pass = 0; Pass < 2; ++Pass)
			{
				const FLinearColor Color = Pass ? FStyleColors::Foreground.GetSpecifiedColor() : FStyleColors::Background.GetSpecifiedColor();
				for (int32 Index = 0; Index + 1 < Data->GuideEdges.Num(); Index += 2)
				{
					FSlateDrawElement::MakeLines(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(),
						{ ToLocal(FVector2D(Data->GuideEdges[Index])), ToLocal(FVector2D(Data->GuideEdges[Index + 1])) },
						ESlateDrawEffect::None, Color, true, Pass ? 1.6f : 3.4f);
				}
				++LayerId;
			}
		}
	}

	// 6. Pop the atlas clip.
	OutDrawElements.PopClip();

	// 6b. Anatomical labels of the surface config, drawn over the atlas edge.
	{
		TArray<FLabelLayout> Labels;
		GetLabelLayout(LocalSize, Labels);
		LayerId = PaintLabels(Labels, Origin, Side, AllottedGeometry, OutDrawElements, LayerId);
	}

	// 7. Selection overlay: outline, stem to the rotate handle, handles, and the readout during a drag.
	FCharacterTattooBuilderLayer Selected;
	if (GetEditableSelection(Selected))
	{
		auto At = [&Selected, &ToLocal](const FVector2D& InHandle)
		{
			return ToLocal(UVUtils::HandlePoint(Selected.UV.Center, Selected.UV.Size, Selected.UV.RotationDegrees, InHandle));
		};

		const TArray<FVector2f> Corners = { At(FVector2D(0, 0)), At(FVector2D(1, 0)), At(FVector2D(1, 1)), At(FVector2D(0, 1)), At(FVector2D(0, 0)) };
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(), Corners, ESlateDrawEffect::None, SelectionColor, true, 1.5f);
		const bool bFlipped = IsRotateHandleFlipped(LocalSize, Selected);
		const FVector2f RotatePoint = At(GetHandle(LocalSize, Selected, RotateHandleIndex));
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(), { At(FVector2D(0.5, bFlipped ? 1.0 : 0.0)), RotatePoint },
			ESlateDrawEffect::None, SelectionColor, true, 1.5f);

		for (int32 Index = 0; Index < NumHandles; ++Index)
		{
			const FVector2f Position = At(GetHandle(LocalSize, Selected, Index));
			const float Width = Index == RotateHandleIndex ? 10.f : 7.f;
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(FVector2f(Width + 2.f), FSlateLayoutTransform(Position - FVector2f((Width + 2.f) * 0.5f))),
				White, ESlateDrawEffect::None, SelectionColor);
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 1, AllottedGeometry.ToPaintGeometry(FVector2f(Width), FSlateLayoutTransform(Position - FVector2f(Width * 0.5f))),
				White, ESlateDrawEffect::None, HandleColor);
		}
		LayerId += 2;

		if (DragMode == EDragMode::Move || DragMode == EDragMode::Resize || DragMode == EDragMode::Rotate)
		{
			const FString Text = DragMode == EDragMode::Rotate
				? FString::Printf(TEXT("%.1f°"), Selected.UV.RotationDegrees)
				: DragMode == EDragMode::Resize
					? FString::Printf(TEXT("W %.3f   H %.3f"), Selected.UV.Size.X, Selected.UV.Size.Y)
					: FString::Printf(TEXT("U %.3f   V %.3f"), Selected.UV.Center.X, Selected.UV.Center.Y);
			const FSlateFontInfo Font = FAppStyle::GetFontStyle(TEXT("SmallFont"));
			const FVector2f Measured = FVector2f(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Text, Font));
			const FVector2f Extent = Measured + FVector2f(14.f, 8.f);
			float Bottom = RotatePoint.Y;
			float Top = RotatePoint.Y;
			for (const FVector2f& Corner : Corners)
			{
				Bottom = FMath::Max(Bottom, Corner.Y);
				Top = FMath::Min(Top, Corner.Y);
			}
			FVector2f Position(ToLocal(Selected.UV.Center).X - Extent.X * 0.5f, Bottom + 10.f);
			if (Position.Y + Extent.Y > LocalSize.Y - 4.0)
			{
				Position.Y = Top - Extent.Y - 10.f;
			}
			Position.X = FMath::Clamp(Position.X, 4.f, FMath::Max(4.f, static_cast<float>(LocalSize.X) - Extent.X - 4.f));
			Position.Y = FMath::Clamp(Position.Y, 4.f, FMath::Max(4.f, static_cast<float>(LocalSize.Y) - Extent.Y - 4.f));
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(Extent, FSlateLayoutTransform(Position)), White,
				ESlateDrawEffect::None, FStyleColors::Recessed.GetSpecifiedColor());
			FSlateDrawElement::MakeText(OutDrawElements, LayerId++, AllottedGeometry.ToPaintGeometry(Extent, FSlateLayoutTransform(Position + FVector2f(7.f, 4.f))),
				Text, Font, ESlateDrawEffect::None, HandleColor);
		}
	}

	OutDrawElements.PopClip();
	return LayerId;
}

FReply SCharacterTattooBuilderUVCanvas::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	UCharacterEditTattooBuilderTool* Tool = Model.Get();
	if (!Tool || DragMode != EDragMode::None)
	{
		return FReply::Unhandled();
	}

	const FVector2D LocalSize(MyGeometry.GetLocalSize());
	const FVector2D Local(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	const FKey Button = MouseEvent.GetEffectingButton();
	const FCharacterTattooBuilderInputSettings& Input = ViewModel->GetInputSettings();
	const bool bSelectButton = Input.SelectButton.IsValid() && Button == Input.SelectButton;
	// The preprocessor sees the key while another widget has focus; the canvas' own key events cover direct delivery.
	bPanHoldKeyDown = bPanHoldKeyDown || (PanHoldKeyInputProcessor.IsValid() && PanHoldKeyInputProcessor->IsPanHoldKeyDown());

	// 1. Pan: the pan button, or the select button with the pan hold key held (defaults: MMB, Space + LMB).
	if ((Input.PanButton.IsValid() && Button == Input.PanButton) || (bSelectButton && bPanHoldKeyDown))
	{
		DragMode = EDragMode::Pan;
		ViewModel->SetDragging(true);
		PanButton = Button;
		PanStartLocal = Local;
		PanSurface = GetActiveSurface();
		PanAtStart = ViewModel->GetView(PanSurface).Pan;
		return FReply::Handled().CaptureMouse(SharedThis(this)).SetUserFocus(SharedThis(this));
	}
	if (!bSelectButton)
	{
		return FReply::Unhandled();
	}

	const FVector2D UV = LocalToUV(LocalSize, Local);
	FText Error;

	// 2. Handles of the selected visible layer of the active surface (nearest wins).
	FCharacterTattooBuilderLayer Hit;
	DragHandle = INDEX_NONE;
	if (GetEditableSelection(Hit))
	{
		DragHandle = FindHandleAt(LocalSize, Hit, Local);
	}

	if (DragHandle == INDEX_NONE)
	{
		// 3. Topmost layer under the pointer: a UV layer or a stamp footprint, whichever is higher in the stack; 4. empty space deselects.
		const bool bInsideAtlas = UV.X >= 0.0 && UV.X <= 1.0 && UV.Y >= 0.0 && UV.Y <= 1.0;
		FGuid HitId = bInsideAtlas ? Tool->FindUVLayerAt(GetActiveSurface(), UV) : FGuid();
		const FGuid StampId = bInsideAtlas ? FindFootprintAt(UV) : FGuid();
		if (StampId.IsValid() && (!HitId.IsValid() || Tool->GetLayerIndex(StampId) > Tool->GetLayerIndex(HitId)))
		{
			HitId = StampId;
		}
		if (HitId != Tool->GetSelectedLayer() && !Tool->SetSelectedLayer(HitId, Error))
		{
			ViewModel->ReportError(Error);
		}
		ViewModel->SyncFromModel();
		// Stamps are selected, not dragged, on the canvas (they move on the skin in the viewport).
		if (!HitId.IsValid() || !Tool->GetLayer(HitId, Hit) || Hit.Kind != ECharacterTattooBuilderLayerKind::UV)
		{
			Invalidate(EInvalidateWidgetReason::Paint);
			return FReply::Handled().SetUserFocus(SharedThis(this));
		}
	}

	// 5. Snapshot the start layer and UV; the drag always works from it.
	StartLayer = Hit;
	StartUV = UV;
	DragMode = DragHandle == INDEX_NONE ? EDragMode::Move : DragHandle == RotateHandleIndex ? EDragMode::Rotate : EDragMode::Resize;
	ViewModel->SetDragging(true);
	Invalidate(EInvalidateWidgetReason::Paint);
	return FReply::Handled().CaptureMouse(SharedThis(this)).SetUserFocus(SharedThis(this));
}

void SCharacterTattooBuilderUVCanvas::UpdateDrag(const FVector2D& InUV, const FPointerEvent& InEvent) const
{
	namespace UVUtils = UE::CharacterEditTools::Tattoo::UVUtils;

	UCharacterEditTattooBuilderTool* Tool = Model.Get();
	if (!Tool)
	{
		return;
	}

	const UCharacterTattooBuilderConfig* Config = Tool->GetConfig();
	const FVector2D Delta = InUV - StartUV;
	FCharacterTattooBuilderLayer Layer = StartLayer;
	FCharacterTattooBuilderUVPlacement& Placement = Layer.UV;
	const FCharacterTattooBuilderUVPlacement& Start = StartLayer.UV;

	switch (DragMode)
	{
		case EDragMode::Move:
			// Preserve the full pointer delta; the layer may move outside the atlas.
			Placement.Center = Start.Center + Delta;
			break;

		case EDragMode::Rotate:
		{
			double Angle = Start.RotationDegrees + UE::CharacterEditToolsEditor::Tattoo::Private::SignedAngleDegrees(StartUV - Start.Center, InUV - Start.Center);
			if (ViewModel->IsRotateSnapDown(InEvent))
			{
				Angle = FMath::GridSnap(Angle, ViewModel->GetRotateSnapDegrees());
			}
			Placement.RotationDegrees = static_cast<float>(Angle);
			break;
		}

		case EDragMode::Resize:
		{
			const FVector2D Handle = Handles[DragHandle];
			const FVector2f Range = Config ? Config->Limits.HandleUVSizeRange : FCharacterTattooBuilderLimits().HandleUVSizeRange;
			// Grab offset kept: the handle moves by the pointer delta (no jump on the first move).
			const FVector2D Pointer = UVUtils::HandlePoint(Start.Center, Start.Size, Start.RotationDegrees, Handle) + Delta;
			Placement.Size = UVUtils::Resize(Start.Center, Start.Size, Start.RotationDegrees, Handle, Pointer, StartLayer.bAspectLocked != ViewModel->IsAspectLockInvertDown(InEvent), Range.X, Range.Y);
			break;
		}

		default:
			return;
	}

	FText Error;
	if (!Tool->PreviewLayer(Layer, Error))
	{
		ViewModel->ReportError(Error);
	}
}

FReply SCharacterTattooBuilderUVCanvas::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (DragMode == EDragMode::Pan)
	{
		FCharacterTattooBuilderViewModel::FCanvasView View = ViewModel->GetView(PanSurface);
		View.Pan = PanAtStart + FVector2D(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition())) - PanStartLocal;
		ViewModel->SetView(PanSurface, View);
		return FReply::Handled();
	}
	if (DragMode == EDragMode::None)
	{
		return FReply::Unhandled();
	}

	UpdateDrag(ScreenToUV(MyGeometry, FVector2D(MouseEvent.GetScreenSpacePosition())), MouseEvent);
	Invalidate(EInvalidateWidgetReason::Paint);
	return FReply::Handled();
}

void SCharacterTattooBuilderUVCanvas::EndDrag()
{
	DragMode = EDragMode::None;
	DragHandle = INDEX_NONE;
	ViewModel->SetDragging(false);
	if (UCharacterEditTattooBuilderTool* Tool = Model.Get())
	{
		// No-op when the press didn't change anything (a plain click).
		Tool->Commit(LOCTEXT("TransformTattoo", "Transform Tattoo"));
	}
	Invalidate(EInvalidateWidgetReason::Paint);
}

FReply SCharacterTattooBuilderUVCanvas::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (DragMode == EDragMode::Pan && MouseEvent.GetEffectingButton() == PanButton)
	{
		DragMode = EDragMode::None;
		ViewModel->SetDragging(false);
		return FReply::Handled().ReleaseMouseCapture();
	}
	if ((DragMode == EDragMode::Move || DragMode == EDragMode::Resize || DragMode == EDragMode::Rotate) && MouseEvent.GetEffectingButton() == ViewModel->GetInputSettings().SelectButton)
	{
		EndDrag();
		return FReply::Handled().ReleaseMouseCapture();
	}
	return FReply::Unhandled();
}

FReply SCharacterTattooBuilderUVCanvas::OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (DragMode != EDragMode::None)
	{
		return FReply::Handled();
	}
	ZoomAt(FVector2D(MyGeometry.GetLocalSize()), FVector2D(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition())), MouseEvent.GetWheelDelta());
	return FReply::Handled();
}

void SCharacterTattooBuilderUVCanvas::OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	// Lost capture mid-drag cancels the live edit; a finished pan keeps its offset.
	if (DragMode == EDragMode::Pan)
	{
		DragMode = EDragMode::None;
		ViewModel->SetDragging(false);
	}
	else if (DragMode != EDragMode::None)
	{
		CancelGesture();
	}
}

FReply SCharacterTattooBuilderUVCanvas::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	const FKey PanHoldKey = ViewModel->GetInputSettings().PanHoldKey;
	if (PanHoldKey.IsValid() && InKeyEvent.GetKey() == PanHoldKey)
	{
		bPanHoldKeyDown = true;
		return FReply::Handled();
	}

	// Commands: CancelGesture runs only during a gesture, FitView and the layer commands only outside one.
	const bool bWasGesture = DragMode != EDragMode::None;
	if (CommandList->ProcessCommandBindings(InKeyEvent))
	{
		Invalidate(EInvalidateWidgetReason::Paint);
		FReply Reply = FReply::Handled();
		if (bWasGesture && DragMode == EDragMode::None)
		{
			Reply.ReleaseMouseCapture();
		}
		return Reply;
	}

	// No structural edits while a gesture is live: every other key is swallowed.
	return bWasGesture ? FReply::Handled() : FReply::Unhandled();
}

FReply SCharacterTattooBuilderUVCanvas::OnKeyUp(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	const FKey PanHoldKey = ViewModel->GetInputSettings().PanHoldKey;
	if (PanHoldKey.IsValid() && InKeyEvent.GetKey() == PanHoldKey)
	{
		bPanHoldKeyDown = false;
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

void SCharacterTattooBuilderUVCanvas::OnFocusLost(const FFocusEvent& InFocusEvent)
{
	bPanHoldKeyDown = false;
	SLeafWidget::OnFocusLost(InFocusEvent);
}

// ---------------- SCharacterTattooBuilderUVCanvasView ----------------

void SCharacterTattooBuilderUVCanvasView::Construct(const FArguments& InArgs)
{
	Model = InArgs._Model;
	ViewModel = InArgs._ViewModel;
	check(ViewModel.IsValid());

	const FCheckBoxStyle& ToggleStyle = FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>(TEXT("ToggleButtonCheckbox"));
	const FSlateFontInfo SmallFont = FAppStyle::GetFontStyle(TEXT("SmallFont"));

	auto MakeToggle = [this, &ToggleStyle, &SmallFont](TAttribute<FText> InLabel, const FText& InTip, bool (FCharacterTattooBuilderViewModel::*InGet)() const,
		void (FCharacterTattooBuilderViewModel::*InSet)(bool))
	{
		return SNew(SCheckBox)
			.Style(&ToggleStyle)
			.Padding(FMargin(5.f, 2.f))
			.ToolTipText(InTip)
			.IsChecked_Lambda([this, InGet]()
				{
					return (ViewModel.Get()->*InGet)() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
			.OnCheckStateChanged_Lambda([this, InSet](ECheckBoxState InState)
				{
					(ViewModel.Get()->*InSet)(InState == ECheckBoxState::Checked);
				})
			[
				SNew(STextBlock).Text(InLabel).Font(SmallFont)
			];
	};

	// Per-surface toggles (saved per project by the view-model), shown only when the active surface has something to draw.
	auto MakeSurfaceToggle = [this, &ToggleStyle, &SmallFont](const FText& InLabel, const FText& InTip, bool (FCharacterTattooBuilderViewModel::*InGet)(FName) const,
		void (FCharacterTattooBuilderViewModel::*InSet)(FName, bool), TFunction<bool(FName)> InAvailable)
	{
		auto ActiveSurface = [this]()
		{
			const UCharacterEditTattooBuilderTool* Tool = Model.Get();
			return Tool ? Tool->GetActiveSurface() : NAME_None;
		};
		return SNew(SCheckBox)
			.Style(&ToggleStyle)
			.Padding(FMargin(5.f, 2.f))
			.ToolTipText(InTip)
			.Visibility_Lambda([ActiveSurface, InAvailable]()
				{
					return InAvailable(ActiveSurface()) ? EVisibility::Visible : EVisibility::Collapsed;
				})
			.IsChecked_Lambda([this, ActiveSurface, InGet]()
				{
					return (ViewModel.Get()->*InGet)(ActiveSurface()) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
			.OnCheckStateChanged_Lambda([this, ActiveSurface, InSet](ECheckBoxState InState)
				{
					(ViewModel.Get()->*InSet)(ActiveSurface(), InState == ECheckBoxState::Checked);
				})
			[
				SNew(STextBlock).Text(InLabel).Font(SmallFont)
			];
	};

	auto IconButton = [](const FName InIcon, const FText& InTip, TFunction<void()> InAction)
	{
		return SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), TEXT("SimpleButton"))
			.ContentPadding(2.f)
			.ToolTipText(InTip)
			.OnClicked_Lambda([InAction]()
				{
					InAction();
					return FReply::Handled();
				})
			[
				SNew(SImage).Image(FAppStyle::GetBrush(InIcon)).ColorAndOpacity(FSlateColor::UseForeground())
			];
	};

	const TAttribute<FText> GuideLabel = TAttribute<FText>::CreateLambda([this]()
		{
			const UCharacterEditTattooBuilderTool* Tool = Model.Get();
			const UCharacterTattooBuilderConfig* Config = Tool ? Tool->GetConfig() : nullptr;
			const FCharacterTattooBuilderSurfaceConfig* Surface = Config ? Config->FindSurface(Tool->GetActiveSurface()) : nullptr;
			const FText Name = Surface && !Surface->DisplayName.IsEmpty() ? Surface->DisplayName : FText::FromName(Surface ? Surface->Name : NAME_None);
			return FText::Format(LOCTEXT("GuideToggle", "{0} texture"), Name);
		});

	// Two fixed rows (no wrap box: its first-frame height estimate leaves a gap at narrow widths).
	// Row 1: surface tabs left, zoom −/%/+/Fit right. Row 2: guide toggles.
	const TSharedRef<SWidget> ZoomControls =
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				IconButton(TEXT("Icons.Minus"), LOCTEXT("ZoomOut", "Zoom out"), [this]()
					{
						ZoomBy(-1.f);
					})
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SBox).WidthOverride(40.f)
				[
					SNew(STextBlock)
					.Justification(ETextJustify::Center)
					.Font(SmallFont)
					.Text_Lambda([this]()
						{
							const UCharacterEditTattooBuilderTool* Tool = Model.Get();
							const float Zoom = ViewModel->GetView(Tool ? Tool->GetActiveSurface() : NAME_None).Zoom;
							return FText::Format(LOCTEXT("ZoomPercent", "{0}%"), FText::AsNumber(FMath::RoundToInt(Zoom * 100.f)));
						})
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				IconButton(TEXT("Icons.Plus"), LOCTEXT("ZoomIn", "Zoom in"), [this]()
					{
						ZoomBy(1.f);
					})
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2.f, 0.f)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), TEXT("SimpleButton"))
				.ContentPadding(FMargin(4.f, 1.f))
				.ToolTipText_Lambda([]()
					{
						const FText Chord = FCharacterTattooBuilderCommands::Get().FitView->GetInputText();
						return Chord.IsEmpty() ? LOCTEXT("FitTipNoKey", "Fit the atlas to the canvas")
							: FText::Format(LOCTEXT("FitTip", "Fit the atlas to the canvas ({0})"), Chord);
					})
				.OnClicked_Lambda([this]()
					{
						if (const UCharacterEditTattooBuilderTool* Tool = Model.Get())
						{
							ViewModel->ResetView(Tool->GetActiveSurface());
						}
						return FReply::Handled();
					})
				[
					SNew(STextBlock).Text(LOCTEXT("Fit", "Fit")).Font(SmallFont)
				]
			];

	const TSharedRef<SWidget> Toolbar = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				MakeSurfaceTabs()
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				ZoomControls
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
			[
				MakeToggle(GuideLabel, LOCTEXT("GuideTip", "Show the surface's guide texture behind the layers"),
					&FCharacterTattooBuilderViewModel::AreGuidesShown, &FCharacterTattooBuilderViewModel::SetGuidesShown)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
			[
				MakeToggle(LOCTEXT("Islands", "Islands"), LOCTEXT("IslandsTip", "Show the UV island boundaries of the surface"),
					&FCharacterTattooBuilderViewModel::IsUVWireframeShown, &FCharacterTattooBuilderViewModel::SetUVWireframeShown)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
			[
				MakeSurfaceToggle(LOCTEXT("Mesh", "Mesh"), LOCTEXT("MeshTip", "Show the authoring mesh edges of the surface"),
					&FCharacterTattooBuilderViewModel::IsMeshShown, &FCharacterTattooBuilderViewModel::SetMeshShown,
					[this](FName InSurface)
					{
						const UCharacterTattooBuilderSurfaceData* Data = ViewModel->GetSurfaceData(InSurface);
						return Data && (!Data->AuthoringTriangleUVs.IsEmpty() || !Data->TransferSourceUVs.IsEmpty());
					})
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				MakeSurfaceToggle(LOCTEXT("Labels", "Labels"), LOCTEXT("LabelsTip", "Show the anatomical labels of the surface (the character's left and right)"),
					&FCharacterTattooBuilderViewModel::IsLabelsShown, &FCharacterTattooBuilderViewModel::SetLabelsShown,
					[this](FName InSurface)
					{
						const UCharacterEditTattooBuilderTool* Tool = Model.Get();
						const UCharacterTattooBuilderConfig* Config = Tool ? Tool->GetConfig() : nullptr;
						const FCharacterTattooBuilderSurfaceConfig* Surface = Config ? Config->FindSurface(InSurface) : nullptr;
						return Surface && !Surface->CanvasLabels.IsEmpty();
					})
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f, 0.f, 0.f)
			[
				// The ToggleFootprints command (remappable chord), shown when the model has stamps.
				SNew(SCheckBox)
				.Style(&ToggleStyle)
				.Padding(FMargin(5.f, 2.f))
				.ToolTipText_Lambda([]()
					{
						const FText Chord = FCharacterTattooBuilderCommands::Get().ToggleFootprints->GetInputText();
						const FText Tip = LOCTEXT("FootprintsTip", "Show where the surface stamps land on this UV layout");
						return Chord.IsEmpty() ? Tip : FText::Format(LOCTEXT("TipWithChord", "{0} ({1})"), Tip, Chord);
					})
				.Visibility_Lambda([this]()
					{
						const UCharacterEditTattooBuilderTool* Tool = Model.Get();
						const bool bStamps = Tool && Tool->GetLayers().ContainsByPredicate([](const FCharacterTattooBuilderLayer& InLayer)
							{
								return InLayer.Kind == ECharacterTattooBuilderLayerKind::Stamp;
							});
						return bStamps ? EVisibility::Visible : EVisibility::Collapsed;
					})
				.IsChecked_Lambda([this]()
					{
						return ViewModel->IsFootprintsShown() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
				.OnCheckStateChanged_Lambda([this](ECheckBoxState)
					{
						ExecuteCanvasCommand(FCharacterTattooBuilderCommands::Get().ToggleFootprints);
					})
				[
					SNew(STextBlock).Text(LOCTEXT("Footprints", "Footprints")).Font(SmallFont)
				]
			]
		];

	// Bottom rows: Lock ratio + Hide outfit, then the hint on its own row so it
	// does not wrap into a column at panel widths.
	const TSharedRef<SWidget> Content = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(4.f, 2.f)
		[
			Toolbar
		]
		+ SVerticalBox::Slot().FillHeight(1.f)
		[
			SAssignNew(Canvas, SCharacterTattooBuilderUVCanvas)
			.Model(Model)
			.ViewModel(ViewModel)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(4.f, 2.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SCheckBox)
				.Style(&ToggleStyle)
				.Padding(FMargin(5.f, 2.f))
				.ToolTipText_Lambda([this]()
					{
						const ECharacterTattooBuilderModifierKey Modifier = ViewModel->GetInputSettings().AspectLockInvertModifier;
						return Modifier == ECharacterTattooBuilderModifierKey::None
							? LOCTEXT("LockRatioTipNoKey", "Keep the width/height ratio of the selected layer when resizing")
							: FText::Format(LOCTEXT("LockRatioTip", "Keep the width/height ratio of the selected layer when resizing ({0} inverts)"),
								FCharacterTattooBuilderViewModel::GetModifierDisplayName(Modifier));
					})
				.IsEnabled_Lambda([this]()
					{
						const UCharacterEditTattooBuilderTool* Tool = Model.Get();
						return Tool && Tool->GetSelectedLayer().IsValid() && !ViewModel->IsDragging();
					})
				.IsChecked_Lambda([this]()
					{
						const UCharacterEditTattooBuilderTool* Tool = Model.Get();
						FCharacterTattooBuilderLayer Layer;
						return Tool && Tool->GetLayer(Tool->GetSelectedLayer(), Layer) && Layer.bAspectLocked ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
				.OnCheckStateChanged_Lambda([this](ECheckBoxState InState)
					{
						if (UCharacterEditTattooBuilderTool* Tool = Model.Get())
						{
							FText Error;
							if (!Tool->SetAspectLocked(Tool->GetSelectedLayer(), InState == ECheckBoxState::Checked, Error))
							{
								ViewModel->ReportError(Error);
							}
						}
					})
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(SImage).Image(FAppStyle::GetBrush(TEXT("Icons.Link"))).ColorAndOpacity(FSlateColor::UseForeground())
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f, 0.f, 0.f)
					[
						SNew(STextBlock).Text(LOCTEXT("LockRatio", "Lock ratio")).Font(SmallFont)
					]
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f, 0.f, 0.f)
			[
				// The ToggleHideOutfit command: enabled when the config allows it and the host can hide something (CanHideWardrobe).
				SNew(SCheckBox)
				.Style(&ToggleStyle)
				.Padding(FMargin(5.f, 2.f))
				.ToolTipText_Lambda([]()
					{
						const FText Chord = FCharacterTattooBuilderCommands::Get().ToggleHideOutfit->GetInputText();
						const FText Tip = LOCTEXT("HideOutfitTip", "Temporarily hide the outfit while stamping or editing tattoos on the body. Previous visibility returns when switched off or body placement ends.");
						return Chord.IsEmpty() ? Tip : FText::Format(LOCTEXT("TipWithChord", "{0} ({1})"), Tip, Chord);
					})
				.IsEnabled_Lambda([this]()
					{
						const TSharedPtr<FUICommandList> Commands = Canvas.IsValid() ? Canvas->GetCommandList() : nullptr;
						const FUIAction* Action = Commands ? Commands->GetActionForCommand(FCharacterTattooBuilderCommands::Get().ToggleHideOutfit) : nullptr;
						return Action && Action->CanExecute();
					})
				.IsChecked_Lambda([this]()
					{
						const UCharacterEditTattooBuilderTool* Tool = Model.Get();
						return Tool && Tool->IsWardrobeHiddenByTool() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
				.OnCheckStateChanged_Lambda([this](ECheckBoxState)
					{
						ExecuteCanvasCommand(FCharacterTattooBuilderCommands::Get().ToggleHideOutfit);
					})
				[
					SNew(STextBlock).Text(LOCTEXT("HideOutfit", "Hide outfit")).Font(SmallFont)
				]
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(4.f, 0.f, 4.f, 2.f)
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.Font(SmallFont)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.Text_Lambda([this]()
				{
					return ViewModel->GetCanvasHint();
				})
		];

	// Minimum width: a narrower host scrolls the view horizontally instead of overlapping the toolbar.
	ChildSlot
	[
		SNew(SScrollBox)
		.Orientation(Orient_Horizontal)
		+ SScrollBox::Slot().FillSize(1.f).MinSize(GetMinViewWidth(Model.Get()))
		[
			// Desired width capped at the minimum: wrapped text (the hint) reports its unwrapped length, which would scroll a wide panel.
			SNew(SBox)
			.MaxDesiredWidth(GetMinViewWidth(Model.Get()))
			[
				Content
			]
		]
	];
}

float SCharacterTattooBuilderUVCanvasView::GetMinViewWidth(const UCharacterEditTattooBuilderTool* InModel)
{
	const UCharacterTattooBuilderConfig* Config = InModel ? InModel->GetConfig() : nullptr;
	return FMath::Max(0.f, Config ? Config->Viewport.CanvasMinViewWidth : FCharacterTattooBuilderViewportSettings().CanvasMinViewWidth);
}

void SCharacterTattooBuilderUVCanvasView::ExecuteCanvasCommand(const TSharedPtr<FUICommandInfo>& InCommand) const
{
	if (Canvas.IsValid() && Canvas->GetCommandList().IsValid() && InCommand.IsValid())
	{
		Canvas->GetCommandList()->ExecuteAction(InCommand.ToSharedRef());
	}
}

TSharedRef<SWidget> SCharacterTattooBuilderUVCanvasView::MakeSurfaceTabs() const
{
	const TSharedRef<SHorizontalBox> Tabs = SNew(SHorizontalBox);
	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	if (!Tool)
	{
		return Tabs;
	}

	for (const FCharacterTattooBuilderSurfaceConfig& Surface : Tool->GetSurfaces())
	{
		const FName Name = Surface.Name;
		const FText Label = Surface.DisplayName.IsEmpty() ? FText::FromName(Name) : Surface.DisplayName;
		Tabs->AddSlot().AutoWidth().Padding(0.f, 0.f, 2.f, 0.f)
		[
			SNew(SCheckBox)
			.Style(&FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>(TEXT("ToggleButtonCheckbox")))
			.Padding(FMargin(10.f, 3.f))
			.ToolTipText(FText::Format(LOCTEXT("SurfaceTabTip", "Edit the {0} UV layout"), Label))
			.IsEnabled_Lambda([this]()
				{
					return !ViewModel->IsDragging();
				})
			.IsChecked_Lambda([this, Name]()
				{
					const UCharacterEditTattooBuilderTool* Tool = Model.Get();
					return Tool && Tool->GetActiveSurface() == Name ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
			.OnCheckStateChanged_Lambda([this, Name](ECheckBoxState)
				{
					if (UCharacterEditTattooBuilderTool* Tool = Model.Get())
					{
						FText Error;
						if (!Tool->SetActiveSurface(Name, Error))
						{
							ViewModel->ReportError(Error);
						}
						ViewModel->SyncFromModel();
					}
				})
			[
				SNew(STextBlock).Text(Label)
			]
		];
	}
	return Tabs;
}

void SCharacterTattooBuilderUVCanvasView::ZoomBy(float InSteps) const
{
	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	if (!Tool || !Canvas.IsValid())
	{
		return;
	}
	// Toolbar zoom keeps the canvas centre fixed.
	const FVector2D LocalSize(Canvas->GetTickSpaceGeometry().GetLocalSize());
	Canvas->ZoomAt(LocalSize, LocalSize * 0.5, InSteps);
}

#undef LOCTEXT_NAMESPACE
