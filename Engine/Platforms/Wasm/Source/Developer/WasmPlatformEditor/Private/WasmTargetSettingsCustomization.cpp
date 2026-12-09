// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WasmTargetSettingsCustomization.h"
#include "WasmTargetSettings.h"
#include "PropertyHandle.h"
#include "IDetailPropertyRow.h"
#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "Misc/EngineBuildSettings.h"

#include "DetailWidgetRow.h"
//#include "Widgets/DeclarativeSyntaxSupport.h"
//#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
//#include "Widgets/SWidget.h"
#include "Widgets/Images/SImage.h"
//#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
//#include "Widgets/Layout/SBox.h"
//#include "Widgets/Layout/SWidgetSwitcher.h"
//#include "Widgets/Notifications/SNotificationList.h"
//#include "Widgets/Text/SRichTextBlock.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "WasmTargetSettings"
DEFINE_LOG_CATEGORY_STATIC(LogIOSTargetSettings, Log, All);

//////////////////////////////////////////////////////////////////////////
// FWasmTargetSettingsCustomization
namespace FWasmTargetSettingsCustomizationConstants
{
	const FText DisabledTip = LOCTEXT("GitHubSourceRequiredToolTip", "This requires GitHub source.");
}


//////////////////////////////////////////////////////////////////////////
class WasmDeprecationBanner : public SCompoundWidget
{
	SLATE_BEGIN_ARGS(WasmDeprecationBanner)
	{}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		ChildSlot
		[
			SNew(SBorder)
			.BorderBackgroundColor(this, &WasmDeprecationBanner::GetBorderColor)
			.BorderImage(FAppStyle::GetBrush("ToolPanel.LightGroupBorder"))
			.Padding(8.0f)
			[
				SNew(SHorizontalBox)
				//	.ToolTipText(Tooltip)

				// Status icon
				+SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush("SettingsEditor.WarningIcon"))
				]

				// Notice
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.Padding(16.0f, 0.0f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.ColorAndOpacity(FLinearColor::White)
					.ShadowColorAndOpacity(FLinearColor::Black)
					.ShadowOffset(FVector2D::UnitVector)
					.Text(LOCTEXT("WasmDeprecatedPlatformMessageText",
						"Wasm platform deprecated!  To be moved as a community supported platform."))
				]
			]
		];
	}

	FSlateColor GetBorderColor() const
	{
		return FLinearColor(0.8f, 0, 0);
	}
};

//////////////////////////////////////////////////////////////////////////


TSharedRef<IDetailCustomization> FWasmTargetSettingsCustomization::MakeInstance()
{
	return MakeShareable(new FWasmTargetSettingsCustomization);
}

FWasmTargetSettingsCustomization::FWasmTargetSettingsCustomization()
{
}

FWasmTargetSettingsCustomization::~FWasmTargetSettingsCustomization()
{
}

void FWasmTargetSettingsCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailLayout)
{
//	BuildDeprecationMessage(DetailLayout); // !!! Wasm Deprecation Message
	// --------------------------------------------------
	BuildEmscriptenCategory(DetailLayout);
	AudioPluginWidgetManager.BuildAudioCategory(DetailLayout, FString("Wasm"));
}

void FWasmTargetSettingsCustomization::BuildEmscriptenCategory(IDetailLayoutBuilder& DetailLayout)
{
	IDetailCategoryBuilder& EmscriptenCategory = DetailLayout.EditCategory(TEXT("Emscripten"));

#define SETUP_SOURCEONLY_PROP(PropName, Category) \
	{ \
		TSharedRef<IPropertyHandle> PropertyHandle = DetailLayout.GetProperty(GET_MEMBER_NAME_CHECKED(UWasmTargetSettings, PropName)); \
		Category.AddProperty(PropertyHandle) \
			.IsEnabled(FEngineBuildSettings::IsSourceDistribution()) \
			.ToolTip(FEngineBuildSettings::IsSourceDistribution() ? PropertyHandle->GetToolTipText() : FWasmTargetSettingsCustomizationConstants::DisabledTip); \
	}

	SETUP_SOURCEONLY_PROP(EnableIndexedDB, EmscriptenCategory);

	SETUP_SOURCEONLY_PROP(EnableMultithreading, EmscriptenCategory);
}

void FWasmTargetSettingsCustomization::BuildDeprecationMessage(IDetailLayoutBuilder& DetailLayout)
{
	IDetailCategoryBuilder& WasmPlatformDeprecatedCategory = DetailLayout.EditCategory(TEXT("Wasm Platform Deprecated"));
	TSharedRef<WasmDeprecationBanner> PlatformSetupMessage = SNew(WasmDeprecationBanner);
	WasmPlatformDeprecatedCategory.AddCustomRow(LOCTEXT("Warning", "Warning"), false)
		.WholeRowWidget
		[
			PlatformSetupMessage
		];
}

//////////////////////////////////////////////////////////////////////////

#undef LOCTEXT_NAMESPACE
