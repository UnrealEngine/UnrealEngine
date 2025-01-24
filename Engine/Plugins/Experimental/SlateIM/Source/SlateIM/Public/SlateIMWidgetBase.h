// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/IDelegateInstance.h"
#include "HAL/IConsoleManager.h"
#include "Math/Vector2D.h"

class SWidget;

/**
 * A utility base class for creating SlateIM-based tools.
 * Handles setting up a tick for drawing the tool.
 * 
 * Note: this class is not required for using SlateIM but provides common functionality for SlateIM tools
 *
 * The test widgets (FSlateIMTestViewportWidget/FSlateIMTestWindowWidget in SlateIMManager) are examples of using this class.
 */
class SLATEIM_API FSlateIMWidgetBase
{
public:
	explicit FSlateIMWidgetBase(const FStringView& Name);
	virtual ~FSlateIMWidgetBase();

	void ToggleWidget() { IsWidgetEnabled() ? DisableWidget() : EnableWidget(); }
	void EnableWidget();
	void DisableWidget();

	bool IsWidgetEnabled() const { return TickHandle.IsValid(); }

	const FName& GetWidgetName() const { return WidgetName; }

protected:
	virtual void DrawWidget(float DeltaTime) = 0;

private:
	FDelegateHandle TickHandle;
	FName WidgetName;
};

/**
 * Specialized version of FSlateIMWidgetBase that auto registers a command to toggle this widget
 */
class SLATEIM_API FSlateIMWidgetWithCommandBase : public FSlateIMWidgetBase
{
public:
	FSlateIMWidgetWithCommandBase(const TCHAR* Command, const TCHAR* CommandHelp);

private:
	FAutoConsoleCommand WidgetCommand;
};

/**
 * Specialized version of FSlateIMWidgetBase that draws in a window and disables itself when the user closes the window
 */
class SLATEIM_API FSlateIMWindowBase : public FSlateIMWidgetWithCommandBase
{
public:
	FSlateIMWindowBase(FStringView WindowTitle, FVector2f WindowSize, const TCHAR* Command, const TCHAR* CommandHelp)
		: FSlateIMWidgetWithCommandBase(Command, CommandHelp)
		, WindowTitle(WindowTitle)
		, WindowSize(WindowSize)
	{}

protected:
	virtual void DrawWindow(float DeltaTime) = 0;

private:
	virtual void DrawWidget(float DeltaTime) final override;

	FString WindowTitle;
	FVector2f WindowSize;
};

/**
 * Specialized version of FSlateIMWidgetBase that exposes the resulting widget for embedding in other slate widgets
 *
 * @note EnableWidget() must be called to get a valid ExposedWidget
 */
class SLATEIM_API FSlateIMExposedBase : public FSlateIMWidgetBase
{
public:
	explicit FSlateIMExposedBase(const FStringView& Name)
		: FSlateIMWidgetBase(Name)
	{
	}

	// Get the widget to embed in your existing slate hierarchy
	TSharedRef<SWidget> GetExposedWidget() const;

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnExposedWidgetChanged, TSharedRef<SWidget>);
	FOnExposedWidgetChanged OnExposedWidgetChanged;

protected:
	virtual void DrawContent(float DeltaTime) = 0;

private:
	virtual void DrawWidget(float DeltaTime) final override;

	TSharedPtr<SWidget> ExposedWidget;
	
};
