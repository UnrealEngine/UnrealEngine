// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SInterchangeAssetCollisionDialog.h"

#include "AssetRegistry/AssetData.h"
#include "EditorFramework/AssetImportData.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateIconFinder.h"
#include "Styling/StyleColors.h"
#include "UObject/Package.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SInterchangeAssetCollisionDialog"

namespace UE::Interchange::Private::AssetCollisionDialog
{
	/** Returns the first source file that the import data of Asset records, or an empty string if it records none. */
	FString GetSourceFilename(const UObject* Asset)
	{
#if WITH_EDITORONLY_DATA
		if (!Asset)
		{
			return FString();
		}

		const FAssetData AssetData(Asset);
		FString SourceFileTagValue;
		if (!AssetData.GetTagValue(UObject::SourceFileTagName(), SourceFileTagValue))
		{
			return FString();
		}

		const TOptional<FAssetImportInfo> ImportInfo = FAssetImportInfo::FromJson(SourceFileTagValue);
		if (!ImportInfo.IsSet() || ImportInfo->SourceFiles.IsEmpty())
		{
			return FString();
		}

		return UAssetImportData::ResolveImportFilename(ImportInfo->SourceFiles[0].RelativeFilename, Asset->GetPackage());
#else
		return FString();
#endif // WITH_EDITORONLY_DATA
	}

	/** Makes the box that shows the path, the class and the source file of an asset, with the thumbnail of its class. */
	TSharedRef<SWidget> MakeAssetBox(const FText& Title, const FString& PackageName, const UClass* Class, const FString& SourceFilename, bool bHighlightClass)
	{
		const FText ClassText = Class ? FText::FromString(Class->GetName()) : FText::GetEmpty();
		const FText SourceFileText = SourceFilename.IsEmpty() ? LOCTEXT("UnknownSourceFile", "Unknown") : FText::FromString(SourceFilename);

		return SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("Brushes.Recessed"))
			.Padding(12.0f)
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 0.0f, 0.0f, 8.0f)
				[
					SNew(STextBlock)
					.Text(Title)
					.Font(FAppStyle::GetFontStyle("NormalFontBold"))
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0.0f, 0.0f, 12.0f, 0.0f)
					[
						SNew(SBox)
						.WidthOverride(48.0f)
						.HeightOverride(48.0f)
						[
							SNew(SImage)
							.Image(FSlateIconFinder::FindCustomIconBrushForClass(Class, TEXT("ClassThumbnail")))
						]
					]

					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					[
						SNew(SGridPanel)
						.FillColumn(1, 1.0f)

						+ SGridPanel::Slot(0, 0)
						.Padding(0.0f, 0.0f, 12.0f, 4.0f)
						[
							SNew(STextBlock)
							.Text(LOCTEXT("PathLabel", "Path:"))
						]

						+ SGridPanel::Slot(1, 0)
						.Padding(0.0f, 0.0f, 0.0f, 4.0f)
						[
							SNew(STextBlock)
							.Text(FText::FromString(PackageName))
							.WrapTextAt(560.0f)
						]

						+ SGridPanel::Slot(0, 1)
						.Padding(0.0f, 0.0f, 12.0f, 4.0f)
						[
							SNew(STextBlock)
							.Text(LOCTEXT("ClassLabel", "Class:"))
						]

						+ SGridPanel::Slot(1, 1)
						.Padding(0.0f, 0.0f, 0.0f, 4.0f)
						[
							SNew(STextBlock)
							.Text(ClassText)
							.ColorAndOpacity(bHighlightClass ? FStyleColors::Warning : FSlateColor::UseForeground())
						]

						+ SGridPanel::Slot(0, 2)
						.Padding(0.0f, 0.0f, 12.0f, 0.0f)
						[
							SNew(STextBlock)
							.Text(LOCTEXT("SourceFileLabel", "Source file:"))
						]

						+ SGridPanel::Slot(1, 2)
						[
							SNew(STextBlock)
							.Text(SourceFileText)
							.WrapTextAt(560.0f)
						]
					]
				]
			];
	}

	/** Makes the content of a choice button: its text, with a warning icon before it if bShowWarning is true. */
	TSharedRef<SWidget> MakeChoiceButtonContent(const FText& Text, bool bShowWarning)
	{
		return SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 4.0f, 0.0f)
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.WarningWithColor"))
				.Visibility(bShowWarning ? EVisibility::Visible : EVisibility::Collapsed)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(Text)
			];
	}
}

void SInterchangeAssetCollisionDialog::Construct(const FArguments& InArgs)
{
	using namespace UE::Interchange::Private::AssetCollisionDialog;

	ParentWindow = InArgs._ParentWindow;

	check(InArgs._Collision);
	const FAssetCollision& Collision = *InArgs._Collision;
	const UObject* ExistingAsset = Collision.ExistingAsset;
	const UClass* ExistingAssetClass = ExistingAsset ? ExistingAsset->GetClass() : nullptr;
	const UClass* NewAssetClass = Collision.NewAssetClass;
	const FString ExistingAssetPackageName = ExistingAsset ? ExistingAsset->GetPackage()->GetName() : FString();

	// The import cannot replace an asset of another class, or use it in place of the new asset. Then only Append gives an asset to the import
	const bool bIsExistingAssetCompatible = ExistingAssetClass && NewAssetClass && ExistingAssetClass->IsChildOf(NewAssetClass);

	const FText ReplaceToolTip = bIsExistingAssetCompatible
		? LOCTEXT("ReplaceToolTip", "Replace the existing asset with the new asset.\nThe import will use the new asset.")
		: LOCTEXT("ReplaceOtherClassToolTip", "The existing asset is of another class, so the import cannot replace it, and will not create the new asset.\nThe import will not use either asset.");
	const FText AppendToolTip = FText::Format(LOCTEXT("AppendToolTip", "Keep the existing asset, and create the new asset as '{0}'.\nThe import will use the new asset."), FText::FromString(Collision.AppendedAssetName));
	const FText SkipToolTip = bIsExistingAssetCompatible
		? LOCTEXT("SkipToolTip", "Keep the existing asset, and do not create the new asset.\nThe import will use the existing asset.")
		: LOCTEXT("SkipOtherClassToolTip", "Keep the existing asset, and do not create the new asset. The existing asset is of another class, so the import cannot use it in place of the new asset.\nThe import will not use either asset.");

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
		.Padding(16.0f)
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 12.0f, 0.0f)
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush("Icons.WarningWithColor.Large"))
				]

				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("Message", "An asset already exists at the target location. How should the collision be handled?"))
					.WrapTextAt(600.0f)
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 16.0f, 0.0f, 0.0f)
			[
				MakeAssetBox(LOCTEXT("ExistingAsset", "Existing asset"), ExistingAssetPackageName, ExistingAssetClass, GetSourceFilename(ExistingAsset), !bIsExistingAssetCompatible)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 8.0f, 0.0f, 0.0f)
			[
				MakeAssetBox(LOCTEXT("NewAsset", "New asset"), Collision.NewAssetPackageName, NewAssetClass, Collision.NewAssetSourceFilename, !bIsExistingAssetCompatible)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 16.0f, 0.0f, 0.0f)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					SNew(SCheckBox)
					.IsChecked_Lambda([this]()
					{
						return bApplyToAll ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
					.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
					{
						bApplyToAll = NewState == ECheckBoxState::Checked;
					})
					.ToolTipText(LOCTEXT("ApplyToAllToolTip", "Use this choice for all the other assets that already exist, until all the current imports are complete."))
					[
						SNew(STextBlock)
						.Text(LOCTEXT("ApplyToAll", "Apply to all"))
					]
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(16.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(SUniformGridPanel)
					.SlotPadding(FMargin(4.0f, 0.0f))

					+ SUniformGridPanel::Slot(0, 0)
					[
						SNew(SButton)
						.HAlign(HAlign_Center)
						.ToolTipText(ReplaceToolTip)
						.OnClicked(this, &SInterchangeAssetCollisionDialog::OnChoiceClicked, EInterchangeAssetCollisionHandling::Replace)
						[
							MakeChoiceButtonContent(LOCTEXT("Replace", "Replace"), !bIsExistingAssetCompatible)
						]
					]

					+ SUniformGridPanel::Slot(1, 0)
					[
						SNew(SButton)
						.HAlign(HAlign_Center)
						.ToolTipText(AppendToolTip)
						.OnClicked(this, &SInterchangeAssetCollisionDialog::OnChoiceClicked, EInterchangeAssetCollisionHandling::Append)
						.Text(LOCTEXT("Append", "Append"))
					]

					+ SUniformGridPanel::Slot(2, 0)
					[
						SNew(SButton)
						.HAlign(HAlign_Center)
						.ToolTipText(SkipToolTip)
						.OnClicked(this, &SInterchangeAssetCollisionDialog::OnChoiceClicked, EInterchangeAssetCollisionHandling::Skip)
						[
							MakeChoiceButtonContent(LOCTEXT("Skip", "Skip"), !bIsExistingAssetCompatible)
						]
					]
				]
			]
		]
	];
}

EInterchangeAssetCollisionHandling SInterchangeAssetCollisionDialog::ShowModal(const FAssetCollision& Collision, bool& bOutApplyToAll)
{
	TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(LOCTEXT("WindowTitle", "Asset Already Exists"))
		.SizingRule(ESizingRule::Autosized)
		.AutoCenter(EAutoCenter::PreferredWorkArea)
		.SupportsMinimize(false)
		.SupportsMaximize(false);

	TSharedRef<SInterchangeAssetCollisionDialog> Dialog = SNew(SInterchangeAssetCollisionDialog)
		.Collision(&Collision)
		.ParentWindow(Window);
	Window->SetContent(Dialog);

	FSlateApplication::Get().AddModalWindow(Window, FGlobalTabmanager::Get()->GetRootWindow(), false);

	// If the user closes the window and does not click a button, skip only this asset
	bOutApplyToAll = Dialog->bChoiceClicked && Dialog->bApplyToAll;
	return Dialog->bChoiceClicked ? Dialog->CollisionHandling : EInterchangeAssetCollisionHandling::Skip;
}

FReply SInterchangeAssetCollisionDialog::OnChoiceClicked(EInterchangeAssetCollisionHandling InCollisionHandling)
{
	CollisionHandling = InCollisionHandling;
	bChoiceClicked = true;

	if (TSharedPtr<SWindow> Window = ParentWindow.Pin())
	{
		Window->RequestDestroyWindow();
	}

	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
