// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UMGDesignerEditorSubsystem.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Widget.h"
#include "DeviceProfiles/DeviceProfile.h"
#include "DeviceProfiles/DeviceProfileManager.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/TextLocalizationManager.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Navigation/WidgetNavigationSimulation.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Settings/WidgetDesignerSettings.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "WidgetBlueprint.h"
#include "WidgetBlueprintEditor.h"

namespace UE::UMGEditor::Private
{
	FWidgetBlueprintEditor* FindOpenWidgetBlueprintEditor(UWidgetBlueprint* WidgetBlueprint)
	{
		constexpr bool bFocusIfOpen = false;
		return static_cast<FWidgetBlueprintEditor*>(GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->FindEditorForAsset(WidgetBlueprint, bFocusIfOpen));
	}

	UWidget* FindPreviewWidgetForTemplate(FWidgetBlueprintEditor* BlueprintEditor, UWidget* TemplateWidget)
	{
		UUserWidget* PreviewRoot = BlueprintEditor ? BlueprintEditor->GetPreview() : nullptr;
		return PreviewRoot ? PreviewRoot->GetWidgetFromName(TemplateWidget->GetFName()) : nullptr;
	}

	// Designer settings live on the generated class default object, which is saved with the blueprint.
	UUserWidget* GetDesignerDefaultWidget(UWidgetBlueprint* WidgetBlueprint, const TCHAR* FunctionName)
	{
		if (!WidgetBlueprint)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: WidgetBlueprint is required."), FunctionName));
			return nullptr;
		}

		UUserWidget* DefaultWidget = WidgetBlueprint->GeneratedClass ? WidgetBlueprint->GeneratedClass->GetDefaultObject<UUserWidget>() : nullptr;
		if (!DefaultWidget)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: '%s' has no generated class. Compile it first."), FunctionName, *WidgetBlueprint->GetName()));
		}
		return DefaultWidget;
	}

	bool ValidateDesignerFlagWidget(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget, const TCHAR* FunctionName)
	{
		if (!WidgetBlueprint || !Widget)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: WidgetBlueprint and Widget are required."), FunctionName));
			return false;
		}

		if (!WidgetBlueprint->WidgetTree || WidgetBlueprint->WidgetTree->FindWidget(Widget->GetFName()) != Widget)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: Widget does not belong to WidgetBlueprint."), FunctionName));
			return false;
		}
		return true;
	}

	const TCHAR* const DesignerConfigSection = TEXT("UMGEditor.Designer");

	/** Until a common screen size is chosen, the preview screen uses the default preview resolution. */
	bool IsCommonResolutionSelected()
	{
		bool bCommonResolutionSelected = false;
		GConfig->GetBool(DesignerConfigSection, TEXT("bCommonResolutionSelected"), bCommonResolutionSelected, GEditorPerProjectIni);
		return bCommonResolutionSelected;
	}

	FString MakeAspectRatio(int32 Width, int32 Height)
	{
		const int32 GCD = FMath::GreatestCommonDivisor(Width, Height);
		return FString::Printf(TEXT("%d:%d"), Width / GCD, Height / GCD);
	}

	/** The preview screen keys of the per-project user settings. */
	struct FDesignerPreviewScreenConfig
	{
		int32 Width = 0;
		int32 Height = 0;
		FString AspectRatio;
		bool bIsPortrait = false;
		FString DeviceProfile;
		float ScaleFactor = 1.0f;
		bool bCanSwapAspectRatio = false;

		/** The chosen screen size before the device's content scale factor, which a swap of orientation starts from. */
		int32 ResolutionWidth = 0;
		int32 ResolutionHeight = 0;

		static FDesignerPreviewScreenConfig Load()
		{
			FDesignerPreviewScreenConfig Config;
			GConfig->GetInt(DesignerConfigSection, TEXT("PreviewWidth"), Config.Width, GEditorPerProjectIni);
			GConfig->GetInt(DesignerConfigSection, TEXT("PreviewHeight"), Config.Height, GEditorPerProjectIni);
			GConfig->GetString(DesignerConfigSection, TEXT("PreviewAspectRatio"), Config.AspectRatio, GEditorPerProjectIni);
			GConfig->GetBool(DesignerConfigSection, TEXT("bIsInPortraitMode"), Config.bIsPortrait, GEditorPerProjectIni);
			GConfig->GetString(DesignerConfigSection, TEXT("ProfileName"), Config.DeviceProfile, GEditorPerProjectIni);
			GConfig->GetFloat(DesignerConfigSection, TEXT("ScaleFactor"), Config.ScaleFactor, GEditorPerProjectIni);
			GConfig->GetBool(DesignerConfigSection, TEXT("bCanPreviewSwapAspectRatio"), Config.bCanSwapAspectRatio, GEditorPerProjectIni);
			if (!GConfig->GetInt(DesignerConfigSection, TEXT("ResolutionWidth"), Config.ResolutionWidth, GEditorPerProjectIni)
				|| !GConfig->GetInt(DesignerConfigSection, TEXT("ResolutionHeight"), Config.ResolutionHeight, GEditorPerProjectIni))
			{
				Config.ResolutionWidth = Config.Width;
				Config.ResolutionHeight = Config.Height;
			}
			return Config;
		}

		void Save() const
		{
			GConfig->SetInt(DesignerConfigSection, TEXT("PreviewWidth"), Width, GEditorPerProjectIni);
			GConfig->SetInt(DesignerConfigSection, TEXT("PreviewHeight"), Height, GEditorPerProjectIni);
			GConfig->SetString(DesignerConfigSection, TEXT("PreviewAspectRatio"), *AspectRatio, GEditorPerProjectIni);
			GConfig->SetBool(DesignerConfigSection, TEXT("bIsInPortraitMode"), bIsPortrait, GEditorPerProjectIni);
			GConfig->SetString(DesignerConfigSection, TEXT("ProfileName"), *DeviceProfile, GEditorPerProjectIni);
			GConfig->SetFloat(DesignerConfigSection, TEXT("ScaleFactor"), ScaleFactor, GEditorPerProjectIni);
			GConfig->SetBool(DesignerConfigSection, TEXT("bCanPreviewSwapAspectRatio"), bCanSwapAspectRatio, GEditorPerProjectIni);
			GConfig->SetInt(DesignerConfigSection, TEXT("ResolutionWidth"), ResolutionWidth, GEditorPerProjectIni);
			GConfig->SetInt(DesignerConfigSection, TEXT("ResolutionHeight"), ResolutionHeight, GEditorPerProjectIni);
		}

		bool CanFlipSafeZones() const
		{
			return Width > Height && !DeviceProfile.IsEmpty();
		}

		void SetToDefaultResolution()
		{
			const FUintVector2 DefaultPreviewResolution = GetDefault<UWidgetDesignerSettings>()->DefaultPreviewResolution;
			Width = FMath::Max<int32>(DefaultPreviewResolution.X, 1);
			Height = FMath::Max<int32>(DefaultPreviewResolution.Y, 1);
			ResolutionWidth = Width;
			ResolutionHeight = Height;
			AspectRatio = MakeAspectRatio(Width, Height);
		}
	};

	/** The screen a designer opens with: the saved screen, or the current default preview resolution until a common screen size is chosen. */
	FDesignerPreviewScreenConfig LoadStartupScreen()
	{
		FDesignerPreviewScreenConfig Screen = FDesignerPreviewScreenConfig::Load();
		if (!IsCommonResolutionSelected() || Screen.Width <= 0 || Screen.Height <= 0)
		{
			Screen.SetToDefaultResolution();
		}
		else if (Screen.AspectRatio.IsEmpty())
		{
			Screen.AspectRatio = MakeAspectRatio(Screen.Width, Screen.Height);
		}
		return Screen;
	}

	/** The preview screen of one open designer. Its size follows the designer's resize handle, which is not saved. */
	struct FOpenDesignerPreviewScreen
	{
		const SDesignerView* Designer = nullptr;
		FDesignerPreviewScreenConfig Screen;
		bool bSafeZonesFlipped = false;
		bool bDeviceSafeZoneHidden = false;

		/** The screen as the designer shows it. Saving and orientation swaps keep the hidden device. */
		FDesignerPreviewScreenConfig GetShownScreen() const
		{
			FDesignerPreviewScreenConfig Shown = Screen;
			if (bDeviceSafeZoneHidden)
			{
				Shown.DeviceProfile.Reset();
			}
			return Shown;
		}
	};

	FUMGDesignerPreviewScreen MakePreviewScreen(const FDesignerPreviewScreenConfig& Screen, bool bSafeZonesFlipped)
	{
		FUMGDesignerPreviewScreen Result;
		Result.Width = Screen.Width;
		Result.Height = Screen.Height;
		Result.AspectRatio = Screen.AspectRatio;
		Result.DeviceProfile = Screen.DeviceProfile;
		Result.ScaleFactor = Screen.ScaleFactor;
		Result.bIsPortrait = Screen.bIsPortrait;
		Result.bCanSwapOrientation = Screen.bCanSwapAspectRatio;
		Result.bCanFlipSafeZones = Screen.CanFlipSafeZones();
		Result.bSafeZonesFlipped = bSafeZonesFlipped;
		return Result;
	}

	/** Sends a designer's safe zone to Slate, which the SafeZone widgets of the designer preview use. */
	void BroadcastSafeZone(const FDesignerPreviewScreenConfig& Screen, bool bSafeZonesFlipped)
	{
		if (!FSlateApplication::IsInitialized())
		{
			return;
		}

		const FVector2D ScreenSize(Screen.Width, Screen.Height);
		FMargin SafeZone;
		if (!Screen.DeviceProfile.IsEmpty())
		{
			TArray<FVector2D> UnsafeZoneStarts;
			TArray<FVector2D> UnsafeZoneDimensions;
			FString DeviceProfile = Screen.DeviceProfile;
			ULevelEditorPlaySettings* PlaySettings = GetMutableDefault<ULevelEditorPlaySettings>();
			SafeZone = bSafeZonesFlipped
				? PlaySettings->FlipCustomUnsafeZones(UnsafeZoneStarts, UnsafeZoneDimensions, DeviceProfile, ScreenSize)
				: PlaySettings->CalculateCustomUnsafeZones(UnsafeZoneStarts, UnsafeZoneDimensions, DeviceProfile, ScreenSize);
		}
		else
		{
			FSlateApplication::Get().ResetCustomSafeZone();
			FSlateApplication::Get().GetSafeZoneSize(SafeZone, FVector2f(Screen.Width, Screen.Height));
		}

		FMargin SafeZoneRatio = SafeZone;
		SafeZoneRatio.Left /= (Screen.Width / 2.0f);
		SafeZoneRatio.Right /= (Screen.Width / 2.0f);
		SafeZoneRatio.Bottom /= (Screen.Height / 2.0f);
		SafeZoneRatio.Top /= (Screen.Height / 2.0f);
		FSlateApplication::Get().OnDebugSafeZoneChanged.Broadcast(SafeZoneRatio, true);
	}

	/** The screen sizes of the designer toolbar's Screen Size menu, in menu order. */
	TArray<const FPlayScreenResolution*> GetCommonScreenResolutions()
	{
		const ULevelEditorPlaySettings* PlaySettings = GetDefault<ULevelEditorPlaySettings>();
		TArray<const FPlayScreenResolution*> Result;
		for (const TArray<FPlayScreenResolution>* Group : { &PlaySettings->PhoneScreenResolutions, &PlaySettings->TabletScreenResolutions,
			&PlaySettings->LaptopScreenResolutions, &PlaySettings->MonitorScreenResolutions, &PlaySettings->TelevisionScreenResolutions })
		{
			for (const FPlayScreenResolution& Resolution : *Group)
			{
				Result.Add(&Resolution);
			}
		}
		return Result;
	}
} // namespace UE::UMGEditor::Private

UUMGDesignerEditorSubsystem* UUMGDesignerEditorSubsystem::Get()
{
	return GEditor ? GEditor->GetEditorSubsystem<UUMGDesignerEditorSubsystem>() : nullptr;
}

UObject* UUMGDesignerEditorSubsystem::ResolveToolDispatchTarget() const
{
	return Get();
}

// ============================================================================
// Design Size
// ============================================================================

EDesignPreviewSizeMode UUMGDesignerEditorSubsystem::GetDesignSizeMode(UWidgetBlueprint* WidgetBlueprint)
{
	const UUserWidget* DefaultWidget = UE::UMGEditor::Private::GetDesignerDefaultWidget(WidgetBlueprint, TEXT("GetDesignSizeMode"));
	return DefaultWidget ? DefaultWidget->DesignSizeMode : EDesignPreviewSizeMode::FillScreen;
}

void UUMGDesignerEditorSubsystem::SetDesignSizeMode(UWidgetBlueprint* WidgetBlueprint, EDesignPreviewSizeMode SizeMode)
{
	if (UUserWidget* DefaultWidget = UE::UMGEditor::Private::GetDesignerDefaultWidget(WidgetBlueprint, TEXT("SetDesignSizeMode")))
	{
		DefaultWidget->DesignSizeMode = SizeMode;
		FBlueprintEditorUtils::MarkBlueprintAsModified(WidgetBlueprint);
	}
}

FVector2D UUMGDesignerEditorSubsystem::GetDesignTimeSize(UWidgetBlueprint* WidgetBlueprint)
{
	const UUserWidget* DefaultWidget = UE::UMGEditor::Private::GetDesignerDefaultWidget(WidgetBlueprint, TEXT("GetDesignTimeSize"));
	return DefaultWidget ? DefaultWidget->DesignTimeSize : FVector2D::ZeroVector;
}

void UUMGDesignerEditorSubsystem::SetDesignTimeSize(UWidgetBlueprint* WidgetBlueprint, FVector2D Size)
{
	UUserWidget* DefaultWidget = UE::UMGEditor::Private::GetDesignerDefaultWidget(WidgetBlueprint, TEXT("SetDesignTimeSize"));
	if (!DefaultWidget)
	{
		return;
	}

	if (Size.X < 0.0 || Size.Y < 0.0)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetDesignTimeSize: Size (%g, %g) cannot be negative."), Size.X, Size.Y));
		return;
	}

	DefaultWidget->DesignTimeSize = Size;
	FBlueprintEditorUtils::MarkBlueprintAsModified(WidgetBlueprint);
}

// ============================================================================
// Hide and Lock
// ============================================================================

bool UUMGDesignerEditorSubsystem::IsWidgetHiddenInDesigner(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget)
{
	return UE::UMGEditor::Private::ValidateDesignerFlagWidget(WidgetBlueprint, Widget, TEXT("IsWidgetHiddenInDesigner")) && Widget->bHiddenInDesigner;
}

void UUMGDesignerEditorSubsystem::SetWidgetHiddenInDesigner(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget, bool bHidden)
{
	using namespace UE::UMGEditor::Private;

	if (!ValidateDesignerFlagWidget(WidgetBlueprint, Widget, TEXT("SetWidgetHiddenInDesigner")))
	{
		return;
	}

	Widget->bHiddenInDesigner = bHidden;
	if (UWidget* PreviewWidget = FindPreviewWidgetForTemplate(FindOpenWidgetBlueprintEditor(WidgetBlueprint), Widget))
	{
		PreviewWidget->bHiddenInDesigner = bHidden;
	}
}

bool UUMGDesignerEditorSubsystem::IsWidgetLockedInDesigner(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget)
{
	return UE::UMGEditor::Private::ValidateDesignerFlagWidget(WidgetBlueprint, Widget, TEXT("IsWidgetLockedInDesigner")) && Widget->IsLockedInDesigner();
}

void UUMGDesignerEditorSubsystem::SetWidgetLockedInDesigner(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget, bool bLocked, bool bIncludeChildren)
{
	using namespace UE::UMGEditor::Private;

	if (!ValidateDesignerFlagWidget(WidgetBlueprint, Widget, TEXT("SetWidgetLockedInDesigner")))
	{
		return;
	}

	FWidgetBlueprintEditor* BlueprintEditor = FindOpenWidgetBlueprintEditor(WidgetBlueprint);
	auto SetLocked = [BlueprintEditor, bLocked](UWidget* TemplateWidget)
	{
		TemplateWidget->SetLockedInDesigner(bLocked);
		if (UWidget* PreviewWidget = FindPreviewWidgetForTemplate(BlueprintEditor, TemplateWidget))
		{
			PreviewWidget->SetLockedInDesigner(bLocked);
		}
	};

	SetLocked(Widget);
	if (bIncludeChildren)
	{
		UWidgetTree::ForWidgetAndChildren(Widget, SetLocked);
	}
}

// ============================================================================
// Preview Screen
// ============================================================================

FUMGDesignerPreviewScreen UUMGDesignerEditorSubsystem::GetDesignerPreviewScreen(UWidgetBlueprint* WidgetBlueprint)
{
	using namespace UE::UMGEditor::Private;

	if (!WidgetBlueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("GetDesignerPreviewScreen: WidgetBlueprint is required."));
		return FUMGDesignerPreviewScreen();
	}

	if (const TSharedRef<FOpenDesignerPreviewScreen>* Open = OpenDesignerPreviewScreens.Find(WidgetBlueprint))
	{
		return MakePreviewScreen((*Open)->GetShownScreen(), (*Open)->bSafeZonesFlipped);
	}
	return MakePreviewScreen(LoadStartupScreen(), false);
}

TArray<FString> UUMGDesignerEditorSubsystem::GetDesignerPreviewScreenSizes()
{
	TArray<FString> Result;
	for (const FPlayScreenResolution* Resolution : UE::UMGEditor::Private::GetCommonScreenResolutions())
	{
		Result.Add(Resolution->Description);
	}
	return Result;
}

bool UUMGDesignerEditorSubsystem::SetDesignerPreviewScreenSize(UWidgetBlueprint* WidgetBlueprint, const FString& ScreenSize)
{
	if (!UE::UMGEditor::Private::GetDesignerDefaultWidget(WidgetBlueprint, TEXT("SetDesignerPreviewScreenSize")))
	{
		return false;
	}

	const TArray<const FPlayScreenResolution*> Resolutions = UE::UMGEditor::Private::GetCommonScreenResolutions();
	const FPlayScreenResolution* const* Found = Resolutions.FindByPredicate([&ScreenSize](const FPlayScreenResolution* Resolution)
	{
		return Resolution->Description.Equals(ScreenSize, ESearchCase::IgnoreCase)
			|| (!Resolution->ProfileName.IsEmpty() && Resolution->ProfileName.Equals(ScreenSize, ESearchCase::IgnoreCase));
	});
	if (!Found)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetDesignerPreviewScreenSize: '%s' is not a screen size of the designer's Screen Size menu. Call GetDesignerPreviewScreenSizes for the list."), *ScreenSize));
		return false;
	}

	SetDesignerPreviewScreenResolution(WidgetBlueprint, **Found);
	return true;
}

void UUMGDesignerEditorSubsystem::SetDesignerPreviewScreenResolution(TNotNull<UWidgetBlueprint*> WidgetBlueprint, const FPlayScreenResolution& Resolution)
{
	using namespace UE::UMGEditor::Private;

	UWidgetBlueprint* Blueprint = WidgetBlueprint;
	const TSharedRef<FOpenDesignerPreviewScreen>* Open = OpenDesignerPreviewScreens.Find(Blueprint);
	FDesignerPreviewScreenConfig Screen = Open ? (*Open)->Screen : LoadStartupScreen();
	Screen.bCanSwapAspectRatio = Resolution.bCanSwapAspectRatio;
	Screen.ResolutionWidth = Resolution.Width;
	Screen.ResolutionHeight = Resolution.Height;

	// Most screen sizes (tablets, phones, TVs) are stored in one orientation, so a screen size that can swap keeps the current one.
	if (Screen.bCanSwapAspectRatio && Screen.bIsPortrait != (Resolution.Width < Resolution.Height))
	{
		Screen.Width = Resolution.LogicalHeight;
		Screen.Height = Resolution.LogicalWidth;
	}
	else
	{
		Screen.Width = Resolution.LogicalWidth;
		Screen.Height = Resolution.LogicalHeight;
	}
	Screen.bIsPortrait = Screen.Width < Screen.Height;
	Screen.AspectRatio = Resolution.AspectRatio;
	Screen.DeviceProfile = Resolution.ProfileName;
	Screen.ScaleFactor = Resolution.ScaleFactor;
	Screen.Save();
	GConfig->SetBool(DesignerConfigSection, TEXT("bCommonResolutionSelected"), true, GEditorPerProjectIni);
	if (Open)
	{
		(*Open)->Screen = Screen;
		(*Open)->bSafeZonesFlipped = false;
		(*Open)->bDeviceSafeZoneHidden = false;
		BroadcastSafeZone(Screen, false);
	}

	if (UUserWidget* DefaultWidget = WidgetBlueprint->GeneratedClass ? WidgetBlueprint->GeneratedClass->GetDefaultObject<UUserWidget>() : nullptr)
	{
		// A screen size has no effect on the Custom and Desired size modes, so choosing one switches to the mode that shows it.
		if (DefaultWidget->DesignSizeMode == EDesignPreviewSizeMode::Custom)
		{
			SetDesignSizeMode(WidgetBlueprint, EDesignPreviewSizeMode::CustomOnScreen);
		}
		else if (DefaultWidget->DesignSizeMode == EDesignPreviewSizeMode::Desired)
		{
			SetDesignSizeMode(WidgetBlueprint, EDesignPreviewSizeMode::DesiredOnScreen);
		}
		else
		{
			FBlueprintEditorUtils::MarkBlueprintAsModified(WidgetBlueprint);
		}
	}

	OnDesignerPreviewScreenChanged.Broadcast(WidgetBlueprint, EUMGDesignerPreviewScreenChange::Screen);
}

bool UUMGDesignerEditorSubsystem::SwapDesignerPreviewOrientation(UWidgetBlueprint* WidgetBlueprint)
{
	using namespace UE::UMGEditor::Private;

	if (!WidgetBlueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("SwapDesignerPreviewOrientation: WidgetBlueprint is required."));
		return false;
	}

	const TSharedRef<FOpenDesignerPreviewScreen>* Open = OpenDesignerPreviewScreens.Find(WidgetBlueprint);
	FDesignerPreviewScreenConfig Screen = Open ? (*Open)->Screen : LoadStartupScreen();
	if (!Screen.bCanSwapAspectRatio)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("SwapDesignerPreviewOrientation: The current screen size cannot switch between landscape and portrait."));
		return false;
	}

	// The screen size in its stored orientation (portrait for tablets and phones, landscape for monitors, laptops and TVs) switches to the other one.
	if ((Screen.ResolutionWidth < Screen.ResolutionHeight) == (Screen.Width < Screen.Height))
	{
		Screen.Width = Screen.ResolutionHeight;
		Screen.Height = Screen.ResolutionWidth;
	}
	else
	{
		Screen.Width = Screen.ResolutionWidth;
		Screen.Height = Screen.ResolutionHeight;
	}

	if (const UDeviceProfile* DeviceProfile = UDeviceProfileManager::Get().FindProfile(Screen.DeviceProfile, false))
	{
		float UnusedScaleFactor = 1.0f;
		GetMutableDefault<ULevelEditorPlaySettings>()->RescaleForMobilePreview(DeviceProfile, Screen.Width, Screen.Height, UnusedScaleFactor);
	}
	Screen.bIsPortrait = Screen.Height > Screen.Width;
	Screen.Save();
	if (Open)
	{
		(*Open)->Screen = Screen;
		(*Open)->bSafeZonesFlipped = false;
		BroadcastSafeZone((*Open)->GetShownScreen(), false);
	}
	OnDesignerPreviewScreenChanged.Broadcast(WidgetBlueprint, EUMGDesignerPreviewScreenChange::Screen);
	return true;
}

bool UUMGDesignerEditorSubsystem::FlipDesignerPreviewSafeZones(UWidgetBlueprint* WidgetBlueprint)
{
	using namespace UE::UMGEditor::Private;

	if (!WidgetBlueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("FlipDesignerPreviewSafeZones: WidgetBlueprint is required."));
		return false;
	}

	const TSharedRef<FOpenDesignerPreviewScreen>* Open = OpenDesignerPreviewScreens.Find(WidgetBlueprint);
	if (!Open)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("FlipDesignerPreviewSafeZones: Open '%s' in the widget editor first. Safe zone flips are not saved."), *WidgetBlueprint->GetName()));
		return false;
	}

	const FDesignerPreviewScreenConfig Shown = (*Open)->GetShownScreen();
	if (!Shown.CanFlipSafeZones())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("FlipDesignerPreviewSafeZones: Safe zones can be flipped only for a landscape screen size with a device profile."));
		return false;
	}

	(*Open)->bSafeZonesFlipped = !(*Open)->bSafeZonesFlipped;
	BroadcastSafeZone(Shown, (*Open)->bSafeZonesFlipped);
	OnDesignerPreviewScreenChanged.Broadcast(WidgetBlueprint, EUMGDesignerPreviewScreenChange::SafeZones);
	return true;
}

bool UUMGDesignerEditorSubsystem::IsDesignerPreviewScreenResolution(TNotNull<UWidgetBlueprint*> WidgetBlueprint, const FPlayScreenResolution& Resolution) const
{
	using namespace UE::UMGEditor::Private;

	UWidgetBlueprint* Blueprint = WidgetBlueprint;
	const TSharedRef<FOpenDesignerPreviewScreen>* Open = OpenDesignerPreviewScreens.Find(Blueprint);
	const FDesignerPreviewScreenConfig Screen = Open ? (*Open)->GetShownScreen() : LoadStartupScreen();
	const bool bScreenIsLandscape = Screen.Width > Screen.Height;

	int32 TestWidth = Resolution.Width;
	int32 TestHeight = Resolution.Height;
	if (Resolution.bCanSwapAspectRatio && bScreenIsLandscape)
	{
		TestWidth = Resolution.Height;
		TestHeight = Resolution.Width;
	}

	const bool bSizeMatches = (TestWidth == Screen.ResolutionWidth && TestHeight == Screen.ResolutionHeight)
		|| (((Screen.bCanSwapAspectRatio && bScreenIsLandscape) || Resolution.bCanSwapAspectRatio) && TestHeight == Screen.ResolutionWidth && TestWidth == Screen.ResolutionHeight);

	// Screen sizes with a device profile also need the same profile, which sets their content scale factor.
	if (!Screen.DeviceProfile.IsEmpty() || !Resolution.ProfileName.IsEmpty())
	{
		return Resolution.ProfileName.Equals(Screen.DeviceProfile) && bSizeMatches;
	}
	return bSizeMatches;
}

FUMGDesignerPreviewScreen UUMGDesignerEditorSubsystem::OpenDesignerPreviewScreen(TNotNull<UWidgetBlueprint*> WidgetBlueprint, const SDesignerView& Designer)
{
	using namespace UE::UMGEditor::Private;

	TSharedRef<FOpenDesignerPreviewScreen> Open = MakeShared<FOpenDesignerPreviewScreen>();
	Open->Designer = &Designer;
	Open->Screen = LoadStartupScreen();
	// Widget thumbnails and preview exports read the screen size from the saved settings.
	Open->Screen.Save();
	BroadcastSafeZone(Open->Screen, false);

	UWidgetBlueprint* Blueprint = WidgetBlueprint;
	OpenDesignerPreviewScreens.Add(Blueprint, Open);
	return MakePreviewScreen(Open->Screen, false);
}

void UUMGDesignerEditorSubsystem::CloseDesignerPreviewScreen(const SDesignerView& Designer)
{
	for (auto It = OpenDesignerPreviewScreens.CreateIterator(); It; ++It)
	{
		if (It.Value()->Designer == &Designer)
		{
			It.RemoveCurrent();
		}
	}
}

void UUMGDesignerEditorSubsystem::SetDesignerPreviewAreaSize(TNotNull<UWidgetBlueprint*> WidgetBlueprint, int32 Width, int32 Height)
{
	using namespace UE::UMGEditor::Private;

	UWidgetBlueprint* Blueprint = WidgetBlueprint;
	if (const TSharedRef<FOpenDesignerPreviewScreen>* Open = OpenDesignerPreviewScreens.Find(Blueprint))
	{
		(*Open)->Screen.Width = Width;
		(*Open)->Screen.Height = Height;
		(*Open)->Screen.AspectRatio = MakeAspectRatio(Width, Height);
	}
}

void UUMGDesignerEditorSubsystem::HideDesignerPreviewDeviceSafeZone(TNotNull<UWidgetBlueprint*> WidgetBlueprint)
{
	using namespace UE::UMGEditor::Private;

	UWidgetBlueprint* Blueprint = WidgetBlueprint;
	if (const TSharedRef<FOpenDesignerPreviewScreen>* Open = OpenDesignerPreviewScreens.Find(Blueprint))
	{
		(*Open)->bDeviceSafeZoneHidden = true;
	}
}

// ============================================================================
// Localization Preview
// ============================================================================

TArray<FString> UUMGDesignerEditorSubsystem::GetLocalizationPreviewLanguages()
{
	const TArray<FString> LocalizedCultureNames = FTextLocalizationManager::Get().GetLocalizedCultureNames(ELocalizationLoadFlags::Game);

	TArray<FString> Result;
	for (const FCultureRef& GameCulture : FInternationalization::Get().GetAvailableCultures(LocalizedCultureNames, false))
	{
		Result.Add(GameCulture->GetName());
	}
	return Result;
}

FString UUMGDesignerEditorSubsystem::GetLocalizationPreviewLanguage()
{
	return FTextLocalizationManager::Get().GetConfiguredGameLocalizationPreviewLanguage();
}

bool UUMGDesignerEditorSubsystem::IsLocalizationPreviewEnabled()
{
	return FTextLocalizationManager::Get().IsGameLocalizationPreviewEnabled();
}

void UUMGDesignerEditorSubsystem::SetLocalizationPreviewLanguage(const FString& Culture)
{
	if (!Culture.IsEmpty())
	{
		const TArray<FString> AvailableCultures = GetLocalizationPreviewLanguages();
		if (!AvailableCultures.Contains(Culture))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetLocalizationPreviewLanguage: '%s' is not a culture the game is localized into. Available cultures: %s"),
				*Culture, *FString::Join(AvailableCultures, TEXT(", "))));
			return;
		}
	}

	FTextLocalizationManager::Get().ConfigureGameLocalizationPreviewLanguage(Culture);
	FTextLocalizationManager::Get().EnableGameLocalizationPreview();
}

void UUMGDesignerEditorSubsystem::SetLocalizationPreviewEnabled(bool bEnabled)
{
	if (bEnabled)
	{
		FTextLocalizationManager::Get().EnableGameLocalizationPreview();
	}
	else
	{
		FTextLocalizationManager::Get().DisableGameLocalizationPreview();
	}
}

// ============================================================================
// Navigation Simulation
// ============================================================================

TArray<FUMGNavigationSimulationResult> UUMGDesignerEditorSubsystem::SimulateNavigation(UWidgetBlueprint* WidgetBlueprint, int32 UserIndex, EUMGNavigationSimulationGenesis Genesis, EUINavigation Direction)
{
	TArray<FUMGNavigationSimulationResult> Result;
	if (!WidgetBlueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("SimulateNavigation: WidgetBlueprint is required."));
		return Result;
	}

	if (!WidgetBlueprint->GeneratedClass)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SimulateNavigation: '%s' has no generated class. Compile it first."), *WidgetBlueprint->GetName()));
		return Result;
	}

	if (UserIndex < 0)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SimulateNavigation: UserIndex %d cannot be negative."), UserIndex));
		return Result;
	}

	if (Direction == EUINavigation::Num)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("SimulateNavigation: Direction must be a navigation direction or Invalid."));
		return Result;
	}

	if (!FApp::CanEverRender())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("SimulateNavigation: Navigation simulation needs an editor that renders."));
		return Result;
	}

	FWidgetBlueprintEditor* BlueprintEditor = UE::UMGEditor::Private::FindOpenWidgetBlueprintEditor(WidgetBlueprint);
	UUserWidget* Preview = BlueprintEditor ? BlueprintEditor->GetPreview() : nullptr;
	if (!Preview)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SimulateNavigation: Open '%s' in the widget editor first. The simulation runs on the designer preview."), *WidgetBlueprint->GetName()));
		return Result;
	}

	// Destinations come from the geometry of the designer's last paint, which a preview that was never painted does not have.
	const TSharedPtr<SWidget> PreviewSlateWidget = Preview->GetCachedWidget();
	if (!PreviewSlateWidget.IsValid() || PreviewSlateWidget->GetCachedGeometry().GetLocalSize().IsNearlyZero())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SimulateNavigation: The designer has not laid out the preview of '%s' yet. Try again on a later frame."), *WidgetBlueprint->GetName()));
		return Result;
	}

	ENavigationGenesis SlateGenesis = ENavigationGenesis::Controller;
	switch (Genesis)
	{
	case EUMGNavigationSimulationGenesis::Keyboard:
		SlateGenesis = ENavigationGenesis::Keyboard;
		break;
	case EUMGNavigationSimulationGenesis::User:
		SlateGenesis = ENavigationGenesis::User;
		break;
	default:
		break;
	}

	const TOptional<EUINavigation> SimulatedDirection = Direction == EUINavigation::Invalid ? TOptional<EUINavigation>() : TOptional<EUINavigation>(Direction);
	const TArray<FSlateNavigationEventSimulator::FSimulationResult> Simulations = UE::UMGEditor::Private::SimulateDesignerNavigation(PreviewSlateWidget.ToSharedRef(), UserIndex, SlateGenesis, SimulatedDirection);

	auto GetBlueprintWidgetName = [Preview](const TSharedPtr<SWidget>& SlateWidget)
	{
		const UWidget* Widget = SlateWidget.IsValid() ? Preview->GetWidgetHandle(SlateWidget.ToSharedRef()) : nullptr;
		return Widget ? Widget->GetFName() : FName();
	};

	for (const FSlateNavigationEventSimulator::FSimulationResult& Simulation : Simulations)
	{
		const TSharedPtr<SWidget> SourceSlateWidget = Simulation.NavigationSource.IsValid() ? TSharedPtr<SWidget>(Simulation.NavigationSource.GetLastWidget()) : TSharedPtr<SWidget>();
		const TSharedPtr<SWidget> DestinationSlateWidget = Simulation.NavigationDestination.IsValid() ? TSharedPtr<SWidget>(Simulation.NavigationDestination.GetLastWidget()) : Simulation.FocusedWidgetPath;

		FUMGNavigationSimulationResult& Entry = Result.AddDefaulted_GetRef();
		Entry.SourceWidget = GetBlueprintWidgetName(SourceSlateWidget);
		Entry.SourceSlateWidget = SourceSlateWidget.IsValid() ? SourceSlateWidget->ToString() : FString();
		Entry.Direction = Simulation.NavigationType;
		Entry.DestinationWidget = GetBlueprintWidgetName(DestinationSlateWidget);
		Entry.DestinationSlateWidget = DestinationSlateWidget.IsValid() ? DestinationSlateWidget->ToString() : FString();
		Entry.bIsHandled = Simulation.IsHandled();
		Entry.bIsDynamic = Simulation.bIsDynamic;
		Entry.RoutedReason = FSlateNavigationEventSimulator::ToText(Simulation.RoutedReason).ToString();
	}
	return Result;
}
