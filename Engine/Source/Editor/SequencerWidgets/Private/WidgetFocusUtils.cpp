// Copyright Epic Games, Inc. All Rights Reserved.

#include "WidgetFocusUtils.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "Widgets/SWindow.h"

FPendingWidgetFocus::FPendingWidgetFocus(const TArray<FName>& InTypesKeepingFocus)
	: KeepingFocus(InTypesKeepingFocus)
{}

FPendingWidgetFocus FPendingWidgetFocus::MakeNoTextEdit()
{
	static TArray<FName> EditableTextTypes({"SEditableText", "SMultiLineEditableText"});

	static FPendingWidgetFocus NewPendingFocus(EditableTextTypes);
	return NewPendingFocus;
}

FPendingWidgetFocus::~FPendingWidgetFocus()
{
	PendingFocusFunction.Reset();

	if (FSlateApplication::IsInitialized())
	{	
		FSlateApplication& SlateApplication = FSlateApplication::Get();
		if (PreInputKeyDownHandle.IsValid())
		{
			SlateApplication.OnApplicationPreInputKeyDownListener().Remove(PreInputKeyDownHandle);
		}
		if (PreInputButtonDownHandle.IsValid())
		{
			SlateApplication.OnApplicationMousePreInputButtonDownListener().Remove(PreInputButtonDownHandle);
		}
		if (OnFocusChangingHandle.IsValid())
		{
			SlateApplication.OnFocusChanging().Remove(OnFocusChangingHandle);
		}
	}

	PreInputKeyDownHandle.Reset();
	PreInputButtonDownHandle.Reset();
	OnFocusChangingHandle.Reset();
}

void FPendingWidgetFocus::SetPendingFocusIfNeeded(const TWeakPtr<SWidget>& InWidget)
{
	PendingFocusWindow.Reset();

	if (!FSlateApplication::IsInitialized())
	{
		return;	
	}
	
	if (!IsEnabled())
	{
		return;
	}

	if (!CanFocusBeStolen())
	{
		PendingFocusFunction.Reset();
		return;
	}
	
	const TSharedPtr<SWidget> Widget = InWidget.Pin();
	if (!Widget)
	{
		PendingFocusFunction.Reset();
		return;
	}

	const TSharedPtr<SWindow> WidgetWindow = FSlateApplication::Get().FindWidgetWindow(Widget.ToSharedRef());
	if (!WidgetWindow)
	{
		PendingFocusFunction.Reset();
		return;
	}

	PendingFocusWindow = WidgetWindow;

	PendingFocusFunction = [WidgetFocus = InWidget]()
	{
		if (WidgetFocus.IsValid())
		{
			TSharedPtr<SWidget> Widget = WidgetFocus.Pin();
			FSlateApplication::Get().ForEachUser([&Widget](FSlateUser& User) 
			{
				User.SetFocus(Widget.ToSharedRef());
			});
		}
	};
}

void FPendingWidgetFocus::ResetPendingFocus()
{
	PendingFocusWindow.Reset();
	PendingFocusFunction.Reset();
}

void FPendingWidgetFocus::Enable(const bool InEnabled)
{
	PendingFocusWindow.Reset();

	if (!FSlateApplication::IsInitialized())
	{
		PendingFocusFunction.Reset();
		PreInputKeyDownHandle.Reset();
		PreInputButtonDownHandle.Reset();
		OnFocusChangingHandle.Reset();
		return;	
	}
	
	FSlateApplication& SlateApplication = FSlateApplication::Get();
	if (PreInputKeyDownHandle.IsValid())
	{
		SlateApplication.OnApplicationPreInputKeyDownListener().Remove(PreInputKeyDownHandle);
		PreInputKeyDownHandle.Reset();
	}
	if (PreInputButtonDownHandle.IsValid())
	{
		SlateApplication.OnApplicationMousePreInputButtonDownListener().Remove(PreInputButtonDownHandle);
		PreInputButtonDownHandle.Reset();
	}
	if (OnFocusChangingHandle.IsValid())
	{
		SlateApplication.OnFocusChanging().Remove(OnFocusChangingHandle);
		OnFocusChangingHandle.Reset();
	}
	
	PendingFocusFunction.Reset();
	
	if (InEnabled)
	{
		PreInputKeyDownHandle = SlateApplication.OnApplicationPreInputKeyDownListener().AddRaw(this, &FPendingWidgetFocus::OnPreInputKeyDown);
		PreInputButtonDownHandle = SlateApplication.OnApplicationMousePreInputButtonDownListener().AddRaw(this, &FPendingWidgetFocus::OnPreInputButtonDown);
		OnFocusChangingHandle = SlateApplication.OnFocusChanging().AddRaw(this, &FPendingWidgetFocus::OnFocusChanging);
	}
}

bool FPendingWidgetFocus::IsEnabled() const
{
	return PreInputKeyDownHandle.IsValid() && PreInputButtonDownHandle.IsValid() && OnFocusChangingHandle.IsValid();
}
	
void FPendingWidgetFocus::OnPreInputKeyDown(const FKeyEvent&)
{
	if (PendingFocusFunction)
	{
		const TSharedPtr<SWindow> PinnedWindow = PendingFocusWindow.Pin();
		if (PinnedWindow && (PinnedWindow->IsActive() || PinnedWindow->HasActiveChildren()))
		{
			PendingFocusFunction();
		}

		ResetPendingFocus();
	}
}

void FPendingWidgetFocus::OnPreInputButtonDown(const FPointerEvent&)
{
	// remove any pending focus as clicking a mouse button will set the focus
	// so this pending function should not interfere.
	ResetPendingFocus();
}

void FPendingWidgetFocus::OnFocusChanging(const FFocusEvent& InFocusEvent,
	const FWeakWidgetPath& InOldFocusedWidgetPath, const TSharedPtr<SWidget>& InOldFocusedWidget,
	const FWidgetPath& InNewFocusedWidgetPath, const TSharedPtr<SWidget>& InNewFocusedWidget)
{
	if (!IsEnabled() || !PendingFocusFunction || !InNewFocusedWidget)
	{
		return;
	}

	if (KeepingFocus.Contains(InNewFocusedWidget->GetType()))
	{
		ResetPendingFocus();
	}
}

bool FPendingWidgetFocus::CanFocusBeStolen() const
{
	if (!KeepingFocus.IsEmpty())
	{
		bool bShouldCurrentFocusBeKept = false;

		if (FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().ForEachUser([this, &bShouldCurrentFocusBeKept](const FSlateUser& User)
		   {
			   if (TSharedPtr<SWidget> FocusedWidget = User.GetFocusedWidget())
			   {
				   bShouldCurrentFocusBeKept = KeepingFocus.Contains(FocusedWidget->GetType());
			   }
		   });
		}
		
		return !bShouldCurrentFocusBeKept;
	}
	return true;
}

