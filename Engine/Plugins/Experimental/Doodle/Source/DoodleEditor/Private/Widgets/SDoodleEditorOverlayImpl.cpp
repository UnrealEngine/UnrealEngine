// Copyright Epic Games, Inc. All Rights Reserved.

#include "SDoodleEditorOverlayImpl.h"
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
#include "Math/IntPoint.h"
#include "Modes/DoodleEditorContext.h"
#include "Modes/DoodleEditorDefaultMode.h"
#include "Modes/DoodleEditorModeRegistry.h"
#include "Templates/Function.h"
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
	virtual TOptional<FIntPoint> GetCaptureSize() const override
	{
		return {};
	}
	virtual bool CaptureImage(TFunctionRef<void(FImageView)> InFunc) const override
	{
		return false;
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

TSharedRef<SEditorOverlay> SEditorOverlay::New()
{
	return MakeShared<SEditorOverlayImpl>();
}

SEditorOverlayImpl::SEditorOverlayImpl()
	: CommandList(MakeShared<FUICommandList>())
	, Toolbox(MakeShared<FEditorToolbox>())
{
}

SEditorOverlayImpl::~SEditorOverlayImpl()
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

void SEditorOverlayImpl::Construct(const FArguments& InArgs)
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
		OnModeUnregisteredHandle = ModeRegistry->OnModeUnregistered().AddSP(this, &SEditorOverlayImpl::HandleModeUnregistered);
	}

	ChildSlot
	[
		SNew(SConstraintCanvas)
		+ SConstraintCanvas::Slot()
		.Anchors(FAnchors(0.f, 0.f, 1.f, 1.f)) // Anchor to full screen
		.Offset(FMargin(0.f))
		.ZOrder(0)
		[
			SAssignNew(ContentBox, SBox)
		]
		+ SConstraintCanvas::Slot()
		.Anchors(FAnchors(0.f, 1.f, 1.f, 1.f)) // Anchor to bottom center of the space
		.Alignment(FVector2D(0.5, 1.0)) // Pivot at the bottom center
		.Offset(FMargin(0.f, -16.f, 0.f, 0.f)) // Pad toolbox from bottom edge
		.AutoSize(true)
		.ZOrder(1)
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

TSharedPtr<FMode> SEditorOverlayImpl::ActivateMode(FName InModeName)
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

TSharedPtr<FMode> SEditorOverlayImpl::FindMode(FName InModeName) const
{
	if (const TSharedRef<FMode>* const CreatedMode = Modes.Find(InModeName))
	{
		return *CreatedMode;
	}
	return nullptr;
}

TSharedPtr<FMode> SEditorOverlayImpl::FindOrCreateMode(FName InModeName)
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

void SEditorOverlayImpl::SetActiveMode(TSharedRef<FMode> InMode)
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

void SEditorOverlayImpl::ClearActiveMode()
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

void SEditorOverlayImpl::RebuildCommandList()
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

void SEditorOverlayImpl::RebuildToolboxWidget()
{
	ToolboxBox->SetContent(Toolbox->GenerateWidget(CommandList));
}

void SEditorOverlayImpl::HandleModeUnregistered(FName InModeName)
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

void SEditorOverlayImpl::RequestKeyboardFocus()
{
	RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateSP(this, &SEditorOverlayImpl::RestoreKeyboardFocus));
}

EActiveTimerReturnType SEditorOverlayImpl::RestoreKeyboardFocus(double InCurrentTime, float InDeltaTime)
{
	FSlateApplication& SlateApplication = FSlateApplication::Get();
	if (!SlateApplication.GetKeyboardFocusedWidget().IsValid())
	{
		SlateApplication.SetUserFocus(SlateApplication.GetUserIndexForKeyboard(), SharedThis(this), EFocusCause::SetDirectly);
	}
	return EActiveTimerReturnType::Stop;
}

TSharedRef<IEditorContext> SEditorOverlayImpl::GetOverlayContext() const
{
	return OverlayContext.ToSharedRef();
}

UObject* SEditorOverlayImpl::FindContextObject(UClass* InContextObjectClass) const
{
	return OverlayContext->FindContextObject(InContextObjectClass);
}

TSharedPtr<FMode> SEditorOverlayImpl::GetActiveMode() const
{
	return ActiveMode;
}

TSharedPtr<FMode> SEditorOverlayImpl::CastActiveMode(FName InModeName) const
{
	if (ActiveMode.IsValid() && ActiveMode->GetModeName() == InModeName)
	{
		return ActiveMode;
	}
	return nullptr;
}

bool SEditorOverlayImpl::SupportsKeyboardFocus() const
{
	return true;
}

FReply SEditorOverlayImpl::OnKeyChar(const FGeometry& InGeometry, const FCharacterEvent& InCharacterEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlayImpl::OnKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent)
{
	if (CommandList->ProcessCommandBindings(InKeyEvent))
	{
		return FReply::Handled();
	}

	return Private::IsPassThroughCommandKey(InKeyEvent)
		? FReply::Unhandled()
		: GetDefaultReply();
}

FReply SEditorOverlayImpl::OnAnalogValueChanged(const FGeometry& InGeometry, const FAnalogInputEvent& InAnalogInputEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlayImpl::OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlayImpl::OnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlayImpl::OnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlayImpl::OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlayImpl::OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlayImpl::OnTouchGesture(const FGeometry& MyGeometry, const FPointerEvent& GestureEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlayImpl::OnTouchStarted(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlayImpl::OnTouchMoved(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlayImpl::OnTouchEnded(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlayImpl::OnTouchForceChanged(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlayImpl::OnTouchFirstMove(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlayImpl::OnMotionDetected(const FGeometry& InGeometry, const FMotionEvent& InMotionEvent)
{
	return GetDefaultReply();
}

FReply SEditorOverlayImpl::GetDefaultReply() const
{
	return ActiveMode.IsValid()
		? ActiveMode->GetDefaultReply()
		: FReply::Unhandled();
}

} // UE::Doodle
