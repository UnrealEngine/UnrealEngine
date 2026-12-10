// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StructUtils/StructView.h"

///////////////////////////////////////////////////////////////// FStructView /////////////////////////////////////////////////////////////////

FStructView::FStructView(const FSharedStruct& SharedStruct)
	: FStructView(SharedStruct.GetScriptStruct(), SharedStruct.GetMemory())
{}

///////////////////////////////////////////////////////////////// FConstStructView /////////////////////////////////////////////////////////////////

FConstStructView::FConstStructView(const FSharedStruct& SharedStruct)
	: FConstStructView(SharedStruct.GetScriptStruct(), SharedStruct.GetMemory())
{}

FConstStructView::FConstStructView(const FConstSharedStruct& SharedStruct)
	: FConstStructView(SharedStruct.GetScriptStruct(), SharedStruct.GetMemory())
{}
