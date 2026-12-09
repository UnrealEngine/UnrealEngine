// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "Containers/RingBuffer.h"

#if WITH_SLATEIM_EXAMPLES
#include "Misc/SlateIMStringFilter.h"
#include "SlateIM.h"
#include "SlateIMWidgetBase.h"
#include "Styling/SlateTypes.h"

class UTexture2D;

class FSlateIMTestWidget
{
public:
	void Draw();
	void DrawBasics();
	void DrawTables();
	void DrawGraphs();
	void DrawInputs();
	void DrawTabs();
	void DrawSplitters();
	void DrawFilter();
	void DrawSettings();

private:
	double CurrentTime = 0;
	double TimeSinceLastUpdate = 0;
	FString TimeText;
	FString ComboItemToAdd;
	bool CheckState = false;
	ECheckBoxState CheckStateEnum = ECheckBoxState::Undetermined;
	int32 SelectedItemIndex = 0;
	int32 SearchableComboBoxSelectedItemIndex = 0;
	float SliderVal = 5.0f;
	float SliderMax = 20.f;
	int32 SelectedItem = INDEX_NONE;
	int32 IntValue = 50;
	int32 IntMax = 100;
	bool bShouldBeDisabled = false;
	bool bCollapsibleFirstExpanded = true;
	bool bCollapsibleSecondExpanded = false;
	bool MenuCheckState = true;
	bool MenuToggleState = true;
	bool MenuMultiSelectStates[3] = { true, false, true };
	TOptional<EAppReturnType::Type> DialogResult;
	int32 NumItems = 10;
	int32 LiveNumItems = NumItems;
	FString NumItemsText = FString::FromInt(NumItems);
	bool bShouldLiveUpdateTable = false;
	bool bSingleSelectionTable = true;
	int32 TableExampleSelectedItem = INDEX_NONE;
	TArray<int32> TableExampleSelectedItems;
	bool bShouldAddCanada = true;
	enum class ETreeExampleCity : uint8
	{
		None,
		Ottawa,
		Washington
	};
	ETreeExampleCity TreeExampleSelectedCity = ETreeExampleCity::None;
	/** City a capital hyperlink asked for; on the next frame its parent rows are expanded and its row is scrolled into view */
	ETreeExampleCity TreeExamplePendingLink = ETreeExampleCity::None;
	bool bShouldAddChildRow = false;
	int32 DrivenTreeLeadingRows = 0;
	TSet<int32> DrivenTreeExpandedGroups;
	int32 DrivenTreeSelectedLeaf = INDEX_NONE;
	bool bDrivenTreeScrollToSelection = false;
	bool bSplitterTwoPaneTopExpanded = true;
	bool bSplitterTwoPaneBottomExpanded = true;
	bool bSplitterTwoPaneLeftExpanded = true;
	bool bSplitterTwoPaneRightExpanded = true;
	TArray<FString> ComboBoxItems = { TEXT("Option 1"), TEXT("Option 2"), TEXT("Option 3"), TEXT("Option 4") };
	bool bRefreshComboItems = false;
	bool bIsButtonEnabled = true;
	bool bDynamicTabsShown[5] = { true, true, true, false, false };
	FSlateIMStringFilter FruitFilter;
	TOptional<TArray<FString>> FilteredFruitList;
	int32 SelectedKitchenInstrument = INDEX_NONE;
	bool bSettingsLoaded = false;
	bool bSettingsCheckBox = false;
	int32 SettingsInt = 10;
	float SettingsFloat = 0.5f;
	FString SettingsString;
	TRingBuffer<double> SquareGraphValues;
	TRingBuffer<FVector2D> SinGraphValues = { FVector2D(0, FMath::Sin(0.0)) };
	TRingBuffer<FVector2D> CosGraphValues = { FVector2D(0, FMath::Cos(0.0)) };
	TRingBuffer<FVector2D> TanGraphValues = { FVector2D(0, FMath::Tan(0.0)) };

	FSlateBrush WBrush;
	FSlateBrush ABrush;
	FSlateBrush SBrush;
	FSlateBrush DBrush;
	
	FSlateBrush LMBBrush;
	FSlateBrush RMBBrush;

#if WITH_ENGINE
	TSoftObjectPtr<UTexture2D> RedIcon = TSoftObjectPtr<UTexture2D>(FSoftObjectPath(TEXT("/Engine/EngineResources/AICON-Red.AICON-Red")));
	TSoftObjectPtr<UTexture2D> GreenIcon = TSoftObjectPtr<UTexture2D>(FSoftObjectPath(TEXT("/Engine/EngineResources/AICON-Green.AICON-Green")));
	int32 CanvasRenderCount = 0;
#endif
};

class FSlateStyleBrowser : public FSlateIMWindowBase
{
public:
	FSlateStyleBrowser()
		: FSlateIMWindowBase(TEXT("SlateIM Style Browser"), FVector2f(1000, 500), /* Always On Top */ false, TEXT("SlateIM.ToggleSlateStyleBrowser"), TEXT("Opens a window that previews available slate styles"))
	{}
	
	virtual void DrawWindow(float DeltaTime) override;

private:
	FString SearchString;
	FString PreviewText;
	float SpinBoxValue = 66.7f;
	float SliderValue = 66.7f;
	int32 SelectedComboIndex = INDEX_NONE;
	int32 SelectedListIndex = INDEX_NONE;
};

class FSlateIMTestWindowWidget : public FSlateIMWindowBase
{
public:
	FSlateIMTestWindowWidget(const TCHAR* Command, const TCHAR* CommandHelp)
		: FSlateIMWindowBase(TEXT("SlateIM Test Suite"), FVector2f(700, 900), /* Always On Top */ false, Command, CommandHelp)
	{}
	
	virtual void DrawWindow(float DeltaTime) override;

private:
	FSlateIMTestWidget TestWidget;
};

class FSlateIMTestNomadTabWidget : public FSlateIMNomadTabBase
{
public:
	FSlateIMTestNomadTabWidget(const TCHAR* Command, const TCHAR* CommandHelp)
		: FSlateIMNomadTabBase(TEXT("SlateIM Test Suite"), Command, CommandHelp)
	{}
	
	virtual void DrawContent(float DeltaTime) override;

private:
	FSlateIMTestWidget TestWidget;
};

#if WITH_ENGINE
class FSlateIMTestViewportWidget : public FSlateIMWidgetWithCommandBase
{
public:
	FSlateIMTestViewportWidget(const TCHAR* Command, const TCHAR* CommandHelp)
		: FSlateIMWidgetWithCommandBase(Command, CommandHelp)
	{
		Layout.Anchors = FAnchors(0.5f, 0);
		Layout.Alignment = FVector2f(0.5f, 0);
		Layout.Size = FVector2f(700, 900);
	}
	
	virtual void DrawWidget(float DeltaTime) override;

private:
	FSlateIMTestWidget TestWidget;
	SlateIM::FViewportRootLayout Layout;
};
#endif // WITH_ENGINE
#endif // WITH_SLATEIM_EXAMPLES
