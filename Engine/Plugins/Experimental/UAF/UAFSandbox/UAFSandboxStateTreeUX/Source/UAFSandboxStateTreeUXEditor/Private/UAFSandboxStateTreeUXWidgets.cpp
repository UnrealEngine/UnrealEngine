// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAFSandboxStateTreeUXWidgets.h"

#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "IWorkspaceEditor.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Types/ISlateMetaData.h"
#include "UAFSandboxStateTreeUXModel.h"
#include "UAFSandboxStateTreeUXStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::UAF::StateTreeUX
{
namespace Private
{
	TSharedRef<SWidget> MakeMiniButton(FName Tag, FName IconName, const FLinearColor& IconColor, const FText& ToolTip, FOnClicked OnClicked, TAttribute<EVisibility> Visibility)
	{
		const TSharedRef<TWeakPtr<SButton>> ButtonHolder = MakeShared<TWeakPtr<SButton>>();
		TSharedRef<SButton> Button = SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ContentPadding(0.0f)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.ToolTipText(ToolTip)
			.OnClicked(OnClicked)
			[
				SNew(SImage)
				.Image(FStyle::Icon(IconName))
				.DesiredSizeOverride(FVector2D(13.0f, 13.0f))
				.ColorAndOpacity_Lambda([ButtonHolder, IconColor]()
				{
					const TSharedPtr<SButton> PinnedButton = ButtonHolder->Pin();
					return FSlateColor(PinnedButton.IsValid() && PinnedButton->IsHovered() ? FLinearColor::White : IconColor);
				})
			];
		*ButtonHolder = Button;
		return SNew(SBox)
			.AddMetaData<FTagMetaData>(FTagMetaData(Tag))
			.WidthOverride(18.0f)
			.HeightOverride(18.0f)
			.Visibility(Visibility)
			[
				Button
			];
	}
}

TSharedRef<SWidget> MakeIcon(FName Name, float Size, const FSlateColor& Tint)
{
	return SNew(SImage)
		.Image(FStyle::Icon(Name))
		.DesiredSizeOverride(FVector2D(Size, Size))
		.ColorAndOpacity(Tint);
}

void ShowMenuAtCursor(const TSharedRef<SWidget>& Parent, const TSharedRef<SWidget>& Menu)
{
	FSlateApplication::Get().PushMenu(Parent, FWidgetPath(), Menu, FSlateApplication::Get().GetCursorPos(), FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
}

void ShowMenuForKey(const TSharedRef<SWidget>& Parent, const TSharedRef<SWidget>& Menu)
{
	const TSharedPtr<SWindow> Window = FSlateApplication::Get().FindWidgetWindow(Parent);
	if (!Window.IsValid())
	{
		ShowMenuAtCursor(Parent, Menu);
		return;
	}
	// The menu's own width is not known before it opens; the design's pickers are about 240 wide
	const FVector2D WindowPosition = FVector2D(Window->GetPositionInScreen());
	const FVector2D WindowSize = FVector2D(Window->GetSizeInScreen());
	const FVector2D Position(WindowPosition.X + WindowSize.X * 0.5 - 120.0, WindowPosition.Y + 140.0);
	FSlateApplication::Get().PushMenu(Parent, FWidgetPath(), Menu, FVector2f(Position), FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
}

TSharedRef<SWidget> MakeAssetGestures(UObject* Asset, const TWeakPtr<UE::Workspace::IWorkspaceEditor>& WorkspaceEditor, const TSharedRef<SWidget>& Content, TFunction<void()> OnPress, float HoverRadius)
{
	const TWeakObjectPtr<UObject> WeakAsset = Asset;
	const TSharedRef<TWeakPtr<SWidget>> Holder = MakeShared<TWeakPtr<SWidget>>();
	TSharedRef<SBorder> Gestures = SNew(SBorder)
		.BorderImage(FStyle::RoundedBrush(HoverRadius))
		.BorderBackgroundColor_Lambda([Holder]()
		{
			const TSharedPtr<SWidget> Pinned = Holder->Pin();
			return FSlateColor(Pinned.IsValid() && Pinned->IsHovered() ? FLinearColor(1.0f, 1.0f, 1.0f, 0.10f) : FLinearColor::Transparent);
		})
		.Padding(0.0f)
		.Cursor(EMouseCursor::Hand)
		.OnMouseButtonDown_Lambda([OnPress](const FGeometry&, const FPointerEvent& MouseEvent)
		{
			if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
			{
				return FReply::Unhandled();
			}
			// Never sent to the workspace Details panel: its StateTree binding extension crashes on objects outside a State Tree
			if (OnPress)
			{
				OnPress();
			}
			return FReply::Handled();
		})
		.OnMouseDoubleClick_Lambda([WeakAsset](const FGeometry&, const FPointerEvent&)
		{
			if (UObject* AssetToOpen = GetOpenableAsset(WeakAsset.Get()))
			{
				GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(AssetToOpen);
			}
			else
			{
				ShowToast(NSLOCTEXT("UAFSandboxStateTreeUXWidgets", "AssetMissing", "That asset is not in the asset library."));
			}
			return FReply::Handled();
		})
		[
			Content
		];
	*Holder = Gestures;
	return Gestures;
}

void ShowToast(const FText& Message)
{
	FNotificationInfo Info(Message);
	Info.ExpireDuration = 2.2f;
	FSlateNotificationManager::Get().AddNotification(Info);
}

TSharedRef<SWidget> MakeAddButton(const FText& ToolTip, FOnClicked OnClicked)
{
	return Private::MakeMiniButton("UX.Add", "plusC", FStyle::Color("AddIcon"), ToolTip, OnClicked, EVisibility::Visible);
}

TSharedRef<SWidget> MakeIconButton(FName Tag, FName IconName, const FText& ToolTip, FOnClicked OnClicked)
{
	return Private::MakeMiniButton(Tag, IconName, FStyle::Color("Chevron"), ToolTip, OnClicked, EVisibility::Visible);
}

TSharedRef<SWidget> MakeRemoveButton(const FText& ToolTip, FOnClicked OnClicked, TAttribute<EVisibility> Visibility)
{
	return Private::MakeMiniButton("UX.Remove", "x", FStyle::Color("TextDim"), ToolTip, OnClicked, Visibility);
}

TAttribute<EVisibility> MakeVisibleWhileHovered(const TSharedRef<TWeakPtr<SWidget>>& WidgetHolder)
{
	return TAttribute<EVisibility>::CreateLambda([WidgetHolder]()
	{
		const TSharedPtr<SWidget> Widget = WidgetHolder->Pin();
		return Widget.IsValid() && Widget->IsHovered() ? EVisibility::Visible : EVisibility::Hidden;
	});
}

TSharedRef<SWidget> MakeEmptyLine(const FText& Text)
{
	return SNew(SBox)
		.Padding(FMargin(12.0f, 4.0f))
		[
			SNew(STextBlock)
			.Text(Text)
			.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8))
			.ColorAndOpacity(FStyle::Color("TextFaint"))
			.AutoWrapText(true)
		];
}

TSharedRef<SWidget> MakeListRow(int32 Ordinal, const TSharedRef<SWidget>& Mark, const FText& Text, const FText& ToolTip, FOnClicked OnRemove, const FText& RemoveToolTip, const TSharedPtr<SWidget>& ValueEditor)
{
	const TSharedRef<TWeakPtr<SWidget>> RowHolder = MakeShared<TWeakPtr<SWidget>>();
	TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
	TSharedRef<SWidget> RowWidget = SNew(SBox)
		.AddMetaData<FTagMetaData>(FTagMetaData("UX.Row"))
		.MinDesiredHeight(24.0f)
		.ToolTipText(ToolTip)
		.Cursor(EMouseCursor::GrabHand)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBox)
				.HeightOverride(1.0f)
				.Visibility(Ordinal > 1 ? EVisibility::HitTestInvisible : EVisibility::Collapsed)
				[
					SNew(SBorder).BorderImage(FStyle::SolidBrush()).BorderBackgroundColor(FStyle::Color("RowSeparator"))
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(FMargin(6.0f, 2.0f))
			[
				Row
			]
		];
	*RowHolder = RowWidget;

	Row->AddSlot()
	.FillWidth(1.0f)
	[
		SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.WidthOverride(12.0f)
				.HAlign(HAlign_Right)
				[
					SNew(STextBlock)
					.Text(FText::AsNumber(Ordinal))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 7))
					.ColorAndOpacity_Lambda([RowHolder]()
					{
						const TSharedPtr<SWidget> PinnedRow = RowHolder->Pin();
						return FSlateColor(PinnedRow.IsValid() && PinnedRow->IsHovered() ? FStyle::Color("TextDim") : FStyle::Color("TextFaint"));
					})
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(6.0f, 0.0f, 8.0f, 0.0f)
			[
				Mark
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(Text)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
				.ColorAndOpacity(FStyle::Color("RowText"))
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			]
	];

	if (ValueEditor.IsValid())
	{
		Row->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(6.0f, 0.0f, 0.0f, 0.0f)
		[
			ValueEditor.ToSharedRef()
		];
	}

	if (OnRemove.IsBound())
	{
		Row->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			MakeRemoveButton(RemoveToolTip, OnRemove, MakeVisibleWhileHovered(RowHolder))
		];
	}
	return RowWidget;
}

TSharedRef<SWidget> MakeFunctionMark()
{
	return MakeIcon("fx", 12.0f, FStyle::Color("TextDim"));
}

TSharedRef<SWidget> MakeModifierMark()
{
	return MakeIcon("modifier", 12.0f, FStyle::Color("Group"));
}

FText NotInUAFTip(const FText& Why)
{
	return FText::Format(NSLOCTEXT("UAFSandboxStateTreeUXWidgets", "NotInUAFTip", "Not in UAF yet: {0}"), Why);
}

TSharedRef<SWidget> MakeNotInUAF(const TSharedRef<SWidget>& Widget, const FText& Why)
{
	return SNew(SBox)
		.IsEnabled(false)
		.ToolTipText(NotInUAFTip(Why))
		[
			Widget
		];
}

void SDashedBorder::Construct(const FArguments& InArgs)
{
	Color = InArgs._Color;
	Thickness = InArgs._Thickness;
	Dash = FMath::Max(1.0f, InArgs._Dash);
	Gap = FMath::Max(1.0f, InArgs._Gap);
	ChildSlot
	[
		InArgs._Content.Widget
	];
}

int32 SDashedBorder::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const int32 ContentLayer = SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
	const FLinearColor Tint = Color.Get().GetColor(InWidgetStyle) * InWidgetStyle.GetColorAndOpacityTint();
	const FVector2f Size = AllottedGeometry.GetLocalSize();
	auto DrawRun = [this, &AllottedGeometry, &OutDrawElements, ContentLayer, &Tint](FVector2f Start, float Length, bool bHorizontal)
	{
		for (float Offset = 0.0f; Offset < Length; Offset += Dash + Gap)
		{
			const float Piece = FMath::Min(Dash, Length - Offset);
			const FVector2f Position = Start + (bHorizontal ? FVector2f(Offset, 0.0f) : FVector2f(0.0f, Offset));
			const FVector2f PieceSize = bHorizontal ? FVector2f(Piece, Thickness) : FVector2f(Thickness, Piece);
			FSlateDrawElement::MakeBox(OutDrawElements, ContentLayer + 1, AllottedGeometry.ToPaintGeometry(PieceSize, FSlateLayoutTransform(Position)), FStyle::SolidBrush(), ESlateDrawEffect::None, Tint);
		}
	};
	DrawRun(FVector2f::ZeroVector, Size.X, true);
	DrawRun(FVector2f(0.0f, Size.Y - Thickness), Size.X, true);
	DrawRun(FVector2f::ZeroVector, Size.Y, false);
	DrawRun(FVector2f(Size.X - Thickness, 0.0f), Size.Y, false);
	return ContentLayer + 1;
}
}
