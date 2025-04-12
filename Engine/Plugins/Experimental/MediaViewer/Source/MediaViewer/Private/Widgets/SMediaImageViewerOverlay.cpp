// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SMediaImageViewerOverlay.h"

#include "EditorViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformApplicationMisc.h"
#include "ImageViewer/MediaImageViewer.h"
#include "IMediaViewerModule.h"
#include "Library/MediaViewerLibrary.h"
#include "Library/MediaViewerLibraryItem.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "MediaViewer.h"
#include "MediaViewerCommands.h"
#include "SAssetDropTarget.h"
#include "Widgets/Layout/SScissorRectBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SMediaImageViewerStatusBar.h"
#include "Widgets/SMediaViewer.h"

#define LOCTEXT_NAMESPACE "SMediaImageViewerOverlay"

namespace UE::MediaViewer::Private
{

SMediaImageViewerOverlay::SMediaImageViewerOverlay()
	: CommandList(MakeShared<FUICommandList>())
	, DragButtonName(NAME_None)
	, bDragging(false)
	, bExternalDragging(false)
	, bOverlayEnabled(true)
{	
}

void SMediaImageViewerOverlay::PrivateRegisterAttributes(FSlateAttributeDescriptor::FInitializer&)
{
}

void SMediaImageViewerOverlay::Construct(const FArguments& InArgs, EMediaImageViewerPosition InPosition, 
	const TSharedPtr<FMediaViewerDelegates>& InDelegates)
{
	Position = InPosition;
	GetImageViewerDelegate = InDelegates->GetImageViewer;

	TSharedPtr<FMediaImageViewer> ImageViewer = GetImageViewerDelegate.Execute(Position);

	if (!ImageViewer.IsValid())
	{
		return;
	}

	CachedItem = ImageViewer->CreateLibraryItem();

	BindCommands();
	InDelegates->GetCommandList.Execute()->Append(CommandList);

	Delegates = InDelegates;

	const bool bDisplayLeft = InPosition == EMediaImageViewerPosition::First
		&& InDelegates->GetABOrientation.Execute() == Orient_Horizontal;

	const float PaddingLeft = bDisplayLeft ? 30.f : 0.f;
	const float PaddingRight = !bDisplayLeft ? 30.f : 0.f;

	ChildSlot
	[
		SNew(SScissorRectBox)
		[
			SAssignNew(Container, SVerticalBox)

			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			[
				CreateOverlay(InArgs._bCreateSplitDropTarget)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Center)
			.Padding(PaddingLeft, 0.f, PaddingRight, 0.f)
			[
				CreateStatusBar(InDelegates)
			]
		]
	];
}

TSharedPtr<FMediaImageViewer> SMediaImageViewerOverlay::GetImageViewer() const
{
	return GetImageViewerDelegate.Execute(Position);
}

const TSharedRef<FUICommandList>& SMediaImageViewerOverlay::GetCommandList() const
{
	return CommandList;
}

FIntPoint SMediaImageViewerOverlay::GetImageViewerPixelCoordinates() const
{
	const FVector2f CursorLocation = GetImageViewerPixelCoordinates_Exact();

	return FIntPoint(
		FMath::RoundToInt(CursorLocation.X),
		FMath::RoundToInt(CursorLocation.Y)
	);
}

FVector2f SMediaImageViewerOverlay::GetImageViewerPixelCoordinates_Exact() const
{
	TSharedPtr<FMediaImageViewer> ImageViewer = GetImageViewerDelegate.Execute(Position);

	if (!ImageViewer.IsValid())
	{
		return FVector2f(-1, -1);
	}

	const FIntPoint ViewerPosition = Delegates->GetViewerPosition.Execute();
	const FIntPoint ViewerSize = Delegates->GetViewerSize.Execute();
	const FIntPoint CursorLocation = Delegates->GetCursorLocation.Execute() - ViewerPosition;
	const FVector2D TopLeft = ImageViewer->GetPaintOffset(ViewerSize, Delegates->GetViewerPosition.Execute());

	FVector2f CursorLocationF = FVector2f(CursorLocation.X, CursorLocation.Y);
	CursorLocationF.X -= TopLeft.X;
	CursorLocationF.Y -= TopLeft.Y;
	CursorLocationF.X += ViewerPosition.X;
	CursorLocationF.Y += ViewerPosition.Y;
	CursorLocationF /= ImageViewer->GetPaintSettings().Scale;

	return CursorLocationF;
}

bool SMediaImageViewerOverlay::IsCursorOverImageViewer() const
{
	TSharedPtr<FMediaImageViewer> ImageViewer = GetImageViewerDelegate.Execute(Position);

	if (!ImageViewer.IsValid())
	{
		return false;
	}

	const FIntPoint PixelCoordinates = GetImageViewerPixelCoordinates();

	if (PixelCoordinates.X < 0 || PixelCoordinates.Y < 0)
	{
		return false;
	}

	const FIntPoint& ImageSize = ImageViewer->GetInfo().Size;

	if (PixelCoordinates.X >= ImageSize.X || PixelCoordinates.Y >= ImageSize.Y)
	{
		return false;
	}

	return true;
}

FCursorReply SMediaImageViewerOverlay::OnCursorQuery(const FGeometry& InMyGeometry, const FPointerEvent& InCursorEvent) const
{
	if (bDragging || bExternalDragging)
	{
		return FCursorReply::Cursor(EMouseCursor::GrabHandClosed);
	}

	if (IsCursorOverImageViewer())
	{
		return FCursorReply::Cursor(EMouseCursor::Crosshairs);
	}

	return SCompoundWidget::OnCursorQuery(InMyGeometry, InCursorEvent);
}

FReply SMediaImageViewerOverlay::OnKeyDown(const FGeometry& InMyGeometry, const FKeyEvent& InKeyEvent)
{
	if (CommandList->ProcessCommandBindings(InKeyEvent))
	{
		return FReply::Handled();
	}

	return SCompoundWidget::OnKeyDown(InMyGeometry, InKeyEvent);
}

FReply SMediaImageViewerOverlay::OnMouseButtonDown(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	if (!bDragging && !bExternalDragging)
	{
		const FIntPoint CursorLocation = Delegates->GetCursorLocation.Execute();

		if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
		{
			DragStartCursor = CursorLocation;
			DragStartOffset = GetOffset();
			DragButtonName = InMouseEvent.GetEffectingButton().GetFName();
			bDragging = true;
			return FReply::Handled();
		}

		if (TSharedPtr<FMediaImageViewer> ImageViewer = GetImageViewerDelegate.Execute(Position))
		{
			const FInputEventState EventState(nullptr, InMouseEvent.GetEffectingButton(), IE_Pressed);

			if (ImageViewer->OnTrackingStarted(EventState, CursorLocation))
			{
				DragButtonName = InMouseEvent.GetEffectingButton().GetFName();
				bExternalDragging = true;
				return FReply::Handled();
			}
		}
	}

	return SCompoundWidget::OnMouseButtonDown(InMyGeometry, InMouseEvent);
}

FReply SMediaImageViewerOverlay::OnMouseButtonUp(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	if (!bDragging && !bExternalDragging)
	{
		if (InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
		{
			FSlateApplication::Get().PushMenu(
				SharedThis(this),
				FWidgetPath(),
				CreateMenu(),
				FSlateApplication::Get().GetCursorPos(),
				FPopupTransitionEffect::ContextMenu
			);

			return FReply::Handled();
		}
	}
	else
	{
		OnDragButtonUp(InMouseEvent.GetEffectingButton().GetFName());
	}

	return SCompoundWidget::OnMouseButtonUp(InMyGeometry, InMouseEvent);
}

FReply SMediaImageViewerOverlay::OnMouseWheel(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	static const float NormalMultiplier = FMath::Pow(2.0, 0.125);
	static const float FastMultiplier = FMath::Pow(2.0, 0.5);
	static const float SlowMultiplier = FMath::Pow(2.0, 0.03125);

	const FModifierKeysState ModifierKeys = FSlateApplication::Get().GetModifierKeys();
	
	const float ModifierMultiplier = 
		ModifierKeys.IsLeftShiftDown() 
		? FastMultiplier
		: ((ModifierKeys.IsLeftControlDown() || ModifierKeys.IsLeftCommandDown())
			? SlowMultiplier
			: NormalMultiplier);
	
	const float ScaleMultiplier = InMouseEvent.GetWheelDelta() > 0
		? ModifierMultiplier
		: (1.f / ModifierMultiplier);

	if (Delegates->AreTransformsLocked.Execute())
	{
		Delegates->MultiplyScaleAroundCursorToAll.Execute(ScaleMultiplier);
	}
	else
	{
		MultiplyScaleAroundCursor(ScaleMultiplier);
	}

	return SCompoundWidget::OnMouseWheel(InMyGeometry, InMouseEvent);
}

bool SMediaImageViewerOverlay::SupportsKeyboardFocus() const
{
	return true;
}

void SMediaImageViewerOverlay::UpdateMouse(const TOptional<FIntPoint>& InMousePosition)
{
	if (!DragButtonName.IsNone())
	{
		if (!FSlateApplication::Get().GetPressedMouseButtons().Contains(DragButtonName))
		{
			OnDragButtonUp(DragButtonName);
		}
	}

	if (bDragging)
	{
		UpdateDragPosition();
	}

	if (InMousePosition.IsSet())
	{
		if (TSharedPtr<FMediaImageViewer> ImageViewer = GetImageViewerDelegate.Execute(Position))
		{
			ImageViewer->OnMouseMove(InMousePosition.GetValue());
		}
	}
}

void SMediaImageViewerOverlay::OnDragButtonUp(FName InKeyName)
{
	if (InKeyName != DragButtonName)
	{
		return;
	}

	if (bDragging)
	{
		UpdateDragPosition();
		DragButtonName = NAME_None;
		bDragging = false;
	}
	else if (bExternalDragging)
	{
		if (TSharedPtr<FMediaImageViewer> ImageViewer = GetImageViewerDelegate.Execute(Position))
		{
			ImageViewer->OnTrackingStopped(Delegates->GetCursorLocation.Execute());
		}

		DragButtonName = NAME_None;
		bExternalDragging = false;
	}
}

void SMediaImageViewerOverlay::UpdateDragPosition()
{
	const FIntPoint CursorLocation = Delegates->GetCursorLocation.Execute();

	FVector NewOffset = DragStartOffset;
	NewOffset.X += (CursorLocation.X - DragStartCursor.X) /*/ ImageViewer->GetPaintSettings().Scale*/;
	NewOffset.Y += (CursorLocation.Y - DragStartCursor.Y) /*/ ImageViewer->GetPaintSettings().Scale*/;

	Try_AddOffset(NewOffset - GetOffset());
}

bool SMediaImageViewerOverlay::OnAssetDraggedOver(TArrayView<FAssetData> InAssetData, FText& OutError) const
{
	IMediaViewerModule& Module = IMediaViewerModule::Get();

	for (const FAssetData& AssetData : InAssetData)
	{
		if (Module.HasFactoryFor(AssetData))
		{
			return true;
		}
	}

	OutError = LOCTEXT("NotSupported", "Asset is not supported.");

	return false;
}

void SMediaImageViewerOverlay::OnAssetsDropped(const FDragDropEvent& InDragDropEvent, TArrayView<FAssetData> InAssetData, 
	EMediaImageViewerPosition InPosition)
{
	IMediaViewerModule& Module = IMediaViewerModule::Get();

	TArray<int32> Indices;
	Indices.Reserve(static_cast<int32>(EMediaImageViewerPosition::COUNT));

	for (int32 Index = 0; Index < InAssetData.Num(); ++Index)
	{
		if (Module.HasFactoryFor(InAssetData[Index]))
		{
			Indices.Add(Index);

			if (Indices.Num() == static_cast<int32>(EMediaImageViewerPosition::COUNT))
			{
				break;
			}
		}
	}

	if (Indices.IsEmpty())
	{
		return;
	}

	if (Indices.Num() == 1)
	{
		Module.SetImage(InPosition, InAssetData[Indices[0]]);
	}
	else
	{
		Module.SetImage(EMediaImageViewerPosition::First, InAssetData[Indices[0]]);
		Module.SetImage(EMediaImageViewerPosition::Second, InAssetData[Indices[1]]);
	}
}

bool SMediaImageViewerOverlay::OnVerifyDrag(TSharedPtr<FDragDropOperation> InDragDropOp)
{
	return true;
}

FReply SMediaImageViewerOverlay::OnDrop(const FGeometry& InMyGeometry, const FDragDropEvent& InDragDropEvent)
{
	return SCompoundWidget::OnDrop(InMyGeometry, InDragDropEvent);
}

EVisibility SMediaImageViewerOverlay::GetDragDescriptionVisibility() const
{
	return FSlateApplication::Get().IsDragDropping()
		? EVisibility::HitTestInvisible
		: EVisibility::Collapsed;
}

void SMediaImageViewerOverlay::BindCommands()
{
	const FMediaViewerCommands& Commands = FMediaViewerCommands::Get();

	CommandList->MapAction(Commands.MoveLeft,     FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::Try_AddOffset, FVector(-10,   0,   0)));
	CommandList->MapAction(Commands.MoveRight,    FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::Try_AddOffset, FVector( 10,   0,   0)));
	CommandList->MapAction(Commands.MoveUp,       FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::Try_AddOffset, FVector(  0, -10,   0)));
	CommandList->MapAction(Commands.MoveDown,     FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::Try_AddOffset, FVector(  0,  10,   0)));
	CommandList->MapAction(Commands.MoveForward,  FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::Try_AddOffset, FVector(  0,   0, -10)));
	CommandList->MapAction(Commands.MoveBackward, FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::Try_AddOffset, FVector(  0,   0,  10)));

	CommandList->MapAction(Commands.RotateMinusPitch, FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::Try_AddRotation, FRotator(-10,   0,   0)));
	CommandList->MapAction(Commands.RotatePlusPitch,  FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::Try_AddRotation, FRotator( 10,   0,   0)));
	CommandList->MapAction(Commands.RotateMinusYaw,   FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::Try_AddRotation, FRotator(  0, -10,   0)));
	CommandList->MapAction(Commands.RotatePlusYaw,    FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::Try_AddRotation, FRotator(  0,  10,   0)));
	CommandList->MapAction(Commands.RotateMinusRoll,  FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::Try_AddRotation, FRotator(  0,   0, -10)));
	CommandList->MapAction(Commands.RotatePlusRoll,   FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::Try_AddRotation, FRotator(  0,   0,  10)));

	CommandList->MapAction(Commands.Scale12,  FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::Try_SetScale, 0.125f));
	CommandList->MapAction(Commands.Scale25,  FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::Try_SetScale, 0.25f));
	CommandList->MapAction(Commands.Scale50,  FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::Try_SetScale, 0.5f));
	CommandList->MapAction(Commands.Scale100, FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::Try_SetScale, 1.0f));
	CommandList->MapAction(Commands.Scale200, FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::Try_SetScale, 2.0f));
	CommandList->MapAction(Commands.Scale400, FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::Try_SetScale, 4.0f));
	CommandList->MapAction(Commands.Scale800, FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::Try_SetScale, 8.0f));

	CommandList->MapAction(Commands.ScaleToFit, FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::ScaleToFit));

	CommandList->MapAction(
		Commands.ResetTransform, 
		FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::Try_ResetTransform),
		FCanExecuteAction(),
		FGetActionCheckState(),
		FIsActionButtonVisible::CreateSP(this, &SMediaImageViewerOverlay::CanResetTransform)
	);

	CommandList->MapAction(
		Commands.CopyTransform, 
		FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::CopyTransform),
		FCanExecuteAction(),
		FGetActionCheckState(),
		FIsActionButtonVisible::CreateSP(this, &SMediaImageViewerOverlay::CanCopyTransform)
	);

	CommandList->MapAction(Commands.MipMinus, FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::AdjustMipLevel, static_cast<int8>(-1)));
	CommandList->MapAction(Commands.MipPlus,  FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::AdjustMipLevel, static_cast<int8>(1)));

	CommandList->MapAction(Commands.CopyColor, FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::CopyColor));

	CommandList->MapAction(
		Commands.AddToLibrary,
		FExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::AddToLibrary),
		FCanExecuteAction::CreateSP(this, &SMediaImageViewerOverlay::CanAddToLibrary)
	);
}

TSharedRef<SWidget> SMediaImageViewerOverlay::CreateOverlay(bool bInCreateSplitDropTarget)
{
	TSharedPtr<FMediaImageViewer> ImageViewer = GetImageViewerDelegate.Execute(Position);

	if (!ImageViewer.IsValid())
	{
		return SNullWidget::NullWidget;
	}

	TSharedPtr<SWidget> ImageViewerOverlay = ImageViewer.IsValid() ? ImageViewer->GetOverlayWidget(Position) : nullptr;

	if (!bInCreateSplitDropTarget)
	{
		return SNew(SAssetDropTarget)
			.OnAreAssetsAcceptableForDropWithReason(this, &SMediaImageViewerOverlay::OnAssetDraggedOver)
			.OnAssetsDropped(this, &SMediaImageViewerOverlay::OnAssetsDropped, Position)
			.bSupportsMultiDrop(true)
			[
				SNew(SOverlay)
				+ SOverlay::Slot()
				[
					ImageViewerOverlay.IsValid() ? ImageViewerOverlay.ToSharedRef() : SNullWidget::NullWidget
				]
				+ SOverlay::Slot()
				[
					SNew(SBox)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Visibility(this, &SMediaImageViewerOverlay::GetDragDescriptionVisibility)
						.Text(LOCTEXT("DropAsset", "Drop supported asset or library item here."))
					]
				]
			];
	}

	TSharedRef<SWidget> FirstDropTarget = SNew(SAssetDropTarget)
		.OnAreAssetsAcceptableForDropWithReason(this, &SMediaImageViewerOverlay::OnAssetDraggedOver)
		.OnAssetsDropped(this, &SMediaImageViewerOverlay::OnAssetsDropped, EMediaImageViewerPosition::First)
		.bSupportsMultiDrop(true)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Bottom)
			.FillHeight(1.f)
			.Padding(0.f, 0.f, 0.f, 5.f)
			[
				SNew(STextBlock)
				.Visibility(this, &SMediaImageViewerOverlay::GetDragDescriptionVisibility)
				.Text(LOCTEXT("ImageA", "Replace Image"))
			]
			+ SVerticalBox::Slot()
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Top)
			.FillHeight(1.f)
			.Padding(0.f, 5.f, 0.f, 0.f)
			[
				SNew(STextBlock)
				.Visibility(this, &SMediaImageViewerOverlay::GetDragDescriptionVisibility)
				.Text(LOCTEXT("DropAsset", "Drop supported asset or library item here."))
			]
		];

	TSharedRef<SWidget> SecondDropTarget = SNew(SAssetDropTarget)
		.OnAreAssetsAcceptableForDropWithReason(this, &SMediaImageViewerOverlay::OnAssetDraggedOver)
		.OnAssetsDropped(this, &SMediaImageViewerOverlay::OnAssetsDropped, EMediaImageViewerPosition::Second)
		.bSupportsMultiDrop(true)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Bottom)
			.FillHeight(1.f)
			.Padding(0.f, 0.f, 0.f, 5.f)
			[
				SNew(STextBlock)
				.Visibility(this, &SMediaImageViewerOverlay::GetDragDescriptionVisibility)
				.Text(LOCTEXT("ImageB", "Add Image"))
			]
			+ SVerticalBox::Slot()
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Top)
			.FillHeight(1.f)
			.Padding(0.f, 5.f, 0.f, 0.f)
			[
				SNew(STextBlock)
				.Visibility(this, &SMediaImageViewerOverlay::GetDragDescriptionVisibility)
				.Text(LOCTEXT("DropAsset", "Drop supported asset or library item here."))
			]
		];

	TSharedPtr<SWidget> SplitDropTarget;

	if (Delegates->GetABOrientation.Execute() == Orient_Horizontal)
	{
		SplitDropTarget = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.Padding(0.f, 0.f, 2.f, 0.f)
			[
				FirstDropTarget
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.Padding(2.f, 0.f, 0.f, 0.f)
			[
				SecondDropTarget
			];
	}
	else
	{
		SplitDropTarget = SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			.Padding(0.f, 0.f, 0.f, 2.f)
			[
				FirstDropTarget
			]

			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			.Padding(0.f, 2.f, 0.f, 0.f)
			[
				SecondDropTarget
			];
	}

	return SNew(SOverlay)		
		+ SOverlay::Slot()
		[
			SplitDropTarget.ToSharedRef()
		]
		+ SOverlay::Slot()
		[
			ImageViewerOverlay.IsValid() ? ImageViewerOverlay.ToSharedRef() : SNullWidget::NullWidget
		];		
}

TSharedRef<SWidget> SMediaImageViewerOverlay::CreateStatusBar(const TSharedPtr<FMediaViewerDelegates>& InDelegates)
{
	return SNew(SMediaImageViewerStatusBar, Position, InDelegates);
}

bool SMediaImageViewerOverlay::IsOverlayEnabled() const
{
	return bOverlayEnabled;
}

void SMediaImageViewerOverlay::ToggleOverlay()
{
	bOverlayEnabled = !bOverlayEnabled;

	FChildren* Children = Container->GetChildren();

	for (int32 Index = 0; Index < Children->Num(); ++Index)
	{
		if (bOverlayEnabled)
		{
			Children->GetChildAt(Index)->SetVisibility(EVisibility::Visible);
		}
		else
		{
			Children->GetChildAt(Index)->SetVisibility(EVisibility::Collapsed);
		}
	}
}

void SMediaImageViewerOverlay::MultiplyScaleAroundCursor(float InMultipler)
{
	const FVector2f CursorLocationBefore = GetImageViewerPixelCoordinates_Exact();

	SetScale(GetScale() * InMultipler);

	const FVector2f CursorLocationAfter = GetImageViewerPixelCoordinates_Exact();

	if (!(CursorLocationBefore - CursorLocationAfter).IsNearlyZero())
	{
		FVector Offset;
		Offset.X = CursorLocationAfter.X - CursorLocationBefore.X;
		Offset.Y = CursorLocationAfter.Y - CursorLocationBefore.Y;
		Offset.Z = 0;

		Offset *= GetScale();

		AddOffset(Offset);
	}
}

void SMediaImageViewerOverlay::ResetTransform()
{
	SetOffset(FVector::ZeroVector);
	SetRotation(FRotator::ZeroRotator);
	SetScale(1.f);
}

FVector SMediaImageViewerOverlay::GetOffset() const
{
	if (TSharedPtr<FMediaImageViewer> ImageViewer = GetImageViewerDelegate.Execute(Position))
	{
		return ImageViewer->GetPaintSettings().Offset;
	}

	return FVector::ZeroVector;
}

void SMediaImageViewerOverlay::Try_AddOffset(FVector InOffset)
{
	if (Delegates->AreTransformsLocked.Execute())
	{
		Delegates->AddOffsetToAll.Execute(InOffset);
	}
	else
	{
		AddOffset(InOffset);
	}
}

void SMediaImageViewerOverlay::AddOffset(const FVector& InOffset)
{
	SetOffset(GetOffset() + InOffset);
}

void SMediaImageViewerOverlay::SetOffset(const FVector& InOffset)
{
	if (TSharedPtr<FMediaImageViewer> ImageViewer = GetImageViewerDelegate.Execute(Position))
	{
		ImageViewer->GetPaintSettings().Offset = InOffset;
	}
}

FRotator SMediaImageViewerOverlay::GetRotation() const
{
	if (TSharedPtr<FMediaImageViewer> ImageViewer = GetImageViewerDelegate.Execute(Position))
	{
		return ImageViewer->GetPaintSettings().Rotation;
	}

	return FRotator::ZeroRotator;
}

void SMediaImageViewerOverlay::Try_AddRotation(FRotator InRotation)
{
	if (Delegates->AreTransformsLocked.Execute())
	{
		Delegates->AddRotationToAll.Execute(InRotation);
	}
	else
	{
		AddRotation(InRotation);
	}
}

void SMediaImageViewerOverlay::AddRotation(const FRotator& InRotation)
{
	SetRotation(GetRotation() + InRotation);
}

void SMediaImageViewerOverlay::SetRotation(const FRotator& InRotation)
{
	if (TSharedPtr<FMediaImageViewer> ImageViewer = GetImageViewerDelegate.Execute(Position))
	{
		ImageViewer->GetPaintSettings().Rotation = InRotation;
	}
}

float SMediaImageViewerOverlay::GetScale() const
{
	if (TSharedPtr<FMediaImageViewer> ImageViewer = GetImageViewerDelegate.Execute(Position))
	{
		return ImageViewer->GetPaintSettings().Scale;
	}
	
	return 1.f;
}

void SMediaImageViewerOverlay::Try_SetScale(float InScale)
{
	if (Delegates->AreTransformsLocked.Execute())
	{
		Delegates->MultiplyScaleToAll.Execute(InScale / GetScale());
	}
	else
	{
		SetScale(InScale);
	}
}

void SMediaImageViewerOverlay::SetScale(float InScale)
{
	if (TSharedPtr<FMediaImageViewer> ImageViewer = GetImageViewerDelegate.Execute(Position))
	{
		ImageViewer->GetPaintSettings().Scale = InScale;
	}
}

void SMediaImageViewerOverlay::MultiplyScale(float InMultiple)
{
	SetScale(GetScale() * InMultiple);
}

void SMediaImageViewerOverlay::ScaleToFit()
{
	TSharedPtr<FMediaImageViewer> ImageViewer = GetImageViewerDelegate.Execute(Position);

	if (!ImageViewer.IsValid())
	{
		return;
	}

	const FVector2D LocalSize = Delegates->GetViewerSize.Execute();
	const FIntPoint& ImageSize = ImageViewer->GetInfo().Size;

	const float ScaleX = LocalSize.X / static_cast<float>(ImageSize.X);
	const float ScaleY = LocalSize.Y / static_cast<float>(ImageSize.Y);

	if (ScaleX < ScaleY)
	{
		Try_SetScale(ScaleX);
	}
	else
	{
		Try_SetScale(ScaleY);
	}
}

bool SMediaImageViewerOverlay::CanResetTransform()
{
	return Delegates->GetActiveViews.Execute() == EMediaImageViewerActivePosition::Both;
}

void SMediaImageViewerOverlay::Try_ResetTransform()
{
	if (Delegates->AreTransformsLocked.Execute())
	{
		Delegates->ResetTransformToAll.Execute();
	}
	else
	{
		ResetTransform();
	}
}

void SMediaImageViewerOverlay::Try_SetTransform(FVector InOffset, FRotator InRotation, float InScale)
{
	if (Delegates->AreTransformsLocked.Execute())
	{
		Delegates->SetTransformToAll.Execute(InOffset, InRotation, InScale);
	}
	else
	{
		SetOffset(InOffset);
		SetRotation(InRotation);
		SetScale(InScale);
	}
}

bool SMediaImageViewerOverlay::CanCopyTransform()
{
	return Delegates->GetActiveViews.Execute() == EMediaImageViewerActivePosition::Both;
}

void SMediaImageViewerOverlay::CopyTransform()
{
	Delegates->SetTransformToAll.Execute(GetOffset(), GetRotation(), GetScale());
}

uint8 SMediaImageViewerOverlay::GetMipLevel() const
{
	if (TSharedPtr<FMediaImageViewer> ImageViewer = GetImageViewerDelegate.Execute(Position))
	{
		return ImageViewer->GetPaintSettings().MipLevel;
	}

	return 0;
}

void SMediaImageViewerOverlay::AdjustMipLevel(int8 InAdjustment)
{
	const uint8 CurrentMipLevel = GetMipLevel();

	if (-InAdjustment > CurrentMipLevel)
	{
		SetMipLevel(0);
	}
	else
	{
		SetMipLevel(CurrentMipLevel + InAdjustment);
	}
}

void SMediaImageViewerOverlay::SetMipLevel(uint8 InMipLevel)
{
	if (TSharedPtr<FMediaImageViewer> ImageViewer = GetImageViewerDelegate.Execute(Position))
	{
		if (InMipLevel < ImageViewer->GetInfo().MipCount)
		{
			ImageViewer->GetPaintSettings().MipLevel = InMipLevel;
		}
	}
}

void SMediaImageViewerOverlay::CopyColor()
{
	TSharedPtr<FMediaImageViewer> ImageViewer = GetImageViewerDelegate.Execute(Position);

	if (!ImageViewer.IsValid() || !ImageViewer->IsValid())
	{
		return;
	}

	const FIntPoint PixelCoordinates = Delegates->GetPixelCoordinates.Execute(Position);

	if (PixelCoordinates.X < 0 || PixelCoordinates.Y < 0)
	{
		return;
	}

	const FIntPoint& ImageSize = ImageViewer->GetInfo().Size;

	if (PixelCoordinates.X >= ImageSize.X || PixelCoordinates.Y >= ImageSize.Y)
	{
		return;
	}

	const TOptional<TVariant<FColor, FLinearColor>> PixelColor = ImageViewer->GetPixelColor(PixelCoordinates, ImageViewer->GetPaintSettings().MipLevel);

	if (!PixelColor.IsSet())
	{
		return;
	}

	const TVariant<FColor, FLinearColor>& PixelColorValue = PixelColor.GetValue();

	if (const FColor* Color = PixelColorValue.TryGet<FColor>())
	{
		FPlatformApplicationMisc::ClipboardCopy(*Color->ToString());
	}

	if (const FLinearColor* ColorLinear = PixelColorValue.TryGet<FLinearColor>())
	{
		FPlatformApplicationMisc::ClipboardCopy(*ColorLinear->ToString());
	}
}

bool SMediaImageViewerOverlay::CanAddToLibrary() const
{
	TSharedRef<FMediaViewerLibrary> Library = Delegates->GetLibrary.Execute();

	return !Library->FindItemByValue(CachedItem->GetItemType(), CachedItem->GetStringValue()).IsValid();
}

void SMediaImageViewerOverlay::AddToLibrary()
{
	TSharedRef<FMediaViewerLibrary> Library = Delegates->GetLibrary.Execute();

	Library->AddItemToGroup(CachedItem.ToSharedRef());
}

TSharedRef<SWidget> SMediaImageViewerOverlay::CreateMenu()
{
	FMenuBuilder MenuBuilder(true, CommandList, nullptr, false, &FAppStyle::Get(), false);

	MenuBuilder.BeginSection(TEXT("Image"));
	{
		MenuBuilder.AddMenuEntry(FMediaViewerCommands::Get().ResetTransform);
		MenuBuilder.AddMenuEntry(FMediaViewerCommands::Get().CopyTransform);
		MenuBuilder.AddMenuEntry(FMediaViewerCommands::Get().AddToLibrary);
	}
	MenuBuilder.EndSection();

	MenuBuilder.AddMenuSeparator();

	MenuBuilder.BeginSection(TEXT("Media Viewer"));
	{
		MenuBuilder.AddMenuEntry(FMediaViewerCommands::Get().ToggleOverlay);
		MenuBuilder.AddMenuEntry(FMediaViewerCommands::Get().ToggleLockedTransform);
		MenuBuilder.AddMenuEntry(FMediaViewerCommands::Get().ResetAllTransforms);
		MenuBuilder.AddMenuEntry(FMediaViewerCommands::Get().SwapAB);
	}

	return MenuBuilder.MakeWidget();
}

} // UE::MediaViewer::Private

#undef LOCTEXT_NAMESPACE
