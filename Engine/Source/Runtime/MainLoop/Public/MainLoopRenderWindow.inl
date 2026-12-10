// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The window MainLoopRenderSteps.inl opens, published by its PlatformApplication step. A step of the host that needs the
// platform application, for example to take over its messages, finds it here. Needs a module that depends on
// ApplicationCore and RHI; an .inl like the render steps, so MainLoop, which depends only on Core, doesn't compile it.

#pragma once

#include "Delegates/IDelegateInstance.h"
#include "GenericPlatform/GenericApplication.h"
#include "GenericPlatform/GenericApplicationMessageHandler.h"
#include "GenericPlatform/GenericWindow.h"
#include "MainLoopContext.h"
#include "MainLoopStepIds.h"
#include "MainLoopWindowSettings.h"
#include "Math/IntPoint.h"
#include "RHIResources.h"
#include "Templates/SharedPointer.h"

namespace UE::MainLoop
{

// Published by the PlatformApplication step under its id.
struct FRenderWindow
{
	FWindowSettings Settings;
	TSharedPtr<GenericApplication> Application;
	TSharedPtr<FGenericWindow> Window;
	FViewportRHIRef Viewport;
	FDelegateHandle EnterBackgroundHandle;
	FDelegateHandle EnterForegroundHandle;
	FIntPoint ViewportSize = FIntPoint::ZeroValue;

	// Nothing is drawn or presented between the platform's enter background and enter foreground notifications
	bool bIsInBackground = false;
};

inline FRenderWindow& GetRenderWindow(FContext& Context)
{
	return *Context.Find<FRenderWindow>(Steps::PlatformApplication);
}

// The message handler of the platform application. A host that wants more of the messages, such as keys, derives from it
// and sets its own handler on the application.
class FRenderWindowMessageHandler : public FGenericApplicationMessageHandler
{
public:
	explicit FRenderWindowMessageHandler(FContext& InContext)
		: Context(InContext)
	{
	}

	virtual void OnWindowClose(const TSharedRef<FGenericWindow>&) override
	{
		Context.RequestExit(TEXT("Window closed"));
	}

	// The platform drops the system commands that move and size a window otherwise.
	virtual bool ShouldProcessUserInputMessages(const TSharedPtr<FGenericWindow>&) const override
	{
		return true;
	}

	virtual bool OnSizeChanged(const TSharedRef<FGenericWindow>&, const int32 Width, const int32 Height, bool) override
	{
		if (Width > 0 && Height > 0)
		{
			GetRenderWindow(Context).Settings.Size = { Width, Height };
		}
		return true;
	}

private:
	FContext& Context;
};

} // namespace UE::MainLoop
