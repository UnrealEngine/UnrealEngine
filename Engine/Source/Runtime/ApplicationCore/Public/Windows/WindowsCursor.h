// Copyright Epic Games, Inc. All Rights Reserved.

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
	void SetPositionFromMessage(const FVector2D& InPosition) { LastKnownPosition = InPosition; }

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

	/** Cursors */
	HCURSOR CursorHandles[ EMouseCursor::TotalCursorCount ];

	/** Override Cursors */
	HCURSOR CursorOverrideHandles[EMouseCursor::TotalCursorCount];
};