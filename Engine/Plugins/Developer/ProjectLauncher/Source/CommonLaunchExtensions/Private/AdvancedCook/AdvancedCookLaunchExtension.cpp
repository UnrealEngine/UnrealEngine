// Copyright Epic Games, Inc. All Rights Reserved.

#include "AdvancedCook/AdvancedCookLaunchExtension.h"
#include "Widgets/Shared/SCustomLaunchMapListView.h"
#include "Widgets/Shared/SCustomLaunchCultureListView.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "SResizeBox.h"
#include "SlateOptMacros.h"

#define LOCTEXT_NAMESPACE "FAdvancedCookLaunchExtensionInstance"



FAdvancedCookLaunchExtensionInstance::FAdvancedCookLaunchExtensionInstance( FArgs& InArgs ) 
	: ProjectLauncher::FLaunchExtensionInstance(InArgs)
{
	MapOption = GetProfile()->GetCookedMaps().Num() > 0 ? EMapOption::Selected : EMapOption::Startup;

	CachedCulturesToCook = GetProfile()->GetCookedCultures();
	CultureOption = (CachedCulturesToCook.Num() == 1 && CachedCulturesToCook.Contains(TEXT("en"))) ? ECultureOption::Default : ECultureOption::Custom;
}


bool FAdvancedCookLaunchExtensionInstance::IsAvailable() const
{
	return (GetConfigBool(EConfig::PerProfile, TEXT("Enabled") ) || HasAdvancedCookOptions());
}


void FAdvancedCookLaunchExtensionInstance::MakeCustomExtensionSubmenu( FMenuBuilder& MenuBuilder )
{
	auto IsEnabled = [this]()
	{
		return GetConfigBool(EConfig::PerProfile, TEXT("Enabled") );
	};

	auto ToggleEnabled = [this,IsEnabled]()
	{
		SetConfigBool(EConfig::PerProfile, TEXT("Enabled"), !IsEnabled() );
	};

	auto CanToggle = [this,IsEnabled]()
	{
		return !HasAdvancedCookOptions();
	};

	auto GetToolTip = [this]()
	{
		if (HasAdvancedCookOptions() && IsAvailable())
		{
			return LOCTEXT("CannotDisable","This extension cannot be disabled while there are advanced cook options configured");
		}

		return FText::GetEmpty();
	};


	MenuBuilder.AddMenuEntry(
		LOCTEXT("EnableAdvancedCookLabel", "Enable Advanced Cook"),
		TAttribute<FText>::CreateLambda(GetToolTip),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda(ToggleEnabled),
			FCanExecuteAction::CreateLambda(CanToggle),
			FIsActionChecked::CreateSP(this, &FAdvancedCookLaunchExtensionInstance::IsAvailable)
		),
		NAME_None,
		EUserInterfaceActionType::Check);
}

bool FAdvancedCookLaunchExtensionInstance::HasAdvancedCookOptions() const
{
	if (!GetProfile()->IsCookingUnversioned() || !GetProfile()->GetCookOptions().IsEmpty() || GetProfile()->GetCookedMaps().Num() > 0)
	{
		return true;
	}

	bool bHasDefaultCultures = (GetProfile()->GetCookedCultures().Num() == 1 && GetProfile()->GetCookedCultures()[0] == TEXT("en"));
	if (!bHasDefaultCultures)
	{
		return true;
	}

	// we're not using any advanced cook options
	return false;
}

void FAdvancedCookLaunchExtensionInstance::CustomizeTree( ProjectLauncher::FLaunchProfileTreeData& ProfileTreeData )
{
	auto IsVisible = [this]()
	{
		return IsAvailable() && (GetProfile()->GetCookMode() == ELauncherProfileCookModes::ByTheBook);
	};

	//ProfileTreeData.AddHeading( TEXT("Cooking"), LOCTEXT("CookingHeading", "Cook") )
	AddDefaultHeading(ProfileTreeData)
		.AddBoolean( LOCTEXT("UnversionedCookLabel", "Unversioned Cook"),
			{
				.GetValue = [this]()			{ return GetProfile()->IsCookingUnversioned(); },
				.SetValue = [this](bool bValue)	{ GetProfile()->SetUnversionedCooking(bValue); },
				.GetDefaultValue = [this]()		{ return GetDefaultProfile()->IsCookingUnversioned(); },
				.IsVisible = IsVisible,
				.Validation = ProjectLauncher::FValidation({ELauncherProfileValidationErrors::UnversionedAndIncremental}),
			}
		)
		.AddWidget( LOCTEXT("MapsToCookLabel", "Maps To Cook"), 
			{
				.IsVisible = IsVisible,
			},
			CreateMapListWidget()
		)
		.AddWidget( LOCTEXT("CulturesToCookLabel", "Cultures To Cook"), 
			{
				.IsVisible = IsVisible,
			},
			CreateCultureListWidget()
		)
		.AddString( LOCTEXT("AdditionalCookerOptionsLabel", "Additional Cooker Options"), 
			{
				.GetValue = [this]()				{ return GetProfile()->GetCookOptions(); },
				.SetValue = [this](FString Value)	{ GetProfile()->SetCookOptions( Value ); },
				.GetDefaultValue = []()				{ return FString(); },
				.IsVisible = IsVisible,
			}
		)
	;
}




BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
TSharedRef<SWidget> FAdvancedCookLaunchExtensionInstance::CreateMapListWidget()
{
	MapListView = 
		SNew(SCustomLaunchMapListView, GetModel())
		.OnSelectionChanged(this, &FAdvancedCookLaunchExtensionInstance::SetMapsToCook)
		.SelectedMaps(this, &FAdvancedCookLaunchExtensionInstance::GetMapsToCook)
		.ProjectPath_Lambda( [this]() { return GetModel()->GetProjectPath(GetProfile()); })
	;

	return SNew(SVerticalBox)

		// map option controls
		+SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0,2)
		[
			SNew(SHorizontalBox)

			// map option
			+SHorizontalBox::Slot()
			.Padding(0, 0)
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SSegmentedControl<EMapOption>)
				.Value( this, &FAdvancedCookLaunchExtensionInstance::GetMapOption)
				.OnValueChanged(this, &FAdvancedCookLaunchExtensionInstance::SetMapOption)

				+SSegmentedControl<EMapOption>::Slot(EMapOption::Startup)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("StartupMapsLabel", "Startup Maps"))
					.Font(FCoreStyle::Get().GetFontStyle("SmallFont"))
				]

				+SSegmentedControl<EMapOption>::Slot(EMapOption::Selected)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("SelectedMapsLabel", "Selected Maps"))
					.Font(FCoreStyle::Get().GetFontStyle("SmallFont"))
				]
			]

			// map selector controls (search etc)
			+SHorizontalBox::Slot()
			.Padding(8, 0)
			.FillWidth(1)
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.Visibility_Lambda([this](){ return GetMapOption() == EMapOption::Selected  ? EVisibility::Visible : EVisibility::Collapsed; } )
				[
					MapListView->MakeControlsWidget()
				]
			]
		]

		// map list
		+SVerticalBox::Slot()
		.FillHeight(1)
		[
			SNew(SVerticalResizeBox)
			.Visibility_Lambda([this](){ return (GetMapOption() == EMapOption::Selected) ? EVisibility::Visible : EVisibility::Collapsed; } )
			.HandleHeight(4)
			.ContentHeight(this, &FAdvancedCookLaunchExtensionInstance::GetMapListHeight)
			.ContentHeightChanged(this, &FAdvancedCookLaunchExtensionInstance::SetMapListHeight)
			.HandleColor( FAppStyle::Get().GetSlateColor("Colors.Secondary").GetSpecifiedColor() )
			[
				MapListView.ToSharedRef()
			]
		]
	;
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION



BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
TSharedRef<SWidget> FAdvancedCookLaunchExtensionInstance::CreateCultureListWidget()
{
	CultureListView = 
		SNew(SCustomLaunchCultureListView, GetModel())
		.OnSelectionChanged(this, &FAdvancedCookLaunchExtensionInstance::SetCulturesToCook)
		.SelectedCultures(this, &FAdvancedCookLaunchExtensionInstance::GetCulturesToCook)
		.ProjectPath_Lambda( [this]() { return GetModel()->GetProjectPath(GetProfile()); })
	;

	return SNew(SVerticalBox)

		// culture option controls
		+SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0,2)
		[
			SNew(SHorizontalBox)

			// culture option
			+SHorizontalBox::Slot()
			.Padding(0, 0)
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SSegmentedControl<ECultureOption>)
				.Value( this, &FAdvancedCookLaunchExtensionInstance::GetCultureOption)
				.OnValueChanged(this, &FAdvancedCookLaunchExtensionInstance::SetCultureOption)

				+SSegmentedControl<ECultureOption>::Slot(ECultureOption::Default)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("DefaultCultureLabel", "Default"))
					.Font(FCoreStyle::Get().GetFontStyle("SmallFont"))
				]

				+SSegmentedControl<ECultureOption>::Slot(ECultureOption::Custom)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("CustomCultureLabel", "Custom"))
					.Font(FCoreStyle::Get().GetFontStyle("SmallFont"))
				]
			]

			// culture selector controls (search etc)
			+SHorizontalBox::Slot()
			.Padding(8, 0)
			.FillWidth(1)
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.Visibility_Lambda([this](){ return GetCultureOption() == ECultureOption::Custom ? EVisibility::Visible : EVisibility::Collapsed; } )
				[
					CultureListView->MakeControlsWidget()
				]
			]
		]

		// culture list
		+SVerticalBox::Slot()
		.FillHeight(1)
		[
			SNew(SVerticalResizeBox)
			.Visibility_Lambda([this](){ return GetCultureOption() == ECultureOption::Custom ? EVisibility::Visible : EVisibility::Collapsed; } )
			.HandleHeight(4)
			.ContentHeight(this, &FAdvancedCookLaunchExtensionInstance::GetCultureListHeight)
			.ContentHeightChanged(this, &FAdvancedCookLaunchExtensionInstance::SetCultureListHeight)
			.HandleColor( FAppStyle::Get().GetSlateColor("Colors.Secondary").GetSpecifiedColor() )
			[
				CultureListView.ToSharedRef()
			]
		]
	;
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION


void FAdvancedCookLaunchExtensionInstance::SetMapsToCook(TArray<FString> MapsToCook)
{
	GetProfile()->ClearCookedMaps(); 
	for (const FString& Map : MapsToCook)
	{
		GetProfile()->AddCookedMap(Map);
	}

	OnPropertyChanged();
}

TArray<FString> FAdvancedCookLaunchExtensionInstance::GetMapsToCook() const
{
	return GetProfile()->GetCookedMaps();
}

float FAdvancedCookLaunchExtensionInstance::GetMapListHeight() const
{
	return MapListHeight;
}

void FAdvancedCookLaunchExtensionInstance::SetMapListHeight( float NewHeight )
{
	static const float MinMapListHeight = 100.0f;

	MapListHeight = FMath::Max(NewHeight, MinMapListHeight);

	RequestTreeRefresh();
}

FAdvancedCookLaunchExtensionInstance::EMapOption FAdvancedCookLaunchExtensionInstance::GetMapOption() const
{
	return MapOption;
}

void FAdvancedCookLaunchExtensionInstance::SetMapOption( EMapOption NewMapOption )
{
	bool bShow = (NewMapOption == EMapOption::Selected);

	MapOption = NewMapOption;

	if (bShow)
	{
		// restore the cooked maps again, if any
		if (CachedMapsToCook.Num() > 0 && GetProfile()->GetCookedMaps().Num() == 0)
		{
			SetMapsToCook(CachedMapsToCook);
			CachedMapsToCook.Reset();
		}
	}
	else
	{
		// to set the 'cook startup maps only', its necessary to remove all the cooked maps - take a copy of the values to allow it to be restored
		CachedMapsToCook = GetProfile()->GetCookedMaps();
		SetMapsToCook(TArray<FString>());
	}

	OnPropertyChanged();

	MapListView->RefreshMapList();
}




void FAdvancedCookLaunchExtensionInstance::SetCulturesToCook(TArray<FString> CulturesToCook)
{
	GetProfile()->ClearCookedCultures(); 
	for (const FString& Culture : CulturesToCook)
	{
		GetProfile()->AddCookedCulture(Culture);
	}

	OnPropertyChanged();
}

TArray<FString> FAdvancedCookLaunchExtensionInstance::GetCulturesToCook() const
{
	return GetProfile()->GetCookedCultures();
}

float FAdvancedCookLaunchExtensionInstance::GetCultureListHeight() const
{
	return CultureListHeight;
}

void FAdvancedCookLaunchExtensionInstance::SetCultureListHeight( float NewHeight )
{
	static const float MinCultureListHeight = 100.0f;

	CultureListHeight = FMath::Max(NewHeight, MinCultureListHeight);

	RequestTreeRefresh();
}

FAdvancedCookLaunchExtensionInstance::ECultureOption FAdvancedCookLaunchExtensionInstance::GetCultureOption() const
{
	return CultureOption;
}

void FAdvancedCookLaunchExtensionInstance::SetCultureOption( ECultureOption NewCultureOption )
{
	bool bShow = (NewCultureOption == ECultureOption::Custom);

	CultureOption = NewCultureOption;

	if (bShow)
	{
		// restore the cooked cultures again
		SetCulturesToCook(CachedCulturesToCook);
		CachedCulturesToCook.Reset();
	}
	else
	{
		// to set the 'english only', its necessary to remove all the currently selected cultures - take a copy of the values to allow it to be restored
		CachedCulturesToCook = GetProfile()->GetCookedCultures();
		SetCulturesToCook(TArray<FString>{TEXT("en")});
	}

	OnPropertyChanged();

	CultureListView->RefreshCultureList();
}


void FAdvancedCookLaunchExtensionInstance::OnProjectChanged()
{
	if (MapListView.IsValid())
	{
		MapListView->RefreshMapList();
	}
}




TSharedPtr<ProjectLauncher::FLaunchExtensionInstance> FAdvancedCookLaunchExtension::CreateInstanceForProfile( ProjectLauncher::FLaunchExtensionInstance::FArgs& InArgs )
{
	return MakeShared<FAdvancedCookLaunchExtensionInstance>(InArgs);
}

const TCHAR* FAdvancedCookLaunchExtension::GetInternalName() const
{
	return TEXT("AdvancedCook");
}

FText FAdvancedCookLaunchExtension::GetDisplayName() const
{
	return LOCTEXT("ExtensionName", "Advanced Cook Options");
}


#undef LOCTEXT_NAMESPACE
