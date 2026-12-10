// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Blueprint/UserWidget.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "EditorSubsystem.h"
#include "Math/Vector2D.h"
#include "Misc/NotNull.h"
#include "Templates/SharedPointer.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "Types/SlateEnums.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectKey.h"

#include "UMGDesignerEditorSubsystem.generated.h"

#define UE_API UMGEDITOR_API

class SDesignerView;
class UWidget;
class UWidgetBlueprint;
struct FPlayScreenResolution;

namespace UE::UMGEditor::Private
{
	struct FOpenDesignerPreviewScreen;
}

/** What changed on the preview screen of a designer. Sent by OnDesignerPreviewScreenChanged. */
enum class EUMGDesignerPreviewScreenChange : uint8
{
	/** The screen size, orientation or device, so the designer recreates its preview. */
	Screen,

	/** Only the flip of the device's safe zones, so the designer keeps its preview and its size. */
	SafeZones,
};

/** The input that generates a simulated navigation. Mirrors ENavigationGenesis. */
UENUM(meta = (PythonType))
enum class EUMGNavigationSimulationGenesis : uint8
{
	/** Navigation from the keyboard. */
	Keyboard,

	/** Navigation from a gamepad. */
	Controller,

	/** Navigation requested by code or by widgets. */
	User,
};

/** One simulated navigation from a widget that can take focus. Returned by SimulateNavigation. */
USTRUCT(BlueprintType, MinimalAPI)
struct FUMGNavigationSimulationResult
{
	GENERATED_BODY()

	/** The blueprint widget the navigation starts from, or None when the focusable Slate widget belongs to no widget of the blueprint. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	FName SourceWidget;

	/** The Slate widget the navigation starts from, with its source location. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	FString SourceSlateWidget;

	/** The simulated direction. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	EUINavigation Direction = EUINavigation::Invalid;

	/** The blueprint widget that receives focus, or None when no widget of the blueprint does. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	FName DestinationWidget;

	/** The Slate widget that receives focus, or empty when the navigation finds none. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	FString DestinationSlateWidget;

	/** True if the navigation is handled, even when no widget receives focus. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	bool bIsHandled = false;

	/** True if the result depends on a callback that runs only in game, so the simulation cannot predict it. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	bool bIsDynamic = false;

	/** Why the widget that routed the navigation was chosen, e.g. "Boundary Rule". */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	FString RoutedReason;
};

/** The preview screen of a widget blueprint's designer, as its toolbar shows it. Returned by GetDesignerPreviewScreen. */
USTRUCT(BlueprintType, MinimalAPI)
struct FUMGDesignerPreviewScreen
{
	GENERATED_BODY()

	/** Preview screen width in slate units. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	int32 Width = 0;

	/** Preview screen height in slate units. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	int32 Height = 0;

	/** The aspect ratio the designer shows next to the size, e.g. "16:9". */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	FString AspectRatio;

	/** The device profile of the chosen screen size, or empty for a screen size without one or while the designer shows the debug safe zone instead. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	FString DeviceProfile;

	/** The content scale factor of the device profile, which the designer shows next to the size. 1 for a screen size without one. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	float ScaleFactor = 1.0f;

	/** True if the preview screen is taller than it is wide. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	bool bIsPortrait = false;

	/** True if the orientation can be swapped (the toolbar's orientation button is enabled). */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	bool bCanSwapOrientation = false;

	/** True if the safe zones can be flipped, which needs a device profile and a landscape screen. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	bool bCanFlipSafeZones = false;

	/** True if the device's safe zones are flipped. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	bool bSafeZonesFlipped = false;
};

/**
 * Drives the UMG widget designer: the toolbar's design size, screen size, orientation, safe zones and localization
 * preview, the Hierarchy's hide and lock flags, and the Navigation Simulation tab.
 * Load this when changing how a Widget Blueprint is shown or tested in the designer.
 * Widget Blueprint authoring lives in WidgetBlueprintEditorSubsystem.
 */
UCLASS(MinimalAPI)
class UUMGDesignerEditorSubsystem : public UEditorSubsystem, public IToolsetProvider
{
	GENERATED_BODY()

public:
	/** The editor subsystem, or null when there is no editor. */
	static UE_API UUMGDesignerEditorSubsystem* Get();

	// ---- Design Size ----

	/**
	 * Returns how the designer sizes the widget preview (the Fill Screen menu in the designer toolbar).
	 * @param WidgetBlueprint The widget blueprint to query.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "UMG|Designer")
	UE_API EDesignPreviewSizeMode GetDesignSizeMode(UWidgetBlueprint* WidgetBlueprint);

	/**
	 * Sets how the designer sizes the widget preview. The value is saved with the blueprint.
	 * @param WidgetBlueprint The widget blueprint to modify.
	 * @param SizeMode Custom and CustomOnScreen use the design time size, Desired and DesiredOnScreen use the widget's desired size.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Designer")
	UE_API void SetDesignSizeMode(UWidgetBlueprint* WidgetBlueprint, EDesignPreviewSizeMode SizeMode);

	/**
	 * Returns the design time size the designer uses in the Custom and CustomOnScreen size modes.
	 * @param WidgetBlueprint The widget blueprint to query.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "UMG|Designer")
	UE_API FVector2D GetDesignTimeSize(UWidgetBlueprint* WidgetBlueprint);

	/**
	 * Sets the design time size the designer uses in the Custom and CustomOnScreen size modes. The value is saved with the blueprint.
	 * @param WidgetBlueprint The widget blueprint to modify.
	 * @param Size Width and height in slate units. Neither can be negative.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Designer")
	UE_API void SetDesignTimeSize(UWidgetBlueprint* WidgetBlueprint, FVector2D Size);

	// ---- Hide and Lock ----

	/**
	 * Returns true if the widget is hidden in the designer (the eye icon in the Hierarchy).
	 * @param WidgetBlueprint The widget blueprint that owns the widget.
	 * @param Widget The template widget to query.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "UMG|Designer")
	UE_API bool IsWidgetHiddenInDesigner(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget);

	/**
	 * Hides or shows the widget in the designer, on the template and on the open editor's preview.
	 * Like the Hierarchy eye icon, this does not create an undo entry or mark the blueprint dirty.
	 * @param WidgetBlueprint The widget blueprint that owns the widget.
	 * @param Widget The template widget to update.
	 * @param bHidden True to hide the widget in the designer.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Designer")
	UE_API void SetWidgetHiddenInDesigner(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget, bool bHidden);

	/**
	 * Returns true if the widget is locked in the designer (the lock icon in the Hierarchy).
	 * @param WidgetBlueprint The widget blueprint that owns the widget.
	 * @param Widget The template widget to query.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "UMG|Designer")
	UE_API bool IsWidgetLockedInDesigner(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget);

	/**
	 * Locks or unlocks the widget in the designer, on the template and on the open editor's preview.
	 * A locked widget cannot be clicked in the designer viewport, and the editor blocks edits to it while it is selected.
	 * Like the Hierarchy lock icon, this does not create an undo entry or mark the blueprint dirty.
	 * @param WidgetBlueprint The widget blueprint that owns the widget.
	 * @param Widget The template widget to update.
	 * @param bLocked True to lock the widget.
	 * @param bIncludeChildren True to apply the same state to every descendant, including named slot content.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Designer")
	UE_API void SetWidgetLockedInDesigner(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget, bool bLocked, bool bIncludeChildren = true);

	// ---- Preview Screen ----

	/**
	 * Returns the preview screen of the blueprint's designer: its size, orientation and safe zone state.
	 * Each open designer has its own preview screen. Without an open designer, this is the saved screen that the designer opens with.
	 * @param WidgetBlueprint The widget blueprint to query.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "UMG|Designer")
	UE_API FUMGDesignerPreviewScreen GetDesignerPreviewScreen(UWidgetBlueprint* WidgetBlueprint);

	/** Returns the names of the screen sizes in the designer toolbar's Screen Size menu, e.g. "Apple iPhone 6". */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "UMG|Designer")
	UE_API TArray<FString> GetDesignerPreviewScreenSizes();

	/**
	 * Sets the preview screen to a common screen size, like choosing it in the Screen Size menu of the blueprint's designer.
	 * The blueprint's open designer shows the new screen. The choice is saved in the per-project user settings, so designers opened later start with it.
	 * Like the menu, this switches the blueprint's Custom and Desired size modes to CustomOnScreen and DesiredOnScreen, and otherwise marks the blueprint modified.
	 * @param WidgetBlueprint The widget blueprint whose designer chooses the screen size. Must be compiled.
	 * @param ScreenSize A name from GetDesignerPreviewScreenSizes, or the device profile of a screen size, e.g. "iPhone6".
	 * @return true on success, false if validation failed.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Designer")
	UE_API bool SetDesignerPreviewScreenSize(UWidgetBlueprint* WidgetBlueprint, const FString& ScreenSize);

	/** Sets the preview screen to Resolution, like SetDesignerPreviewScreenSize. Used by the Screen Size menu. */
	UE_API void SetDesignerPreviewScreenResolution(TNotNull<UWidgetBlueprint*> WidgetBlueprint, const FPlayScreenResolution& Resolution);

	/**
	 * Switches the preview screen between landscape and portrait, like the orientation button of the blueprint's designer.
	 * The blueprint's open designer shows the new screen, and the orientation is saved for designers opened later.
	 * @param WidgetBlueprint The widget blueprint whose designer swaps its orientation.
	 * @return true on success, false if the screen size cannot swap.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Designer")
	UE_API bool SwapDesignerPreviewOrientation(UWidgetBlueprint* WidgetBlueprint);

	/**
	 * Flips the device's safe zones, like the mirror button of the blueprint's designer. The flip is not saved.
	 * @param WidgetBlueprint The widget blueprint whose designer flips its safe zones. Must be open in the widget editor.
	 * @return true on success, false if the designer is not open, or its screen has no device profile or is in portrait.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Designer")
	UE_API bool FlipDesignerPreviewSafeZones(UWidgetBlueprint* WidgetBlueprint);

	/** Returns true if Resolution is the screen size of the blueprint's preview screen, which its Screen Size menu shows as checked. */
	UE_API bool IsDesignerPreviewScreenResolution(TNotNull<UWidgetBlueprint*> WidgetBlueprint, const FPlayScreenResolution& Resolution) const;

	/** Starts the preview screen of a designer that opens, from the saved screen, and sends its safe zone to Slate. Called by the designer. */
	UE_API FUMGDesignerPreviewScreen OpenDesignerPreviewScreen(TNotNull<UWidgetBlueprint*> WidgetBlueprint, const SDesignerView& Designer);

	/** Forgets the preview screen of a designer that closes. Called by the designer. */
	UE_API void CloseDesignerPreviewScreen(const SDesignerView& Designer);

	/** Gives the open designer's preview screen the size of its resize handle. Not saved, like the resize. */
	UE_API void SetDesignerPreviewAreaSize(TNotNull<UWidgetBlueprint*> WidgetBlueprint, int32 Width, int32 Height);

	/** Makes the open designer show the debug safe zone instead of its device, which stays saved, until a screen size is chosen. Called by the designer. */
	UE_API void HideDesignerPreviewDeviceSafeZone(TNotNull<UWidgetBlueprint*> WidgetBlueprint);

	/** Broadcasts after the preview screen of a blueprint's designer changes, so that designer can show it. */
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnDesignerPreviewScreenChanged, UWidgetBlueprint* /*WidgetBlueprint*/, EUMGDesignerPreviewScreenChange /*Change*/);
	FOnDesignerPreviewScreenChanged OnDesignerPreviewScreenChanged;

	// ---- Localization Preview ----

	/** Returns the cultures the game is localized into, which the designer toolbar's Preview Language menu lists. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "UMG|Designer")
	UE_API TArray<FString> GetLocalizationPreviewLanguages();

	/** Returns the configured game localization preview language, or an empty string for None. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "UMG|Designer")
	UE_API FString GetLocalizationPreviewLanguage();

	/** Returns true if game localization preview is on (the toggle on the designer toolbar's language button). Previewing the game's native language counts as off. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "UMG|Designer")
	UE_API bool IsLocalizationPreviewEnabled();

	/**
	 * Sets the game localization preview language and turns the preview on, like choosing a language in the designer
	 * toolbar's Preview Language menu. The preview applies to every designer and to PIE, and the language is saved in the editor settings.
	 * The localization data loads asynchronously, so IsLocalizationPreviewEnabled reports the final state a few frames later.
	 * @param Culture A culture from GetLocalizationPreviewLanguages, or an empty string for None. None and the native language end with the preview off.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Designer")
	UE_API void SetLocalizationPreviewLanguage(const FString& Culture);

	/**
	 * Turns game localization preview on or off without changing the configured language.
	 * The localization data loads asynchronously, so IsLocalizationPreviewEnabled reports the final state a few frames later.
	 * @param bEnabled True to show the designers in the configured preview language.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Designer")
	UE_API void SetLocalizationPreviewEnabled(bool bEnabled);

	// ---- Navigation Simulation ----

	/**
	 * Simulates navigation from every widget of the designer preview that can take focus, like the designer's Navigation Simulation tab.
	 * The blueprint must be open in the widget editor, and the designer lays out its preview on the frame after the editor opens.
	 * The preview is laid out in a 1024x1024 window. Widgets that change focusability or handle navigation at runtime can behave differently in game.
	 * @param WidgetBlueprint The widget blueprint to simulate. Must be compiled and open in the widget editor.
	 * @param UserIndex The Slate user that navigates.
	 * @param Genesis The input that generates the navigation.
	 * @param Direction The direction to simulate, or Invalid for Up, Down, Left and Right.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "UMG|Designer")
	UE_API TArray<FUMGNavigationSimulationResult> SimulateNavigation(UWidgetBlueprint* WidgetBlueprint, int32 UserIndex = 0, EUMGNavigationSimulationGenesis Genesis = EUMGNavigationSimulationGenesis::Controller, EUINavigation Direction = EUINavigation::Invalid);

	//~ Begin IToolsetProvider
	virtual bool UsesInstanceDispatch() const override { return true; }
	UE_API virtual UObject* ResolveToolDispatchTarget() const override;
	//~ End IToolsetProvider

private:
	/** The preview screen of each open designer. A designer starts from the saved screen and changes only its own. */
	TMap<TObjectKey<UWidgetBlueprint>, TSharedRef<UE::UMGEditor::Private::FOpenDesignerPreviewScreen>> OpenDesignerPreviewScreens;
};

#undef UE_API
