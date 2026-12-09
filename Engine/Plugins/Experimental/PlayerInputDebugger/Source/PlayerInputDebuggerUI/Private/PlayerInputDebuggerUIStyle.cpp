// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayerInputDebuggerUIStyle.h"

#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/StyleColors.h"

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

	const FVector2f Icon16(16.f, 16.f);
	Set("PlayerInputDebugger.Device.KeyboardMouse", new IMAGE_BRUSH_SVG("Icons/DeviceKeyboardMouse", Icon16));
	Set("PlayerInputDebugger.Device.Gamepad", new IMAGE_BRUSH_SVG("Icons/DeviceGamepad", Icon16));
	Set("PlayerInputDebugger.Device.Touch", new IMAGE_BRUSH_SVG("Icons/DeviceTouch", Icon16));
	Set("PlayerInputDebugger.Device.Instrument", new IMAGE_BRUSH_SVG("Icons/DeviceInstrument", Icon16));
	Set("PlayerInputDebugger.Device.Simulated", new IMAGE_BRUSH_SVG("Icons/DeviceSimulated", Icon16));

	// Replay transport icons: copies of the editor's play/stop/record SVGs
	// (Starship/Common, Sequencer PlaybackControls) under our own names, so
	// core/editor style churn never restyles this tool.
	const FVector2f Icon20(20.f, 20.f);
	Set("PlayerInputDebugger.Replay.Play", new IMAGE_BRUSH_SVG("Icons/ReplayPlay", Icon20, FStyleColors::AccentGreen));
	Set("PlayerInputDebugger.Replay.Stop", new IMAGE_BRUSH_SVG("Icons/ReplayStop", Icon20, FStyleColors::AccentRed));
	Set("PlayerInputDebugger.Replay.Record", new IMAGE_BRUSH_SVG("Icons/ReplayRecord", Icon20, FStyleColors::AccentRed));
	Set("PlayerInputDebugger.Replay.FolderOpen", new IMAGE_BRUSH_SVG("Icons/ReplayFolderOpen", Icon16));
	Set("PlayerInputDebugger.Replay.DelayClock", new IMAGE_BRUSH_SVG("Icons/ReplayDelayClock", Icon16));

	FSlateStyleRegistry::RegisterSlateStyle(*this);
}
