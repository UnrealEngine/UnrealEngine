// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCharacterEditorSkinTonePicker.h"

#include "Editor.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "Math/Color.h"
#include "MetaHumanCharacterEditorStyle.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "Rendering/Texture2DResource.h"
#include "Styling/SlateBrush.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SMetaHumanCharacterEditorSkinTonePicker"

void SMetaHumanCharacterEditorSkinToneSwatch::Construct(const FArguments& InArgs)
{
	U = InArgs._U;
	V = InArgs._V;
	OnSkinUVChangedDelegate = InArgs._OnSkinUVChanged;

	// TODO: This is an arbitrary number but would be good to confirm that is a good size for this texture
	const int32 TextureSize = 256;
	SkinTonePickerTexture = TStrongObjectPtr<UTexture2D>{ UTexture2D::CreateTransient(TextureSize, TextureSize) };

	const FVector2f SkinToneTextureSize(SkinTonePickerTexture->GetSizeX(), SkinTonePickerTexture->GetSizeY());

	SkinTonePickerBrush.SetResourceObject(SkinTonePickerTexture.Get());
	SkinTonePickerBrush.SetImageSize(SkinToneTextureSize / 2.0f);

	// Generates the texture with the skin tones the user can use to pick up
	FTexture2DMipMap& Mip0 = SkinTonePickerTexture->GetPlatformData()->Mips[0];
	if (FColor* TextureData = (FColor*)Mip0.BulkData.Lock(LOCK_READ_WRITE))
	{
		int32 TexIndex = 0;
		for (int32 Y = 0; Y < SkinTonePickerTexture->GetSizeY(); ++Y)
		{
			for (int32 X = 0; X < SkinTonePickerTexture->GetSizeX(); ++X)
			{
				const bool bSRGB = false;
				const FVector2f UV = FVector2f(X, Y) / SkinToneTextureSize;
				TextureData[TexIndex++] = GetSkinTone(UV.X, UV.Y).ToFColor(bSRGB);
			}
		}
	}

	CrosshairBrush = FMetaHumanCharacterEditorStyle::Get().GetBrush(TEXT("Skin.SkinTone.Crosshair"));
	check(CrosshairBrush);

	Mip0.BulkData.Unlock();
	SkinTonePickerTexture->UpdateResource();

	ChildSlot
		[
			SNew(SImage)
			.Image(&SkinTonePickerBrush)
		];
}

FReply SMetaHumanCharacterEditorSkinToneSwatch::OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	bIsSelecting = true;

	return FReply::Handled().PreventThrottling();
}

FReply SMetaHumanCharacterEditorSkinToneSwatch::OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	bIsSelecting = false;

	const FVector2f MousePos = InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition());
	const FVector2f NewUV = MousePos / InGeometry.GetLocalSize();

	OnSkinUVChangedDelegate.ExecuteIfBound(NewUV, bIsSelecting);

	return FReply::Handled();
}

void SMetaHumanCharacterEditorSkinToneSwatch::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	SCompoundWidget::OnMouseLeave(MouseEvent);

	// This can happen if the character has high resolution textures, which will bring a modal message dialog asking
	// the user if they want to proceed. In this case OnMouseButtonUp will never be called but OnMouseLeave will,
	// so set bIsSelecting to false
	bIsSelecting = false;
}

FReply SMetaHumanCharacterEditorSkinToneSwatch::OnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (bIsSelecting)
	{
		const FVector2f MousePos = InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition());
		const FVector2f NewUV = MousePos / InGeometry.GetLocalSize();
		OnSkinUVChangedDelegate.ExecuteIfBound(NewUV, bIsSelecting);
	}

	return FReply::Handled().PreventThrottling();
}

int32 SMetaHumanCharacterEditorSkinToneSwatch::OnPaint(const FPaintArgs& InArgs, const FGeometry& InAllottedGeometry, const FSlateRect& InWidgetClippingRect, FSlateWindowElementList& OutDrawElements, int32 InLayerId, const FWidgetStyle& InWidgetStyle, bool bInParentEnabled) const
{
	int32 LayerId = SCompoundWidget::OnPaint(InArgs,
		InAllottedGeometry,
		InWidgetClippingRect,
		OutDrawElements,
		InLayerId,
		InWidgetStyle,
		bInParentEnabled);

	LayerId++;

	const FVector2f UV{ U.Get(), V.Get() };
	const FVector2f LocalSize = InAllottedGeometry.GetLocalSize();
	const FVector2f UVPixelPos
	{
		FMath::Lerp(0.0f, LocalSize.X, UV.X),
		FMath::Lerp(0.0f, LocalSize.Y, UV.Y)
	};
	const FVector2f CrosshairBrushSize = CrosshairBrush->GetImageSize();
	const FVector2f CrosshairPos = UVPixelPos - (CrosshairBrushSize / 2.0);
	const FGeometry CrosshairGeometry = InAllottedGeometry.MakeChild(CrosshairBrushSize, FSlateLayoutTransform{ CrosshairPos });

	FSlateDrawElement::MakeBox(OutDrawElements, LayerId, CrosshairGeometry.ToPaintGeometry(), CrosshairBrush);

	return LayerId;
}

FLinearColor SMetaHumanCharacterEditorSkinToneSwatch::GetSkinTone(float InU, float InV)
{
	TNotNull<UMetaHumanCharacterEditorSubsystem*> MetaHumanCharacterSubsystem = UMetaHumanCharacterEditorSubsystem::Get();
	return MetaHumanCharacterSubsystem->IsTextureSynthesisEnabled() ? 
		MetaHumanCharacterSubsystem->GetSkinTone(FVector2f{ InU, InV }) :
		FLinearColor::Gray;
}

void SMetaHumanCharacterEditorSkinSettingSlider::Construct(const FArguments& InArgs)
{
	OnSettingChangedDelegate = InArgs._OnSkinSettingChanged;
	SettingValueAttr = InArgs._Value;

	ChildSlot
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.Padding(0.0f, 5.0f)
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(InArgs._Label)
			]
			+ SVerticalBox::Slot()
			.Padding(0.0f, 5.0f)
			.AutoHeight()
			[
				SNew(SSlider)
				.Value(SettingValueAttr)
				.OnValueChanged_Lambda([this](float InValue)
					{
						OnSettingChangedDelegate.ExecuteIfBound(InValue, bIsDraggingSlider);
					})
				.OnMouseCaptureBegin_Lambda([this]
					{
						bIsDraggingSlider = true;
					})
				.OnMouseCaptureEnd_Lambda([this]
					{
						bIsDraggingSlider = false;

						// Call here so the property is emits the ValueSet change
						OnSettingChangedDelegate.ExecuteIfBound(SettingValueAttr.Get(), bIsDraggingSlider);
					})
			]
		];
}

void SMetaHumanCharacterEditorSkinTonePicker::Construct(const FArguments& InArgs)
{
	U = InArgs._U;
	V = InArgs._V;
	OnSkinUVChangedDelegate = InArgs._OnSkinUVChanged;

	ChildSlot
		[
			SNew(SColorBlock)
			.Color_Lambda([this] 
				{ 
					return SMetaHumanCharacterEditorSkinToneSwatch::GetSkinTone(GetUValue(), GetUValue());
				})
			.UseSRGB(false) // SkinTone is already in sRGB space
			.AlphaDisplayMode(EColorBlockAlphaDisplayMode::Ignore)
			.OnMouseButtonDown(this, &SMetaHumanCharacterEditorSkinTonePicker::OnSkinColorBlockClicked)
		];
}

SMetaHumanCharacterEditorSkinTonePicker::~SMetaHumanCharacterEditorSkinTonePicker()
{
	if (Window.IsValid())
	{
		Window->RequestDestroyWindow();
	}
}

float SMetaHumanCharacterEditorSkinTonePicker::GetUValue() const
{
	return U.IsSet() ? U.Get().GetValue() : 0.f;
}

float SMetaHumanCharacterEditorSkinTonePicker::GetVValue() const
{
	return V.IsSet() ? V.Get().GetValue() : 0.f;
}

FReply SMetaHumanCharacterEditorSkinTonePicker::OnSkinColorBlockClicked(const FGeometry& InGeometry, const FPointerEvent& InPointerEvent)
{
	if (Window.IsValid())
	{
		Window->RequestDestroyWindow();
	}

	// Determine the position of the window so that it will spawn near the mouse, but not go off the screen.
	const FVector2D CursorPos = FSlateApplication::Get().GetCursorPos();
	const FSlateRect Anchor(CursorPos.X, CursorPos.Y, CursorPos.X, CursorPos.Y);

	const FVector2D DefaultWindowSize{ 450.0, 250.0 };
	const bool bAutoAdjustForDPIScale = true;
	const FVector2D ProposedPlacement = FVector2D::ZeroVector;
	const FVector2D AdjustedSummonLocation = FSlateApplication::Get().CalculatePopupWindowPosition(Anchor,
		DefaultWindowSize,
		bAutoAdjustForDPIScale,
		ProposedPlacement,
		Orient_Horizontal);

	SAssignNew(Window, SWindow)
		.AutoCenter(EAutoCenter::None)
		.ScreenPosition(AdjustedSummonLocation)
		.SupportsMaximize(false)
		.SupportsMinimize(false)
		.SizingRule(ESizingRule::FixedSize)
		.ClientSize(DefaultWindowSize)
		.Title(LOCTEXT("SkinToneWindowHeader", "Skin Tone Picker"))
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::Get().GetBrush("Brushes.Panel"))
			.Padding(FMargin{ 16.0, 16.0 })
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SMetaHumanCharacterEditorSkinToneSwatch)
					.U(this, &SMetaHumanCharacterEditorSkinTonePicker::GetUValue)
					.V(this, &SMetaHumanCharacterEditorSkinTonePicker::GetVValue)
					.OnSkinUVChanged(OnSkinUVChangedDelegate)
				]
				+ SVerticalBox::Slot()
				.Padding(1.0f, 5.0f)
				[
					SNew(SMetaHumanCharacterEditorSkinSettingSlider)
					.Label(LOCTEXT("SkinULabel", "U"))
					.Value(this, &SMetaHumanCharacterEditorSkinTonePicker::GetUValue)
					.OnSkinSettingChanged_Lambda([this](float NewU, bool bIsDragging)
						{
							OnSkinUVChangedDelegate.ExecuteIfBound(FVector2f{ NewU, GetVValue() }, bIsDragging);
						})
				]
				+ SVerticalBox::Slot()
				.Padding(1.0f, 5.0f)
				[
					SNew(SMetaHumanCharacterEditorSkinSettingSlider)
					.Label(LOCTEXT("SkinVLabel", "V"))
					.Value(this, &SMetaHumanCharacterEditorSkinTonePicker::GetVValue)
					.OnSkinSettingChanged_Lambda([this](float NewV, bool bIsDragging)
						{
							OnSkinUVChangedDelegate.ExecuteIfBound(FVector2f{ GetUValue(), NewV}, bIsDragging);
						})
				]
			]
		];

	// Find the window of the parent widget
	FWidgetPath WidgetPath;
	FSlateApplication::Get().GeneratePathToWidgetChecked(SharedThis(this), WidgetPath);
	Window = FSlateApplication::Get().AddWindowAsNativeChild(Window.ToSharedRef(), WidgetPath.GetWindow());

	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
