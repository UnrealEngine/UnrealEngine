// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShooterUITestsSettingsPanel.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CheckBox.h"
#include "Components/ComboBoxString.h"
#include "Components/EditableTextBox.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "DynamicRHI.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/Optional.h"
#include "RenderTimer.h"
#include "RenderingThread.h"
#include "Rendering/SlateRenderer.h"
#include "TimerManager.h"
#include "Widgets/SWindow.h"

#include <atomic>

#include UE_INLINE_GENERATED_CPP_BY_NAME(ShooterUITestsSettingsPanel)

/** Written on the render thread by Slate's present callback, read on the game thread by the panel. */
struct FShooterUITestsPresentCounter
{
	std::atomic<uint64> PresentCount{ 0 };

	/** Identity only, never dereferenced: the window whose presents are counted. */
	std::atomic<const SWindow*> Window{ nullptr };
};

namespace UE::ShooterUITests::SettingsPanel
{
	/**
	 * The game thread rate typed into the panel. Lyra's settings call SetMaxFPS again on focus and level changes,
	 * so the panel re-applies it while it is on screen. Kept outside the widget so it survives the level restart
	 * the StateStream toggle does.
	 */
	static TOptional<float> RequestedMaxFPS;

	const TCHAR* const StateStreamCVarName = TEXT("r.StateStream.EnableStateStream");
	const TCHAR* const AlwaysShowCursorCVarName = TEXT("CommonUI.AlwaysShowCursor");
	const TCHAR* const RenderLoopEnabledCVarName = TEXT("r.RenderLoop.Enabled");

	const FString VariableRenderLoopOption = TEXT("Variable");

	/** Target used for the variable render loop mode when nothing has set r.RenderLoop.TargetFPS yet. */
	constexpr float DefaultVariableTargetFPS = 120.0f;

	constexpr int32 TitleFontSize = 16;
	constexpr int32 LabelFontSize = 14;
	constexpr int32 ReadoutFontSize = 12;
	const FLinearColor ReadoutColor(0.85f, 0.85f, 0.85f);
	const FLinearColor EntryBackgroundColor(0.08f, 0.08f, 0.1f);

	IConsoleVariable* FindCVar(const TCHAR* Name)
	{
		return IConsoleManager::Get().FindConsoleVariable(Name);
	}

	int32 GetCVarInt(const TCHAR* Name, int32 DefaultValue = 0)
	{
		const IConsoleVariable* CVar = FindCVar(Name);
		return CVar ? CVar->GetInt() : DefaultValue;
	}

	float GetCVarFloat(const TCHAR* Name, float DefaultValue = 0.0f)
	{
		const IConsoleVariable* CVar = FindCVar(Name);
		return CVar ? CVar->GetFloat() : DefaultValue;
	}

	void SetCVar(const TCHAR* Name, const FString& Value)
	{
		if (IConsoleVariable* CVar = FindCVar(Name))
		{
			CVar->Set(*Value, ECVF_SetByConsole);
		}
	}

	FString OnOff(bool bValue)
	{
		return bValue ? TEXT("on") : TEXT("off");
	}

	/** The render loop is not in every engine branch, so the panel looks for its CVar rather than linking to it. */
	bool IsRenderLoopAvailable()
	{
		return FindCVar(RenderLoopEnabledCVarName) != nullptr;
	}

	/** Matches the engine's own check: -RenderLoop turns the loop on whatever r.RenderLoop.Enabled says. */
	bool IsRenderLoopOn()
	{
		static const bool bCommandLineEnabled = FParse::Param(FCommandLine::Get(), TEXT("RenderLoop"));
		return IsRenderLoopAvailable() && (bCommandLineEnabled || GetCVarInt(RenderLoopEnabledCVarName) != 0);
	}

	/**
	 * Scene extensions, world subsystems and component render state all pick StateStream or render commands when
	 * they are created, so flipping r.StateStream.EnableStateStream under a live world mixes the two paths. The
	 * toggle therefore restarts the level and applies the new value once the old world is cleaned up, before the
	 * new world initializes its subsystems. When a world goes away with no toggle pending (PIE stopped, travel to
	 * another map) the value the test bed found is restored, so the editor world never runs on a value it was not
	 * built with.
	 */
	class FStateStreamToggle
	{
	public:

		static void RequestRestartWithStateStream(bool bEnable, APlayerController& PlayerController)
		{
			if (!OriginalValue.IsSet())
			{
				OriginalValue = GetCVarInt(StateStreamCVarName, 1) != 0;
			}
			PendingValue = bEnable;
			EnsureCleanupHook();
			PlayerController.RestartLevel();
		}

	private:

		static void EnsureCleanupHook()
		{
			if (!CleanupHandle.IsValid())
			{
				CleanupHandle = FWorldDelegates::OnPostWorldCleanup.AddStatic(&FStateStreamToggle::HandlePostWorldCleanup);
			}
		}

		static void HandlePostWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources)
		{
			if (!World || !World->IsGameWorld())
			{
				return;
			}

			TOptional<bool> ValueToApply;
			if (PendingValue.IsSet())
			{
				ValueToApply = PendingValue;
				PendingValue.Reset();
			}
			else if (OriginalValue.IsSet())
			{
				ValueToApply = OriginalValue;
				OriginalValue.Reset();
				FWorldDelegates::OnPostWorldCleanup.Remove(CleanupHandle);
				CleanupHandle.Reset();
			}

			if (ValueToApply.IsSet())
			{
				// The render thread must finish the old world's StateStream work before its shadow value changes.
				FlushRenderingCommands();
				SetCVar(StateStreamCVarName, ValueToApply.GetValue() ? TEXT("1") : TEXT("0"));
			}
		}

		static inline TOptional<bool> OriginalValue;
		static inline TOptional<bool> PendingValue;
		static inline FDelegateHandle CleanupHandle;
	};
}

void UShooterUITestsSettingsPanel::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	BuildWidgetTree();
}

void UShooterUITestsSettingsPanel::NativeConstruct()
{
	using namespace UE::ShooterUITests::SettingsPanel;

	Super::NativeConstruct();

	if (IsDesignTime())
	{
		return;
	}

	bPreviousAlwaysShowCursor = GetCVarInt(AlwaysShowCursorCVarName) != 0;
	SetCVar(AlwaysShowCursorCVarName, TEXT("1"));
	if (APlayerController* PlayerController = GetOwningPlayer())
	{
		PlayerController->SetShowMouseCursor(true);
	}

	PresentCounter = MakeShared<FShooterUITestsPresentCounter>();
	if (FSlateApplication::IsInitialized())
	{
		if (FSlateRenderer* Renderer = FSlateApplication::Get().GetRenderer())
		{
			PresentCounterHandle = Renderer->OnBackBufferReadyToPresent().AddLambda(
				[Counter = PresentCounter.ToSharedRef()](SWindow& Window, ISlateViewportProvider& ViewportProvider)
				{
					if (&Window == Counter->Window.load(std::memory_order_relaxed))
					{
						Counter->PresentCount.fetch_add(1, std::memory_order_relaxed);
					}
				});
		}
	}

	RefreshReadouts();
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(RefreshTimerHandle, FTimerDelegate::CreateUObject(this, &ThisClass::RefreshReadouts), 0.25f, true);
	}
}

void UShooterUITestsSettingsPanel::NativeDestruct()
{
	using namespace UE::ShooterUITests::SettingsPanel;

	if (!IsDesignTime())
	{
		SetCVar(AlwaysShowCursorCVarName, bPreviousAlwaysShowCursor ? TEXT("1") : TEXT("0"));
		if (PresentCounterHandle.IsValid() && FSlateApplication::IsInitialized())
		{
			if (FSlateRenderer* Renderer = FSlateApplication::Get().GetRenderer())
			{
				Renderer->OnBackBufferReadyToPresent().Remove(PresentCounterHandle);
			}
		}
		PresentCounterHandle.Reset();
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().ClearTimer(RefreshTimerHandle);
		}
	}

	Super::NativeDestruct();
}

void UShooterUITestsSettingsPanel::BuildWidgetTree()
{
	using namespace UE::ShooterUITests::SettingsPanel;

	if (!WidgetTree || WidgetTree->RootWidget)
	{
		return;
	}

	UBorder* Background = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("Background"));
	Background->SetBrushColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.65f));
	Background->SetPadding(FMargin(10.0f, 8.0f));
	WidgetTree->RootWidget = Background;

	UVerticalBox* Panel = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("Panel"));
	Background->SetContent(Panel);

	AddText(Panel, TEXT("Test bed settings  [control]"), TitleFontSize, FLinearColor(1.0f, 0.85f, 0.3f));

	// Sections sit side by side so the panel stays a short band above the widget panels.
	UHorizontalBox* Sections = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("Sections"));
	Panel->AddChildToVerticalBox(Sections);
	const auto AddColumn = [this, Sections]()
	{
		UVerticalBox* Column = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
		Sections->AddChildToHorizontalBox(Column)->SetPadding(FMargin(0.0f, 0.0f, 32.0f, 0.0f));
		return Column;
	};
	UVerticalBox* LeftColumn = AddColumn();
	UVerticalBox* RightColumn = AddColumn();

	UVerticalBox* StateStreamSection = AddSection(LeftColumn, TEXT("StateStream"));
	StateStreamCheckBox = AddCheckBox(AddRow(StateStreamSection), TEXT("StateStream enabled (restarts the level)"));
	StateStreamCheckBox->OnCheckStateChanged.AddDynamic(this, &ThisClass::HandleStateStreamChanged);
	StateStreamReadout = AddText(StateStreamSection, FString(), ReadoutFontSize, ReadoutColor);

	UVerticalBox* GameThreadSection = AddSection(LeftColumn, TEXT("Game thread"));
	UHorizontalBox* GameThreadRow = AddRow(GameThreadSection);
	AddText(GameThreadRow, TEXT("Game Thread Tick Rate"), LabelFontSize, FLinearColor::White);
	USizeBox* RateBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("GameThreadRateSize"));
	RateBox->SetWidthOverride(90.0f);
	GameThreadRateTextBox = WidgetTree->ConstructWidget<UEditableTextBox>(UEditableTextBox::StaticClass(), TEXT("GameThreadRate"));
	GameThreadRateTextBox->SetHintText(FText::FromString(TEXT("Hz")));
	GameThreadRateTextBox->SetJustification(ETextJustify::Right);
	GameThreadRateTextBox->SetSelectAllTextWhenFocused(true);
	GameThreadRateTextBox->SetClearKeyboardFocusOnCommit(true);
	FEditableTextBoxStyle RateStyle = GameThreadRateTextBox->GetWidgetStyle();
	RateStyle.SetBackgroundColor(FSlateColor(EntryBackgroundColor));
	RateStyle.SetForegroundColor(FSlateColor(FLinearColor::White));
	RateStyle.SetFocusedForegroundColor(FSlateColor(FLinearColor::White));
	RateStyle.TextStyle.SetColorAndOpacity(FSlateColor(FLinearColor::White));
	RateStyle.TextStyle.SetFontSize(LabelFontSize);
	GameThreadRateTextBox->SetWidgetStyle(RateStyle);
	GameThreadRateTextBox->OnTextCommitted.AddDynamic(this, &ThisClass::HandleGameThreadRateCommitted);
	RateBox->SetContent(GameThreadRateTextBox);
	GameThreadRow->AddChildToHorizontalBox(RateBox)->SetPadding(FMargin(8.0f, 0.0f));
	AddText(GameThreadRow, TEXT("Hz, 0 = uncapped (t.MaxFPS)"), ReadoutFontSize, ReadoutColor);
	GameThreadReadout = AddText(GameThreadSection, FString(), ReadoutFontSize, ReadoutColor);

	UVerticalBox* RenderLoopSection = AddSection(RightColumn, TEXT("Render loop"));
	// One row for both controls, so the panel keeps its height and does not overlap the widget panels below it.
	UHorizontalBox* RenderLoopRow = AddRow(RenderLoopSection);
	RenderLoopEnabledCheckBox = AddCheckBox(RenderLoopRow, TEXT("Enabled"));
	RenderLoopEnabledCheckBox->OnCheckStateChanged.AddDynamic(this, &ThisClass::HandleRenderLoopEnabledChanged);
	AddText(RenderLoopRow, TEXT("Render frames per game tick"), LabelFontSize, FLinearColor::White);
	USizeBox* ComboSize = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("RenderLoopModeSize"));
	ComboSize->SetWidthOverride(130.0f);
	RenderLoopComboBox = WidgetTree->ConstructWidget<UComboBoxString>(UComboBoxString::StaticClass(), TEXT("RenderLoopMode"));
	RenderLoopComboBox->OnGenerateWidgetEvent.BindUFunction(this, GET_FUNCTION_NAME_CHECKED(ThisClass, MakeRenderLoopModeEntry));
	RenderLoopComboBox->AddOption(VariableRenderLoopOption);
	RenderLoopComboBox->AddOption(TEXT("1"));
	RenderLoopComboBox->AddOption(TEXT("2"));
	RenderLoopComboBox->SetSelectedOption(VariableRenderLoopOption);
	RenderLoopComboBox->OnSelectionChanged.AddDynamic(this, &ThisClass::HandleRenderLoopModeChanged);
	ComboSize->SetContent(RenderLoopComboBox);
	RenderLoopRow->AddChildToHorizontalBox(ComboSize)->SetPadding(FMargin(8.0f, 0.0f));
	RenderLoopReadout = AddText(RenderLoopSection, FString(), ReadoutFontSize, ReadoutColor);

	UVerticalBox* DisplaySection = AddSection(RightColumn, TEXT("Display"));
	UHorizontalBox* DisplayRow = AddRow(DisplaySection);
	VSyncCheckBox = AddCheckBox(DisplayRow, TEXT("VSync"));
	VSyncCheckBox->OnCheckStateChanged.AddDynamic(this, &ThisClass::HandleVSyncChanged);
	FrameInfoCheckBox = AddCheckBox(DisplayRow, TEXT("Render loop frame info"));
	FrameInfoCheckBox->OnCheckStateChanged.AddDynamic(this, &ThisClass::HandleFrameInfoChanged);
	DisplayReadout = AddText(DisplaySection, FString(), ReadoutFontSize, ReadoutColor);

	UVerticalBox* FrameRatesSection = AddSection(Panel, TEXT("Frame rates (measured)"));
	FrameRatesReadout = AddText(FrameRatesSection, FString(), LabelFontSize, FLinearColor::White);
}

UTextBlock* UShooterUITestsSettingsPanel::AddText(UPanelWidget* Parent, const FString& Text, int32 FontSize, const FLinearColor& Color)
{
	UTextBlock* TextBlock = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
	TextBlock->SetText(FText::FromString(Text));
	TextBlock->SetColorAndOpacity(FSlateColor(Color));
	FSlateFontInfo Font = TextBlock->GetFont();
	Font.Size = FontSize;
	TextBlock->SetFont(Font);

	if (UHorizontalBox* Row = Cast<UHorizontalBox>(Parent))
	{
		Row->AddChildToHorizontalBox(TextBlock)->SetVerticalAlignment(VAlign_Center);
	}
	else
	{
		Parent->AddChild(TextBlock);
	}
	return TextBlock;
}

UVerticalBox* UShooterUITestsSettingsPanel::AddSection(UVerticalBox* Parent, const FString& Title)
{
	UVerticalBox* Section = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	Parent->AddChildToVerticalBox(Section)->SetPadding(FMargin(0.0f, 8.0f, 0.0f, 0.0f));
	AddText(Section, Title, UE::ShooterUITests::SettingsPanel::LabelFontSize, FLinearColor(0.6f, 1.0f, 0.6f));
	return Section;
}

UHorizontalBox* UShooterUITestsSettingsPanel::AddRow(UVerticalBox* Section)
{
	UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
	Section->AddChildToVerticalBox(Row)->SetPadding(FMargin(8.0f, 2.0f, 0.0f, 2.0f));
	return Row;
}

UCheckBox* UShooterUITestsSettingsPanel::AddCheckBox(UHorizontalBox* Row, const FString& Label)
{
	UCheckBox* CheckBox = WidgetTree->ConstructWidget<UCheckBox>(UCheckBox::StaticClass());
	Row->AddChildToHorizontalBox(CheckBox)->SetVerticalAlignment(VAlign_Center);
	UTextBlock* LabelText = AddText(Row, Label, UE::ShooterUITests::SettingsPanel::LabelFontSize, FLinearColor::White);
	Cast<UHorizontalBoxSlot>(LabelText->Slot)->SetPadding(FMargin(4.0f, 0.0f, 16.0f, 0.0f));
	return CheckBox;
}

void UShooterUITestsSettingsPanel::RefreshReadouts()
{
	using namespace UE::ShooterUITests::SettingsPanel;

	const double DeltaSeconds = FApp::GetDeltaTime();
	SmoothedDeltaSeconds = SmoothedDeltaSeconds > 0.0 ? FMath::Lerp(SmoothedDeltaSeconds, DeltaSeconds, 0.2) : DeltaSeconds;

	const bool bStateStreamEnabled = GetCVarInt(StateStreamCVarName, 1) != 0;
	const bool bRenderLoopAvailable = IsRenderLoopAvailable();
	const bool bRenderLoopEnabled = IsRenderLoopOn();
	StateStreamCheckBox->SetIsChecked(bStateStreamEnabled);
	StateStreamReadout->SetText(FText::FromString(FString::Printf(TEXT("r.StateStream.EnableStateStream %d   render loop view path %ls (needs StateStream and the render loop)"),
		bStateStreamEnabled ? 1 : 0, bStateStreamEnabled && bRenderLoopEnabled ? TEXT("active") : TEXT("inactive"))));

	float MaxFPS = GetCVarFloat(TEXT("t.MaxFPS"));
	if (RequestedMaxFPS.IsSet() && !FMath::IsNearlyEqual(MaxFPS, RequestedMaxFPS.GetValue()))
	{
		MaxFPS = RequestedMaxFPS.GetValue();
		SetCVar(TEXT("t.MaxFPS"), FString::SanitizeFloat(MaxFPS, 0));
	}
	if (!GameThreadRateTextBox->HasKeyboardFocus())
	{
		GameThreadRateTextBox->SetText(FText::FromString(FString::SanitizeFloat(MaxFPS, 0)));
	}
	const bool bUseFixedFrameRate = GEngine && GEngine->bUseFixedFrameRate;
	const FString FixedRate = bUseFixedFrameRate ? FString::Printf(TEXT("%.1f Hz"), GEngine->FixedFrameRate) : FString(TEXT("off"));
	GameThreadReadout->SetText(FText::FromString(FString::Printf(TEXT("t.MaxFPS %.1f   fixed frame rate %ls   measured %.1f Hz"),
		MaxFPS, *FixedRate, SmoothedDeltaSeconds > 0.0 ? 1.0 / SmoothedDeltaSeconds : 0.0)));

	const int32 FramesPerTick = GetCVarInt(TEXT("r.RenderLoop.FramesPerTick"));
	const float TargetFPS = GetCVarFloat(TEXT("r.RenderLoop.TargetFPS"));
	const FString SelectedMode = FramesPerTick > 0 ? FString::FromInt(FramesPerTick) : VariableRenderLoopOption;
	if (RenderLoopComboBox->GetSelectedOption() != SelectedMode && !RenderLoopComboBox->IsOpen())
	{
		if (RenderLoopComboBox->FindOptionIndex(SelectedMode) == INDEX_NONE)
		{
			RenderLoopComboBox->AddOption(SelectedMode);
		}
		RenderLoopComboBox->SetSelectedOption(SelectedMode);
	}
	// -RenderLoop forces the loop on whatever r.RenderLoop.Enabled says, so the checkbox cannot turn it off.
	const bool bForcedByCommandLine = bRenderLoopEnabled && GetCVarInt(RenderLoopEnabledCVarName) == 0;
	RenderLoopEnabledCheckBox->SetIsChecked(bRenderLoopEnabled);
	RenderLoopEnabledCheckBox->SetIsEnabled(bRenderLoopAvailable && !bForcedByCommandLine);
	RenderLoopComboBox->SetIsEnabled(bRenderLoopAvailable);
	if (bRenderLoopAvailable)
	{
		RenderLoopReadout->SetText(FText::FromString(FString::Printf(TEXT("render loop %ls%ls   r.RenderLoop.FramesPerTick %d   r.RenderLoop.TargetFPS %.1f   r.RenderLoop.MaxFramesPerTick %d"),
			*OnOff(bRenderLoopEnabled), bForcedByCommandLine ? TEXT(" (forced by -RenderLoop)") : TEXT(""),
			FramesPerTick, TargetFPS, GetCVarInt(TEXT("r.RenderLoop.MaxFramesPerTick")))));
	}
	else
	{
		RenderLoopReadout->SetText(FText::FromString(TEXT("render loop not in this build (no r.RenderLoop.Enabled)")));
	}

	const int32 VSync = GetCVarInt(TEXT("r.VSync"));
	const int32 ShowFrameInfo = GetCVarInt(TEXT("r.RenderLoop.ShowFrameInfo"));
	VSyncCheckBox->SetIsChecked(VSync != 0);
	FrameInfoCheckBox->SetIsChecked(ShowFrameInfo != 0);
	FrameInfoCheckBox->SetIsEnabled(bRenderLoopAvailable);
	DisplayReadout->SetText(FText::FromString(FString::Printf(TEXT("r.VSync %d   r.RenderLoop.ShowFrameInfo %d"), VSync, ShowFrameInfo)));

	if (const APlayerController* PlayerController = GetOwningPlayer())
	{
		const ULocalPlayer* LocalPlayer = PlayerController->GetLocalPlayer();
		const TSharedPtr<SWindow> Window = LocalPlayer && LocalPlayer->ViewportClient ? LocalPlayer->ViewportClient->GetWindow() : nullptr;
		PresentCounter->Window.store(Window.Get(), std::memory_order_relaxed);
	}
	const double NowSeconds = FPlatformTime::Seconds();
	const uint64 PresentCount = PresentCounter->PresentCount.load(std::memory_order_relaxed);
	if (LastPresentSampleSeconds > 0.0 && NowSeconds > LastPresentSampleSeconds)
	{
		const double PresentRate = double(PresentCount - LastPresentCount) / (NowSeconds - LastPresentSampleSeconds);
		SmoothedPresentRate = SmoothedPresentRate > 0.0 ? FMath::Lerp(SmoothedPresentRate, PresentRate, 0.3) : PresentRate;
	}
	LastPresentCount = PresentCount;
	LastPresentSampleSeconds = NowSeconds;

	// RHIGetGPUFrameCycles covers one RHI frame, which spans every render loop sub-frame of a game thread frame. The
	// render thread's GRenderThreadTime does not count the sub-frames, so it is left out rather than shown wrong.
	const double GameThreadRate = SmoothedDeltaSeconds > 0.0 ? 1.0 / SmoothedDeltaSeconds : 0.0;
	const double GPUFrameMilliseconds = FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles());
	const double PresentsPerGameFrame = GameThreadRate > 0.0 ? FMath::Max(1.0, SmoothedPresentRate / GameThreadRate) : 1.0;
	const double GPUMillisecondsPerPresent = GPUFrameMilliseconds / PresentsPerGameFrame;
	FrameRatesReadout->SetText(FText::FromString(FString::Printf(
		TEXT("Game thread %.1f Hz (%.1f ms work)      Render thread %.1f Hz presented      GPU %.1f ms per present = %.0f fps max (RHI frame GPU time / presents per game frame)"),
		GameThreadRate, FPlatformTime::ToMilliseconds(GGameThreadTime),
		SmoothedPresentRate,
		GPUMillisecondsPerPresent, GPUMillisecondsPerPresent > 0.0 ? 1000.0 / GPUMillisecondsPerPresent : 0.0)));
}

void UShooterUITestsSettingsPanel::HandleStateStreamChanged(bool bIsChecked)
{
	if (APlayerController* PlayerController = GetOwningPlayer())
	{
		UE::ShooterUITests::SettingsPanel::FStateStreamToggle::RequestRestartWithStateStream(bIsChecked, *PlayerController);
	}
}

void UShooterUITestsSettingsPanel::HandleGameThreadRateCommitted(const FText& Text, ETextCommit::Type CommitMethod)
{
	const FString Value = Text.ToString().TrimStartAndEnd();
	if (Value.IsNumeric() && FCString::Atof(*Value) >= 0.0f)
	{
		UE::ShooterUITests::SettingsPanel::RequestedMaxFPS = FCString::Atof(*Value);
		UE::ShooterUITests::SettingsPanel::SetCVar(TEXT("t.MaxFPS"), Value);
	}
	RefreshReadouts();
}

void UShooterUITestsSettingsPanel::HandleRenderLoopModeChanged(FString SelectedItem, ESelectInfo::Type SelectionType)
{
	using namespace UE::ShooterUITests::SettingsPanel;

	if (SelectionType == ESelectInfo::Direct)
	{
		return;
	}

	if (SelectedItem == VariableRenderLoopOption)
	{
		SetCVar(TEXT("r.RenderLoop.FramesPerTick"), TEXT("0"));
		if (GetCVarFloat(TEXT("r.RenderLoop.TargetFPS")) <= 0.0f)
		{
			SetCVar(TEXT("r.RenderLoop.TargetFPS"), FString::SanitizeFloat(DefaultVariableTargetFPS, 0));
		}
	}
	else
	{
		SetCVar(TEXT("r.RenderLoop.FramesPerTick"), SelectedItem);
	}
	RefreshReadouts();
}

void UShooterUITestsSettingsPanel::HandleRenderLoopEnabledChanged(bool bIsChecked)
{
	using namespace UE::ShooterUITests::SettingsPanel;

	SetCVar(RenderLoopEnabledCVarName, bIsChecked ? TEXT("1") : TEXT("0"));
	// The engine's IsRenderLoopEnabled reads the render thread copy of the CVar on both threads. Flush so the game thread sees the
	// new value on its next frame and no descriptor render queued under the old value is still pending.
	FlushRenderingCommands();
	RefreshReadouts();
}

UWidget* UShooterUITestsSettingsPanel::MakeRenderLoopModeEntry(FString Item)
{
	using namespace UE::ShooterUITests::SettingsPanel;

	UBorder* Entry = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass());
	Entry->SetBrushColor(EntryBackgroundColor);
	Entry->SetPadding(FMargin(6.0f, 2.0f));
	UTextBlock* EntryText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
	EntryText->SetText(FText::FromString(Item));
	EntryText->SetColorAndOpacity(FSlateColor(FLinearColor::White));
	FSlateFontInfo Font = EntryText->GetFont();
	Font.Size = LabelFontSize;
	EntryText->SetFont(Font);
	Entry->SetContent(EntryText);
	RenderLoopModeEntries.Add(Entry);
	return Entry;
}

void UShooterUITestsSettingsPanel::HandleVSyncChanged(bool bIsChecked)
{
	UE::ShooterUITests::SettingsPanel::SetCVar(TEXT("r.VSync"), bIsChecked ? TEXT("1") : TEXT("0"));
	RefreshReadouts();
}

void UShooterUITestsSettingsPanel::HandleFrameInfoChanged(bool bIsChecked)
{
	UE::ShooterUITests::SettingsPanel::SetCVar(TEXT("r.RenderLoop.ShowFrameInfo"), bIsChecked ? TEXT("1") : TEXT("0"));
	RefreshReadouts();
}
