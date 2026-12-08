// Copyright Epic Games, Inc. All Rights Reserved.

#include "WasmCursor.h"

FWasmCursor::FWasmCursor()
{
	// Set the default cursor
	SetType( EMouseCursor::Default );

	CursorStatus = true; 
	LockStatus = false; 
}


FWasmCursor::~FWasmCursor()
{
}

FVector2D FWasmCursor::GetPosition() const
{
	return Position;
}

void FWasmCursor::SetPosition( const int32 X, const int32 Y )
{
	Position.Set(X, Y);
}

void FWasmCursor::SetType( const EMouseCursor::Type InNewCursor )
{
	CurrentType = InNewCursor;

	// TODO: use .css to correctly change cursor types in javascript. 
	if ( InNewCursor == EMouseCursor::None)
		CursorStatus = false; 
	else 
		CursorStatus  = true; 

}

void FWasmCursor::GetSize( int32& Width, int32& Height ) const
{
	Width = 16;
	Height = 16;
}

void FWasmCursor::Show( bool bShow )
{
	CursorStatus = bShow;
}

void FWasmCursor::Lock( const RECT* const Bounds )
{
	if(Bounds == NULL)
	{
		LockStatus = false;
	}
	else
	{
		LockStatus = true; 
	}
}
