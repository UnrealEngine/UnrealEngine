// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataflowRendering/DataflowDebugMeshSettingsCustomization.h"

#include "DataflowRendering/DataflowDebugMeshRenderableType.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailPropertyRow.h"
#include "PropertyHandle.h"
#include "Styling/AppStyle.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "DataflowDebugMeshSettingsCustomization"

namespace UE::Dataflow
{
	namespace Private
	{
		/** Wide enough for a colour swatch to read as one, narrow enough to keep both clusters on the row. */
		static constexpr float DebugColorWidth = 44.0f;
	}

	TSharedRef<IPropertyTypeCustomization> FDataflowDebugMeshRenderElementSettingsCustomization::MakeInstance()
	{
		return MakeShared<FDataflowDebugMeshRenderElementSettingsCustomization>();
	}

	TSharedRef<SWidget> FDataflowDebugMeshRenderElementSettingsCustomization::MakeToggleAndColor(const TSharedPtr<IPropertyHandle>& ToggleHandle, const TSharedPtr<IPropertyHandle>& ColorHandle, const FText& Label) const
	{
		if (!ToggleHandle || !ColorHandle)
		{
			return SNullWidget::NullWidget;
		}

		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				ToggleHandle->CreatePropertyValueWidget(/*bDisplayDefaultPropertyButtons*/false)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(4.0f, 0.0f, 6.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text(Label)
				.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 16.0f, 0.0f)
			[
				SNew(SBox)
				.WidthOverride(Private::DebugColorWidth)
				.IsEnabled(TAttribute<bool>::CreateLambda([ToggleHandle]()
					{
						bool bEnabled = false;
						return ToggleHandle->GetValue(bEnabled) == FPropertyAccess::Success && bEnabled;
					}))
				[
					ColorHandle->CreatePropertyValueWidget(/*bDisplayDefaultPropertyButtons*/false)
				]
			];
	}

	void FDataflowDebugMeshRenderElementSettingsCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
	{
		const TSharedPtr<IPropertyHandle> ShowIDsHandle = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FDataflowDebugMeshRenderElementSettings, bShowIDs));
		const TSharedPtr<IPropertyHandle> IDsColorHandle = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FDataflowDebugMeshRenderElementSettings, IDsColor));
		const TSharedPtr<IPropertyHandle> ShowNormalsHandle = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FDataflowDebugMeshRenderElementSettings, bShowNormals));
		const TSharedPtr<IPropertyHandle> NormalsColorHandle = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FDataflowDebugMeshRenderElementSettings, NormalsColor));

		HeaderRow
		.NameContent()
		[
			PropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		.MinDesiredWidth(240.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				MakeToggleAndColor(ShowIDsHandle, IDsColorHandle, LOCTEXT("IDsLabel", "IDs"))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				MakeToggleAndColor(ShowNormalsHandle, NormalsColorHandle, LOCTEXT("NormalsLabel", "Normals"))
			]
		];
	}

	void FDataflowDebugMeshRenderElementSettingsCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
	{
		const TSharedPtr<IPropertyHandle> ShowNormalsHandle = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FDataflowDebugMeshRenderElementSettings, bShowNormals));

		// Everything else now lives on the header row, so only what the header cannot express is
		// left as a child: the numbers shaping the normals once they are switched on.
		const FName DependentPropertyNames[] =
		{
			GET_MEMBER_NAME_CHECKED(FDataflowDebugMeshRenderElementSettings, NormalsLength),
			GET_MEMBER_NAME_CHECKED(FDataflowDebugMeshRenderElementSettings, NormalsThickness),
		};

		for (const FName& PropertyName : DependentPropertyNames)
		{
			const TSharedPtr<IPropertyHandle> ChildHandle = PropertyHandle->GetChildHandle(PropertyName);
			if (!ChildHandle)
			{
				continue;
			}

			IDetailPropertyRow& Row = ChildBuilder.AddProperty(ChildHandle.ToSharedRef());
			Row.Visibility(TAttribute<EVisibility>::CreateSP(this, &FDataflowDebugMeshRenderElementSettingsCustomization::GetDependentRowVisibility, ShowNormalsHandle));
		}
	}

	EVisibility FDataflowDebugMeshRenderElementSettingsCustomization::GetDependentRowVisibility(TSharedPtr<IPropertyHandle> ToggleHandle) const
	{
		bool bVisible = false;
		if (!ToggleHandle || ToggleHandle->GetValue(bVisible) != FPropertyAccess::Success)
		{
			return EVisibility::Visible;
		}

		return bVisible ? EVisibility::Visible : EVisibility::Collapsed;
	}
}

#undef LOCTEXT_NAMESPACE
