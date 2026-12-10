// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "HAL/PlatformMemory.h"
#include "GenericPlatform/ICursor.h"
#include "Windows/WindowsHWrapper.h"

class FWindowsCursor : public ICursor
{
public:

	FWindowsCursor();

	virtual ~FWindowsCursor();

	virtual void* CreateCursorFromFile(const FString& InPathToCursorWithoutExtension, FVector2D HotSpot) override;

	virtual bool IsCreateCursorFromRGBABufferSupported() const override
	{
		return true;
	}

	virtual void* CreateCursorFromRGBABuffer(const FColor* Pixels, int32 Width, int32 Height, FVector2D InHotSpot) override;

	virtual FVector2D GetPosition() const override;

	virtual void SetPosition( const int32 X, const int32 Y ) override;

	/**
	 * Records the screen position carried by a mouse message. ::GetCursorPos is refused while the input desktop is
	 * not this process's (locked workstation / secure desktop); GetPosition() then reports this position instead of
	 * (0,0), so mouse messages posted to the application in that state are handled where they say they are.
	 */
	void SetPositionFromMessage(const FVector2D& InPosition) { LastKnownPosition = LastMessagePosition = InPosition; bHaveTrackedPosition = true; }

	/** The position the most recent mouse message reported, unaffected by SetPosition; the reference point for a converted move. */
	const FVector2D& GetLastMessagePosition() const { return LastMessagePosition; }

	/**
	 * Slate.UseEventsForDeviceInput (or -UseEventsForDeviceInput at startup). While on, the position this cursor reports
	 * is always the tracked one: the mouse messages and injected moves the application receives decide where the pointer
	 * is, not the OS cursor. Input that cannot move the OS cursor (posted window messages, replayed events) then drives
	 * hover, hit-testing, drags and viewport look in a background window. The physical mouse keeps working because its
	 * messages feed the same tracked position, but only while the application is the foreground app.
	 */
	static bool IsUsingEventsForDeviceInput();

	virtual void SetType( const EMouseCursor::Type InNewCursor ) override;

	virtual EMouseCursor::Type GetType() const override
	{
		return CurrentType;
	}

	virtual void GetSize( int32& Width, int32& Height ) const override;

	virtual void Show( bool bShow ) override;

	virtual void Tick() override;
	virtual void Lock( const RECT* const Bounds ) override;

	virtual void SetTypeShape(EMouseCursor::Type InCursorType, void* CursorHandle) override;

private:

	EMouseCursor::Type CurrentType;

	/** Last position a mouse message reported or SetPosition asked for; GetPosition() falls back to it when ::GetCursorPos fails. */
	FVector2D LastKnownPosition = FVector2D::ZeroVector;

	/**
	 * Last position a mouse message reported, kept apart from LastKnownPosition: programmatic warps (SetPosition, e.g. a
	 * viewport re-centring its hidden cursor during capture) must not shift the deltas injected moves are converted to.
	 */
	FVector2D LastMessagePosition = FVector2D::ZeroVector;

	/** False until the first message or SetPosition, so an untouched tracked position is never preferred to the OS cursor. */
	bool bHaveTrackedPosition = false;

	/** Cursors */
	HCURSOR CursorHandles[ EMouseCursor::TotalCursorCount ];

	/** Override Cursors */
	HCURSOR CursorOverrideHandles[EMouseCursor::TotalCursorCount];
};