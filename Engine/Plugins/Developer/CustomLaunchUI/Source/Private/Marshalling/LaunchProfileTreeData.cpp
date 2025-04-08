// Copyright Epic Games, Inc. All Rights Reserved.

#include "Marshalling/LaunchProfileTreeData.h"
#include "Marshalling/ILaunchProfileMarshaller.h"
#include "Styling/CustomLaunchUIStyle.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/SBoxPanel.h"
#include "Layout/Visibility.h"
#include "Framework/Application/SlateApplication.h"
#include "DesktopPlatformModule.h"


#define LOCTEXT_NAMESPACE "SCustomLaunchCustomProfileEditor"

namespace CustomLaunchUI
{
	FLaunchProfileTreeData::FLaunchProfileTreeData(ILauncherProfilePtr InProfile, TSharedRef<CustomLaunchUI::FModel> InModel, ILaunchProfileMarshaller* InMarshaller) 
		: Profile(InProfile)
		, Model(InModel)
		, Marshaller(InMarshaller)
	{
		check(Marshaller);
	}

	FLaunchProfileTreeNode& FLaunchProfileTreeData::AddHeading( FText InName )
	{
		FLaunchProfileTreeNodePtr TreeNode = MakeShared<FLaunchProfileTreeNode>(this);
		TreeNode->Name = InName;
		Nodes.Add(TreeNode);

		return *TreeNode.Get();
	}



	FLaunchProfileTreeNode::FLaunchProfileTreeNode( const FLaunchProfileTreeData* InTreeData ) 
		: TreeData(InTreeData)
	{
	}

	FLaunchProfileTreeNode& FLaunchProfileTreeNode::AddWidget( FText InName, FCallbacks&& InWidgetCallbacks, TSharedRef<SWidget> InValueWidget )
	{
		FLaunchProfileTreeNodePtr TreeNode = MakeShared<FLaunchProfileTreeNode>(TreeData);
		TreeNode->Name = InName;
		TreeNode->Widget = InValueWidget;
		TreeNode->Callbacks = InWidgetCallbacks;
		Children.Add(TreeNode);

		return *this;
	}

	FLaunchProfileTreeNode& FLaunchProfileTreeNode::AddWidget( FText InName, TSharedRef<SWidget> InValueWidget )
	{
		return AddWidget( InName, {}, InValueWidget );
	}


	FLaunchProfileTreeNode& FLaunchProfileTreeNode::AddBoolean( FText InName, FBooleanCallbacks&& BooleanCallbacks )
	{
		check(BooleanCallbacks.GetValue);
		check(BooleanCallbacks.SetValue);

		FCallbacks WidgetCallbacks
		{
			.IsVisible = BooleanCallbacks.IsVisible,
			.IsEnabled = BooleanCallbacks.IsEnabled,
		};
		if (BooleanCallbacks.GetDefaultValue != nullptr)
		{
			WidgetCallbacks.IsDefault = [BooleanCallbacks]()
			{
				return BooleanCallbacks.GetValue() == BooleanCallbacks.GetDefaultValue();
			};

			WidgetCallbacks.SetToDefault = [BooleanCallbacks]()
			{
				BooleanCallbacks.SetValue(BooleanCallbacks.GetDefaultValue());
				// nb. OnPropertyChanged is called via SCustomLaunchWidgetTableRow's set to default
			};
		};

		auto SetCheckState = [this, BooleanCallbacks]( ECheckBoxState CheckState )
		{
			BooleanCallbacks.SetValue( (CheckState == ECheckBoxState::Checked) );
			TreeData->Marshaller->OnPropertyChanged();
		};

		auto GetCheckState = [BooleanCallbacks]()
		{
			return BooleanCallbacks.GetValue() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
		};

		return AddWidget( InName,
			MoveTemp(WidgetCallbacks),
			SNew(SCheckBox)
			.OnCheckStateChanged_Lambda(SetCheckState)
			.IsChecked_Lambda(GetCheckState)
		);
	}

	FLaunchProfileTreeNode& FLaunchProfileTreeNode::AddString( FText InName, FStringCallbacks&& StringCallbacks )
	{
		check(StringCallbacks.GetValue);
		check(StringCallbacks.SetValue);

		FCallbacks WidgetCallbacks
		{
			.IsVisible = StringCallbacks.IsVisible,
			.IsEnabled = StringCallbacks.IsEnabled,
		};
		if (StringCallbacks.GetDefaultValue != nullptr)
		{
			WidgetCallbacks.IsDefault = [StringCallbacks]()
			{
				return StringCallbacks.GetValue() == StringCallbacks.GetDefaultValue();
			};

			WidgetCallbacks.SetToDefault = [StringCallbacks]()
			{
				StringCallbacks.SetValue(StringCallbacks.GetDefaultValue());
				// nb. OnPropertyChanged is called via SCustomLaunchWidgetTableRow's set to default
			};
		};

		auto SetString = [this, StringCallbacks]( const FText& InText, ETextCommit::Type InTextCommit )
		{
			StringCallbacks.SetValue( InText.ToString() );
			TreeData->Marshaller->OnPropertyChanged();
		};

		auto GetString = [StringCallbacks]()
		{
			return FText::FromString(StringCallbacks.GetValue());
		};

		return AddWidget( InName,
			MoveTemp(WidgetCallbacks),
			SNew(SMultiLineEditableTextBox)
			.AllowMultiLine(false)
			.AutoWrapText(true)
			.Font(FCoreStyle::Get().GetFontStyle("SmallFont"))
			.Text_Lambda( GetString )
			.OnTextCommitted_Lambda( SetString )
		);

	}

	FLaunchProfileTreeNode& FLaunchProfileTreeNode::AddDirectoryString( FText InName, FStringCallbacks&& StringCallbacks )
	{
		check(StringCallbacks.GetValue);
		check(StringCallbacks.SetValue);

		FCallbacks WidgetCallbacks
		{
			.IsVisible = StringCallbacks.IsVisible,
			.IsEnabled = StringCallbacks.IsEnabled,
		};
		if (StringCallbacks.GetDefaultValue != nullptr)
		{
			WidgetCallbacks.IsDefault = [StringCallbacks]()
			{
				return StringCallbacks.GetValue() == StringCallbacks.GetDefaultValue();
			};

			WidgetCallbacks.SetToDefault = [StringCallbacks]()
			{
				StringCallbacks.SetValue(StringCallbacks.GetDefaultValue());
				// nb. OnPropertyChanged is called via SCustomLaunchWidgetTableRow's set to default
			};
		};

		auto SetString = [this, StringCallbacks]( const FText& InText, ETextCommit::Type InTextCommit )
		{
			StringCallbacks.SetValue( InText.ToString() );
			TreeData->Marshaller->OnPropertyChanged();
		};

		auto GetString = [StringCallbacks]()
		{
			return FText::FromString(StringCallbacks.GetValue());
		};

		auto OnBrowse = [this,StringCallbacks]()
		{
			FString InitialDirectory = StringCallbacks.GetValue();
			if (InitialDirectory.IsEmpty())
			{
				InitialDirectory = this->TreeData->Profile->GetProjectBasePath();
			}
			if (!InitialDirectory.IsEmpty() && FPaths::IsRelative(InitialDirectory))
			{
				InitialDirectory = FPaths::Combine( FPaths::RootDir(), InitialDirectory );
			}

			const void* ParentWindowHandle = FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr);
			FString OutDirectory;
			if (FDesktopPlatformModule::Get()->OpenDirectoryDialog(ParentWindowHandle, LOCTEXT("FolderDialogTitle", "Choose a directory").ToString(), InitialDirectory, OutDirectory))
			{
				if (FPaths::IsUnderDirectory(OutDirectory, FPaths::RootDir()))
				{
					FPaths::MakePathRelativeTo(OutDirectory, *FPaths::RootDir());
				}

				StringCallbacks.SetValue( OutDirectory );
				TreeData->Marshaller->OnPropertyChanged();
			}

			return FReply::Handled();
		};


		return AddWidget( InName,
			MoveTemp(WidgetCallbacks),
			SNew(SHorizontalBox)

			// path field
			+SHorizontalBox::Slot()
			.FillWidth(1)
			.VAlign(VAlign_Center)
			[
				SNew(SEditableTextBox)
				.Font(FCoreStyle::Get().GetFontStyle("SmallFont"))
				.Text_Lambda( GetString )
				.OnTextCommitted_Lambda( SetString )
			]

			// browse button
			+SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(FMargin(4, 0, 0, 0))
			.VAlign(VAlign_Center)
			[
				SNew(SButton)
				.ButtonStyle(FCustomLaunchUIStyle::Get(), "HoverHintOnly")
				.ToolTipText(LOCTEXT("DirBrowseTip", "Browse for a folder"))
				.OnClicked_Lambda(OnBrowse)
				.ContentPadding(2)
				[
					SNew(SImage)
					.Image(FCustomLaunchUIStyle::Get().GetBrush("PathPickerButton"))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			]
		);
	}



}

#undef LOCTEXT_NAMESPACE
