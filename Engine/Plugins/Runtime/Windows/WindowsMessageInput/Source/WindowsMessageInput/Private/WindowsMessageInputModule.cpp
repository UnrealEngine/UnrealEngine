// Copyright Epic Games, Inc. All Rights Reserved.

#include "WindowsMessageInputDevice.h"
#include "IInputDeviceModule.h"
#include "Modules/ModuleManager.h"

/**
 * Module for the Windows Message Input plugin.
 *
 * Registers the IInputDevice that interprets and emits keyboard, mouse, and touch input from native
 * Windows messages. The device registers itself with FWindowsApplication as an IWindowsMessageHandler.
 *
 * Kept entirely within this translation unit (and unexported) — nothing outside the module references it.
 */
class FWindowsMessageInputModule : public IInputDeviceModule
{
public:
	//~ Begin IInputDeviceModule interface
	virtual TSharedPtr<IInputDevice> CreateInputDevice(const TSharedRef<FGenericApplicationMessageHandler>& InMessageHandler) override
	{
		// Returns null when there is no Windows platform application to attach to (headless / offscreen).
		InputDevice = FWindowsMessageInputDevice::Create(InMessageHandler);
		return InputDevice;
	}
	//~ End IInputDeviceModule interface

	//~ Begin IModuleInterface interface
	virtual void StartupModule() override
	{
		// Registers this module as an IInputDevice modular feature so GenericApplication will call CreateInputDevice.
		IInputDeviceModule::StartupModule();
	}

	virtual void ShutdownModule() override
	{
		InputDevice.Reset();

		IInputDeviceModule::ShutdownModule();
	}
	//~ End IModuleInterface interface

private:
	/** The single keyboard/mouse/touch input device created for this application. */
	TSharedPtr<IInputDevice> InputDevice;
};

IMPLEMENT_MODULE(FWindowsMessageInputModule, WindowsMessageInput)
