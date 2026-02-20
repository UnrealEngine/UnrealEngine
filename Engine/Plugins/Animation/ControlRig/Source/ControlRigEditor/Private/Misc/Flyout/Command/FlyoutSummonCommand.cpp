// Copyright Epic Games, Inc. All Rights Reserved.
// IWYU pragma: begin_exports

#include "FlyoutSummonCommand.h"

#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/Flyout/FlyoutOverlayManager.h"

namespace UE::ControlRigEditor
{
namespace Private
{
/** Keeps the flyout widget temporarily repositioned for as long as the user keeps SummonToCursorCommand pressed down. */
class FSummonToCursorInputProcessor : public IInputProcessor, public TSharedFromThis<FSummonToCursorInputProcessor>
{
	const TSharedPtr<FUICommandInfo> SummonToCursorCommand;
	const TSharedPtr<FFlyoutTemporaryPositionOverride> KeepAliveOverride;
public:

	explicit FSummonToCursorInputProcessor(
		TSharedPtr<FUICommandInfo> InSummonToCursorCommand, TSharedPtr<FFlyoutTemporaryPositionOverride> InKeepAliveOverride
		)
		: SummonToCursorCommand(MoveTemp(InSummonToCursorCommand))
		, KeepAliveOverride(MoveTemp(InKeepAliveOverride))
	{}

	virtual bool HandleKeyUpEvent(FSlateApplication&, const FKeyEvent& InKeyEvent) override
	{
		if (!SummonToCursorCommand)
		{
			return false;
		}

		const FKey Key = InKeyEvent.GetKey();
		const TSharedRef<const FInputChord> PrimaryChord = SummonToCursorCommand->GetActiveChord(EMultipleKeyBindingIndex::Primary);
		const bool bHasStoppedPressing = PrimaryChord->Key == Key
			|| (PrimaryChord->NeedsShift() && (Key == EKeys::LeftShift || Key == EKeys::RightShift))
			|| (PrimaryChord->NeedsAlt() && (Key == EKeys::LeftAlt || Key == EKeys::RightAlt))
			|| (PrimaryChord->NeedsControl() && (Key == EKeys::LeftControl || Key == EKeys::RightControl))
			|| (PrimaryChord->NeedsCommand() && (Key == EKeys::LeftCommand || Key == EKeys::RightCommand));
		if (bHasStoppedPressing)
		{
			FSlateApplication::Get().UnregisterInputPreProcessor(SharedThis(this));
		}
		
		return false;
	}

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override {}
};
}

FFlyoutSummonCommand::FFlyoutSummonCommand(
	FFlyoutOverlayManager& InManager UE_LIFETIMEBOUND, 
	const TSharedRef<FUICommandInfo>& InSummonToCursorCommand
	)
	: Manager(InManager)
	, SummonToCursorCommand(InSummonToCursorCommand)
{
	Manager.OnMouseLeftContent().AddRaw(this, &FFlyoutSummonCommand::OnMouseLeftContent);
	Manager.OnMenuClosedWhileActive().AddRaw(this, &FFlyoutSummonCommand::OnMenuClosed);
}

FFlyoutSummonCommand::~FFlyoutSummonCommand()
{
	Manager.OnMouseLeftContent().RemoveAll(this);
	Manager.OnMenuClosedWhileActive().RemoveAll(this);
}

void FFlyoutSummonCommand::Execute()
{
	if (!Manager.IsTemporarilyRepositioned() && !Manager.IsShowingWidget())
	{
		const ETemporaryFlyoutPositionFlags Flags = ETemporaryFlyoutPositionFlags::HideAtEnd;
		const TSharedPtr<FFlyoutTemporaryPositionOverride> Override = Manager.TryTemporarilyPositionWidgetAtCursor(Flags);
		
		CommandTriggeredPositionOverride = Override;
		FSlateApplication::Get().RegisterInputPreProcessor(MakeShared<Private::FSummonToCursorInputProcessor>(SummonToCursorCommand, Override));
	}
}

void FFlyoutSummonCommand::OnMouseLeftContent()
{
	CommandTriggeredPositionOverride.Reset();
}

void FFlyoutSummonCommand::OnMenuClosed()
{
	CommandTriggeredPositionOverride.Reset();
}
}
