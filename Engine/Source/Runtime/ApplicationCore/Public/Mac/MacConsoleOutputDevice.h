// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Misc/OutputDeviceConsole.h"
#include "Mac/MacSystemIncludes.h"

@interface FMacConsoleWindow : NSWindow<NSWindowDelegate>
@end

/**
 * Mac implementation of console log window, utilizing the Win32 console API
 */
class APPLICATIONCORE_API FMacConsoleOutputDevice : public FOutputDeviceConsole
{
private:
	/** Handle to the console log window */
	FMacConsoleWindow* ConsoleHandle;

	/** Handle to window's content view */
	NSTextView* TextView;

	/** Handle to window's scroll view */
	NSScrollView* ScrollView;

	/** Handle text color of TextView. Only used under CriticalSection. */
	NSDictionary* TextViewTextColor;

	/** Critical section for Serialize() */
	FCriticalSection CriticalSection;

	/** Output waiting to be appended to TextView in one main thread call. */
	NSMutableAttributedString* PendingText;

	/** Whether a main thread call to append PendingText is queued. */
	bool bPendingTextFlushQueued;

	/** Guards PendingText and bPendingTextFlushQueued */
	FCriticalSection PendingTextLock;

	/** Where TextView was scrolled after the last flush that followed the output. Main thread only. */
	NSPoint LastScrolledToEndOrigin;

	/** Number of outstanding dispatched Cocoa tasks */
	uint64 OutstandingTasks;

	/** Maximum allowed log verbosity */
	ELogVerbosity::Type AllowedLogVerbosity = ELogVerbosity::All;

	/**
	 * Saves the console window's position and size to the game .ini
	 */
	void SaveToINI();

	/**
	 * Creates console window
	 */
	void CreateConsole();

	/**
	 * Destroys console window
	 */
	void DestroyConsole();

	/**
	 *
	 */
	void SetDefaultTextColor();

	/** Main thread only. */
	void FlushPendingText();

public:

	/** 
	 * Constructor, setting console control handler.
	 */
	FMacConsoleOutputDevice();
	~FMacConsoleOutputDevice();

	/**
	 * Shows or hides the console window. 
	 *
	 * @param ShowWindow	Whether to show (true) or hide (false) the console window.
	 */
	virtual void Show( bool ShowWindow ) override;

	/** 
	 * Returns whether console is currently shown or not
	 *
	 * @return true if console is shown, false otherwise
	 */
	virtual bool IsShown() override;

	virtual bool IsAttached() override { return false; }

	/**
	 * Displays text on the console and scrolls if necessary.
	 *
	 * @param Data	Text to display
	 * @param Event	Event type, used for filtering/ suppression
	 */
	void Serialize( const TCHAR* Data, ELogVerbosity::Type Verbosity, const class FName& Category ) override;
};
