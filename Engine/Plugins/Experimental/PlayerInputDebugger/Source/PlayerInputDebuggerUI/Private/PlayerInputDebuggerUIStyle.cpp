// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlayerInputDebuggerUIStyle.h"

#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyleRegistry.h"

TUniquePtr<FPlayerInputDebuggerUIStyle> FPlayerInputDebuggerUIStyle::Singleton;

FPlayerInputDebuggerUIStyle& FPlayerInputDebuggerUIStyle::Get()
{
	if (!Singleton.IsValid())
	{
		Singleton = TUniquePtr<FPlayerInputDebuggerUIStyle>(new FPlayerInputDebuggerUIStyle());
	}
	return *Singleton;
}

void FPlayerInputDebuggerUIStyle::Shutdown()
{
	if (Singleton.IsValid())
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*Singleton);
		Singleton.Reset();
	}
}

FPlayerInputDebuggerUIStyle::FPlayerInputDebuggerUIStyle()
	: FSlateStyleSet(TEXT("PlayerInputDebuggerUI"))
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("PlayerInputDebugger"));
	checkf(Plugin.IsValid(), TEXT("PlayerInputDebuggerUI module loaded without its owning plugin"));
	SetContentRoot(Plugin->GetBaseDir() / TEXT("Resources"));

	const FVector2D Icon16(16.f, 16.f);
	Set("PlayerInputDebugger.Device.KeyboardMouse", new IMAGE_BRUSH_SVG("Icons/DeviceKeyboardMouse", Icon16));
	Set("PlayerInputDebugger.Device.Gamepad", new IMAGE_BRUSH_SVG("Icons/DeviceGamepad", Icon16));
	Set("PlayerInputDebugger.Device.Touch", new IMAGE_BRUSH_SVG("Icons/DeviceTouch", Icon16));
	Set("PlayerInputDebugger.Device.Instrument", new IMAGE_BRUSH_SVG("Icons/DeviceInstrument", Icon16));
	Set("PlayerInputDebugger.Device.Simulated", new IMAGE_BRUSH_SVG("Icons/DeviceSimulated", Icon16));

	FSlateStyleRegistry::RegisterSlateStyle(*this);
}
