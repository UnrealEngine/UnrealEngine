// Copyright Epic Games, Inc. All Rights Reserved.

#include "SDoodleEditorOverlay.h"
#include "Algo/AnyOf.h"
#include "Containers/UnrealString.h"
#include "DoodleEditorAnalytics.h"
#include "DoodleEditorCommands.h"
#include "DoodleEditorToolbox.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/GenericCommands.h"
#include "Framework/Commands/InputChord.h"
#include "Framework/Commands/UICommandInfo.h"
#include "Framework/Commands/UICommandList.h"
#include "Input/Events.h"
#include "Modes/DoodleEditorContext.h"
#include "Modes/DoodleEditorDefaultMode.h"
#include "Modes/DoodleEditorModeRegistry.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/SNullWidget.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

/** Determines whether the key event triggers one of the editor commands the overlay lets through, while it consumes every other key */
bool IsPassThroughCommandKey(const FKeyEvent& InKeyEvent)
{
	const FGenericCommands& GenericCommands = FGenericCommands::Get();

	const TSharedPtr<FUICommandInfo> PassThroughCommands[] =
	{
		GenericCommands.Undo,
		GenericCommands.Redo,
	};

	const FInputChord Chord(InKeyEvent.GetKey(), InKeyEvent.IsShiftDown(), InKeyEvent.IsControlDown(), InKeyEvent.IsAltDown(), InKeyEvent.IsCommandDown());

	return Algo::AnyOf(PassThroughCommands,
		[&Chord](const TSharedPtr<FUICommandInfo>& InCommand)
		{
			return InCommand->HasActiveChord(Chord);
		});
}

/** Context for overlays without a host, like the debug tab */
class FDefaultContext : public IEditorContext
{
public:
	//~ Begin IEditorContext
	virtual UObject* GetProviderScope() const override
	{
		return nullptr;
	}
	virtual ESizeMode GetSizeMode() const override
	{
		return ESizeMode::Fit;
	}
	virtual FString GetDescription() const override
	{
		return FString();
	}
	//~ End IEditorContext

protected:
	//~ Begin IEditorContext
	virtual UObject* OnFindContextObject(UClass* InContextObjectClass) const override
	{
		return nullptr;
	}
	//~ End IEditorContext
};

} // Anonymous namespace
} // Private

SEditorOverlay::SEditorOverlay()
	: CommandList(MakeShared<FUICommandList>())
	, Toolbox(MakeShared<FEditorToolbox>())
{
}

SEditorOverlay::~SEditorOverlay()
{
	if (FModeRegistry* const ModeRegistry = FModeRegistry::GetPtr())
	{
		ModeRegistry->OnModeUnregistered().Remove(OnModeUnregisteredHandle);
	}
	if (ActiveMode.IsValid())
	{
		ActiveMode->Exit();
	}
}

void SEditorOverlay::Construct(const FArguments& InArgs)
{
	if (InArgs._Context.IsValid())
	{
		OverlayContext = InArgs._Context;
	}
	else
	{
		OverlayContext = MakeShared<Private::FDefaultContext>();
	}
	OnRequestExitDelegate = InArgs._OnRequestExit;

	Analytics::RecordStarted(OverlayContext->GetDescription());

	Toolbox->Initialize(SharedThis(this));

	if (FModeRegistry* const ModeRegistry = FModeRegistry::GetPtr())
	{
		OnModeUnregisteredHandle = ModeRegistry->OnModeUnregistered().AddSP(this, &SEditorOverlay::HandleModeUnregistered);
	}

	ChildSlot
	[
		SNew(SConstraintCanvas)
		+ SConstraintCanvas::Slot()
		.Anchors(FAnchors(0.f, 0.f, 1.f, 1.f)) // Anchor to full screen
		.Offset(FMargin(0.f))
		[
			SAssignNew(ContentBox, SBox)
		]
		+ SConstraintCanvas::Slot()
		.Anchors(FAnchors(0.f, 1.f, 1.f, 1.f)) // Anchor to bottom center of the space
		.Alignment(FVector2D(0.5, 1.0)) // Pivot at the bottom center
		.Offset(FMargin(0.f, -16.f, 0.f, 0.f)) // Pad toolbox from bottom edge
		.AutoSize(true)
		[
			SAssignNew(ToolboxBox, SBox)
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Center)
		]
	];

	const TSharedPtr<FMode> DefaultMode = ActivateMode(TModeTraits<FDefaultMode>::GetModeName());
	if (!DefaultMode.IsValid())
	{
		ClearActiveMode();
	}
}

TSharedPtr<FMode> SEditorOverlay::ActivateMode(FName InModeName)
{
	if (TSharedPtr<FMode> ExistingMode = CastActiveMode(InModeName))
	{
		return ExistingMode;
	}

	const TSharedPtr<FMode> Mode = FindOrCreateMode(InModeName);
	if (Mode.IsValid())
	{
		SetActiveMode(Mode.ToSharedRef());
	}
	return Mode;
}

TSharedPtr<FMode> SEditorOverlay::FindMode(FName InModeName) const
{
	if (const TSharedRef<FMode>* const CreatedMode = Modes.Find(InModeName))
	{
		return *CreatedMode;
	}
	return nullptr;
}

TSharedPtr<FMode> SEditorOverlay::FindOrCreateMode(FName InModeName)
{
	if (TSharedPtr<FMode> CreatedMode = FindMode(InModeName))
	{
		return CreatedMode;
	}

	const FModeRegistry* const ModeRegistry = FModeRegistry::GetPtr();
	if (!ModeRegistry)
	{
		return nullptr;
	}

	const TSharedPtr<FMode> Mode = ModeRegistry->CreateMode(InModeName, *OverlayContext);
	if (!Mode.IsValid())
	{
		return nullptr;
	}

	Mode->Initialize(InModeName, OverlayContext.ToSharedRef());
	Modes.Add(InModeName, Mode.ToSharedRef());
	return Mode;
}

void SEditorOverlay::SetActiveMode(TSharedRef<FMode> InMode)
{
	if (ActiveMode.IsValid())
	{
		ActiveMode->Exit();
	}

	ActiveMode = InMode;

	RebuildCommandList();

	ContentBox->SetContent(InMode->GetWidget());
	RebuildToolboxWidget();

	InMode->Enter();
}

void SEditorOverlay::ClearActiveMode()
{
	if (ActiveMode.IsValid())
	{
		ActiveMode->Exit();
		ActiveMode.Reset();
	}

	RebuildCommandList();

	ContentBox->SetContent(SNullWidget::NullWidget);
	RebuildToolboxWidget();
}

void SEditorOverlay::RebuildCommandList()
{
	CommandList = MakeShared<FUICommandList>();

	CommandList->MapAction(FEditorCommands::Get().Exit
		, FExecuteAction::CreateSPLambda(this, [this]()
		{
			OnRequestExitDelegate.ExecuteIfBound(SharedThis(this));
		}));

	if (ActiveMode.IsValid())
	{
		CommandList->Append(ActiveMode->GetCommandList());
	}
}

void SEditorOverlay::RebuildToolboxWidget()
{
	ToolboxBox->SetContent(Toolbox->GenerateWidget(CommandList));
}

void SEditorOverlay::HandleModeUnregistered(FName InModeName)
{
	if (CastActiveMode(InModeName).IsValid())
	{
		const FName DefaultModeName = TModeTraits<FDefaultMode>::GetModeName();
		if (InModeName == DefaultModeName || !ActivateMode(DefaultModeName).IsValid())
		{
			ClearActiveMode();
		}
	}
	Modes.Remove(InModeName);
}

void SEditorOverlay::RequestKeyboardFocus()
{
	RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateSP(this, &SEditorOverlay::RestoreKeyboardFocus));
}

EActiveTimerReturnType SEditorOverlay::RestoreKeyboardFocus(double InCurrentTime, float InDeltaTime)
{
	FSlateApplication& SlateApplication = FSlateApplication::Get();
	if (!SlateApplication.GetKeyboardFocusedWidget().IsValid())
	{
		SlateApplication.SetUserFocus(SlateApplication.GetUserIndexForKeyboard(), SharedThis(this), EFocusCause::SetDirectly);
	}
	return EActiveTimerReturnType::Stop;
}

TSharedRef<IEditorContext> SEditorOverlay::GetOverlayContext() const
{
	return OverlayContext.ToSharedRef();
}

UObject* SEditorOverlay::FindContextObject(UClass* InContextObjectClass) const
{
	return OverlayContext->FindContextObject(InContextObjectClass);
}

TSharedPtr<FMode> SEditorOverlay::GetActiveMode() const
{
	return ActiveMode;
}

TSharedPtr<FMode> SEditorOverlay::CastActiveMode(FName InModeName) const
{
	if (ActiveMode.IsValid() && ActiveMode->GetModeName() == InModeName)
	{
		return ActiveMode;
	}
	return nullptr;
}

bool SEditorOverlay::SupportsKeyboardFocus() const
{
	return true;
}

FReply SEditorOverlay::OnKeyChar(const FGeometry& InGeometry, const FCharacterEvent& InCharacterEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlay::OnKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent)
{
	if (CommandList->ProcessCommandBindings(InKeyEvent))
	{
		return FReply::Handled();
	}

	return Private::IsPassThroughCommandKey(InKeyEvent)
		? FReply::Unhandled()
		: GetDefaultReply();
}

FReply SEditorOverlay::OnAnalogValueChanged(const FGeometry& InGeometry, const FAnalogInputEvent& InAnalogInputEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlay::OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlay::OnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlay::OnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlay::OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlay::OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlay::OnTouchGesture(const FGeometry& MyGeometry, const FPointerEvent& GestureEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlay::OnTouchStarted(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlay::OnTouchMoved(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlay::OnTouchEnded(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlay::OnTouchForceChanged(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlay::OnTouchFirstMove(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlay::OnMotionDetected(const FGeometry& InGeometry, const FMotionEvent& InMotionEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlay::GetDefaultReply() const
{
	return ActiveMode.IsValid()
		? ActiveMode->GetDefaultReply()
		: FReply::Unhandled();
}

} // UE::Doodle
