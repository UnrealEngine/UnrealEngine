// Copyright Epic Games, Inc. All Rights Reserved.

#include "RCAssetPathElementCustomization.h"

#include "Behaviour/Builtin/Path/RCSetAssetByPathBehaviour.h"
#include "DetailLayoutBuilder.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "IDetailChildrenBuilder.h"
#include "IPropertyUtilities.h"
#include "IRemoteControlPropertyHandle.h"
#include "PropertyCustomizationHelpers.h"
#include "UI/Behaviour/Builtin/Path/RCBehaviorSetAssetByPathModelNew.h"
#include "UI/RemoteControlPanelStyle.h"
#include "UI/SRCPanelExposedEntitiesList.h"
#include "UI/SRCPanelExposedField.h"
#include "UI/SRCPanelTreeNode.h"
#include "UI/SRemoteControlPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SToolTip.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "RCAssetPathElementCustomization"

TSharedRef<IPropertyTypeCustomization> FRCAssetPathElementCustomization::MakeInstance()
{
	return MakeShared<FRCAssetPathElementCustomization>(nullptr);
}

TSharedRef<IPropertyTypeCustomization> FRCAssetPathElementCustomization::MakeInstance(TSharedPtr<FRCSetAssetByPathBehaviorModelNew> InPathBehaviorModelNew)
{
	return MakeShared<FRCAssetPathElementCustomization>(InPathBehaviorModelNew);
}

FRCAssetPathElementCustomization::FRCAssetPathElementCustomization(TSharedPtr<FRCSetAssetByPathBehaviorModelNew> InPathBehaviorModelNew)
	: PathBehaviorModelNewWeak(InPathBehaviorModelNew)
{

}

void FRCAssetPathElementCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& InHeaderRow, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	ArrayEntryHandle = InPropertyHandle;
	PropertyUtilities = InCustomizationUtils.GetPropertyUtilities();
	IsInputHandle = ArrayEntryHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FRCAssetPathElement, bIsInput));
	PathHandle = ArrayEntryHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FRCAssetPathElement, Path));

	if (!IsInputHandle.IsValid() || !PathHandle.IsValid())
	{
		return;
	}

	PathHandle->SetOnPropertyValueChanged(FSimpleDelegate::CreateSP(this, &FRCAssetPathElementCustomization::OnPathChanged));

	const TSharedRef<SToolTip> GetAssetPathToolTipWidget = SNew(SToolTip)
		.Text(LOCTEXT("RCGetAssetPathButton_Tooltip", "Get the path of the currently first selected asset in the content browser and set it to the current path"));

	const TSharedRef<SToolTip> CreateControllerToolTipWidget = SNew(SToolTip)
		.Text(LOCTEXT("RCCreateController_Tooltip", "Create a controller for the given RC Input path entry"));

	InHeaderRow.NameContent()
		[
			InPropertyHandle->CreatePropertyNameWidget()
		];

	InHeaderRow.ValueContent()
	[
		SNew(SHorizontalBox)
        // RC Input CheckBox
		+SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(5.f, 0.f)
		.VAlign(VAlign_Center)
		[
			SNew(SCheckBox)
			.Style(&FRemoteControlPanelStyle::Get()->GetWidgetStyle<FCheckBoxStyle>("RemoteControlPathBehaviour.AssetCheckBox"))
			.IsChecked(this, &FRCAssetPathElementCustomization::IsChecked)
			.OnCheckStateChanged(this, &FRCAssetPathElementCustomization::OnCheckStateChanged)
			.IsFocusable(false)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("RCInputButtonAssetPath", "RCInput"))
				.Font(IDetailLayoutBuilder::GetDetailFont())
			]
		]

		// Path String
		+SHorizontalBox::Slot()
		.FillWidth(1.f)
		.Padding(5.f, 0.f)
		.VAlign(VAlign_Center)
		[
			PathHandle->CreatePropertyValueWidget(false)
		]

		+SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SWidgetSwitcher)
			.WidgetIndex(this, &FRCAssetPathElementCustomization::OnGetWidgetSwitcherIndex)
			// [0] Get Current Selected Asset Path Button
			+ SWidgetSwitcher::Slot()
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.OnClicked(this, &FRCAssetPathElementCustomization::OnGetAssetFromSelectionClicked)
				.ToolTip(GetAssetPathToolTipWidget)
				.IsFocusable(false)
				.ContentPadding(0)
				.Content()
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush("Icons.Use"))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			]

			// [1] Create Controller button
			+ SWidgetSwitcher::Slot()
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.IsEnabled(this, &FRCAssetPathElementCustomization::IsCreateControllerButtonEnabled)
				.OnClicked(this, &FRCAssetPathElementCustomization::OnCreateControllerButtonClicked)
				.ToolTip(CreateControllerToolTipWidget)
				.IsFocusable(false)
				.ContentPadding(0)
				.Content()
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush("Icons.PlusCircle"))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			]
		]
	];
}

void FRCAssetPathElementCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailChildrenBuilder& InChildBuilder, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
}

void FRCAssetPathElementCustomization::OnPathChanged() const
{
	if (!PathHandle.IsValid() || !IsInputHandle.IsValid())
	{
		return;
	}

	bool bIsRCInput = false;
	IsInputHandle->GetValue(bIsRCInput);
}

ECheckBoxState FRCAssetPathElementCustomization::IsChecked() const
{
	ECheckBoxState ReturnValue = ECheckBoxState::Undetermined;
	if (IsInputHandle.IsValid())
	{
		bool bIsInput;
		const FPropertyAccess::Result Result = IsInputHandle->GetValue(bIsInput);
		if (Result == FPropertyAccess::Success)
		{
			ReturnValue = bIsInput ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
		}
	}
	return ReturnValue;
}

void FRCAssetPathElementCustomization::OnCheckStateChanged(ECheckBoxState InNewState) const
{
	if (!IsInputHandle.IsValid())
	{
		return;
	}
	const bool bIsInput = InNewState == ECheckBoxState::Checked;
	IsInputHandle->SetValue(bIsInput);
}

FReply FRCAssetPathElementCustomization::OnGetAssetFromSelectionClicked() const
{
	FString PathString = GetSelectedAssetPath();

	if (PathString.IsEmpty())
	{
		return FReply::Handled();
	}

	// Remove the initial Game
	PathString.RemoveFromStart("/Game/");

	// Clear it, in case it is an already used one.
	// Use the first one in the Array
	int32 IndexOfLast;

	// Remove anything after the last /
	PathString.FindLastChar('/', IndexOfLast);

	if (IndexOfLast != INDEX_NONE)
	{
		if (IndexOfLast != (PathString.Len() - 1))
		{
			// Keep the slash
			PathString.RemoveAt(IndexOfLast + 1, PathString.Len() - IndexOfLast - 1);
		}
	}
	else
	{
		// if the Index is -1 then it means that we are selecting an asset already in the topmost folder
		// So we clear the string since it will just contains the AssetName
		PathString.Empty();
	}

	if (IsInputHandle.IsValid())
	{
		IsInputHandle->SetValue(false);
	}
	if (PathHandle.IsValid())
	{
		PathHandle->SetValue(PathString);
	}
	return FReply::Handled();
}

bool FRCAssetPathElementCustomization::IsCreateControllerButtonEnabled() const
{
	FString Value;
	PathHandle->GetValue(Value);

	return Value.IsEmpty();
}

FReply FRCAssetPathElementCustomization::OnCreateControllerButtonClicked() const
{
	if (PropertyUtilities.IsValid() && ArrayEntryHandle.IsValid())
	{
		FPropertyChangedEvent Event(ArrayEntryHandle->GetProperty(), EPropertyChangeType::ValueSet);
		Event.MemberProperty = ArrayEntryHandle->GetProperty();

		TMap<FString, int32> ArrayIndexPerObject;
		ArrayIndexPerObject.Add(Event.GetMemberPropertyName().ToString(), ArrayEntryHandle->GetArrayIndex());

		Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndexPerObject, 1));
		Event.ObjectIteratorIndex = 0;
		PropertyUtilities->NotifyFinishedChangingProperties(Event);
	}
	return FReply::Handled();
}

int32 FRCAssetPathElementCustomization::OnGetWidgetSwitcherIndex() const
{
	return IsChecked() == ECheckBoxState::Checked ? 1 : 0;
}

FString FRCAssetPathElementCustomization::GetSelectedAssetPath() const
{
	FString AssetPath = GetSelectedAssetPath_ContentBrowser();

	if (!AssetPath.IsEmpty())
	{
		return AssetPath;
	}

	return GetSelectedAssetPath_EntityList();
}

FString FRCAssetPathElementCustomization::GetSelectedAssetPath_ContentBrowser() const
{
	TArray<FAssetData> AssetData;
	GEditor->GetContentBrowserSelections(AssetData);

	if (AssetData.Num() > 0)
	{
		const UObject* SelectedAsset = AssetData[0].GetAsset();
		return SelectedAsset->GetPathName();
	}

	return FString();
}

FString FRCAssetPathElementCustomization::GetSelectedAssetPath_EntityList() const
{
	TSharedPtr<FRCSetAssetByPathBehaviorModelNew> PathBehaviorModel = PathBehaviorModelNewWeak.Pin();

	if (!PathBehaviorModel.IsValid())
	{
		return FString();
	}

	TSharedPtr<SRemoteControlPanel> RCPanel = PathBehaviorModel->GetRemoteControlPanel();

	if (!RCPanel.IsValid())
	{
		return FString();
	}

	TSharedPtr<SRCPanelExposedEntitiesList> EntityList = RCPanel->GetEntityList();

	if (!EntityList.IsValid())
	{
		return FString();
	}

	TArray<TSharedPtr<SRCPanelTreeNode>> SelectedEntities = EntityList->GetSelectedEntities();

	for (const TSharedPtr<SRCPanelTreeNode>& SelectedEntity : SelectedEntities)
	{
		if (!SelectedEntity.IsValid())
		{
			continue;
		}

		if (SelectedEntity->GetRCType() != SRCPanelTreeNode::Field)
		{
			continue;
		}

		TSharedPtr<FRemoteControlField> RCField = StaticCastSharedPtr<SRCPanelExposedField>(SelectedEntity)->GetRemoteControlField().Pin();

		if (!RCField.IsValid() || RCField->FieldType != EExposedFieldType::Property || !RCField->IsBound())
		{
			continue;
		}

		TSharedPtr<IRemoteControlPropertyHandle> PropertyHandle = StaticCastSharedPtr<FRemoteControlProperty>(RCField)->GetPropertyHandle();

		if (!PropertyHandle.IsValid())
		{
			continue;
		}

		UObject* Object = nullptr;

		if (PropertyHandle->GetValue(Object))
		{
			if (Object && Object->IsAsset())
			{
				return Object->GetPathName();
			}
		}
	}

	return FString();
}

#undef LOCTEXT_NAMESPACE
