// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WasmCursor.h"

THIRD_PARTY_INCLUDES_START
#include <emscripten/emscripten.h>
#include <emscripten/proxying.h>
#include <emscripten/threading.h>
THIRD_PARTY_INCLUDES_END

EM_JS(void, WasmCursor_SetCanvasCursorHidden, (int Hidden), {
	var Canvas = (typeof Module !== "undefined") ? Module["canvas"] : null;
	if (Canvas) { Canvas.style.cursor = Hidden ? "none" : ""; }
});

FWasmCursor::FWasmCursor()
{
	CursorStatus = true;
	LockStatus = false;

	// Set the default cursor
	SetType( EMouseCursor::Default );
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

	Apply();
}

void FWasmCursor::GetSize( int32& Width, int32& Height ) const
{
	Width = 16;
	Height = 16;
}

void FWasmCursor::Show( bool bShow )
{
	CursorStatus = bShow;
	Apply();
}

void FWasmCursor::Apply()
{
	const int32 Hidden = (CursorStatus && CurrentType != EMouseCursor::Custom) ? 0 : 1;
	if (Hidden == AppliedHidden)
	{
		return;
	}
	AppliedHidden = Hidden;
	emscripten_proxy_async(emscripten_proxy_get_system_queue(), emscripten_main_runtime_thread_id(),
		[](void* Arg) { WasmCursor_SetCanvasCursorHidden(int(UPTRINT(Arg))); }, reinterpret_cast<void*>(UPTRINT(Hidden)));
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
