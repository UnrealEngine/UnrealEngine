// Copyright Epic Games, Inc. All Rights Reserved.

#include "WasmApplication.h"
#include "WasmCursor.h"
#include "WasmInputInterface.h"
#include "HAL/OutputDevices.h"

#ifdef WASM_USE_SDL2
#include "SDL_opengl.h"
#endif


// TODO: move mouse and keyboard handlers to WasmInputInterface.cpp


DEFINE_LOG_CATEGORY_STATIC(LogWasmApplication, Log, All);

#include <emscripten/emscripten.h>
#include <emscripten/html5.h>
#include <emscripten/proxying.h>
#include "WasmJavaScriptFx.h"

static const uint32 MaxWarmUpTicks = 10;

FWasmApplication* FWasmApplication::CreateWasmApplication()
{
	return new FWasmApplication();
}

// In Wasm builds, we do not directly listen to browser window resize events in UE4 engine side,
// because we want the web page author to be able to fully control how the canvas size should react to
// when window size changes. All canvas resize operations occur by logic on the .html page, and the web
// developer should call the JavaScript function UE_JSlib.UE_CanvasSizeChanged() to report when they
// resized the canvas. This way developers can customize the logic of how the canvas should scale with
// the page based on the needs of their web site layout.
// When UE_JSlib.UE_CanvasSizeChanged() is called, it is flagged true here, and the next iteration
// of the engine renderer will apply those changes and resize the GL viewport to match.
// Note that this size change refers to a change in the WebGL render target resolution, and not a
// change in the visible CSS pixel size of the canvas DOM element (those two can be separately set and
// do not need to match). If the CSS size of the <canvas> element changes, UE4 engine does not really
// care to know, but the engine only follows size changes on the WebGL render target itself.
static volatile bool canvas_size_changed = false;

static void on_canvas_size_changed()
{	
	printf("CALLED on_canvas_size_changed\n");

	canvas_size_changed = true;
}
extern "C"
{
static EM_BOOL canvas_resized_on_fullscreen_change(int eventType, const void *reserved, void *userData)
{
	printf("RESIZE REQUEST COMPLETED\n");
	//	on_canvas_size_changed();
	return 0;
}
}
// callback from javascript.
// This callback is run when user clicks on the "Fullscreen" button on the main page. It runs on the
// main browser thread, so do not call into UE4 from this function, since that would not be thread safe.
EM_BOOL request_fullscreen_callback_browser_thread(int eventType, const EmscriptenMouseEvent* evt, void* user)
{
	printf("GOING FLULLSCREEN  !\n");
	
	EmscriptenFullscreenStrategy FSStrat{};
	FSStrat.scaleMode = EMSCRIPTEN_FULLSCREEN_SCALE_ASPECT;
	FSStrat.canvasResolutionScaleMode = EMSCRIPTEN_FULLSCREEN_CANVAS_SCALE_STDDEF;
	FSStrat.filteringMode = EMSCRIPTEN_FULLSCREEN_FILTERING_DEFAULT;
	FSStrat.canvasResizedCallback = canvas_resized_on_fullscreen_change;
	FSStrat.canvasResizedCallbackUserData = user;
//	emscripten_enter_soft_fullscreen("canvas", &FSStrat);
	emscripten_request_fullscreen_strategy("canvas", false, &FSStrat);
//	on_canvas_size_changed();
	printf("WENT FLULLSCREEN\n");
	return true;
	
#if 0
	EmscriptenFullscreenStrategy FSStrat = {};

	// Ask user HTML page to resize the canvas when entering fullscreen. (Generally users do not need
	// to do anything specific here, but one of the premade resizing scenarios below should be good enough)
	bool abortFullscreen = EM_ASM_INT({
			if (Module['UE4_resizeCanvas'])
				return Module['UE4_resizeCanvas'](/*aboutToEnterFullscreen=*/true);
			return false;
		});
	if (abortFullscreen)
	{
		// If caller returns true above, abort the initiated attempt to go to move to fullscreen mode.
		return 0;
	}

	FSStrat.scaleMode = EM_ASM_INT({ return Module['UE4_fullscreenScaleMode']; });
	FSStrat.canvasResolutionScaleMode = EM_ASM_INT({ return Module['UE4_fullscreenCanvasResizeMode']; });
	FSStrat.filteringMode = EM_ASM_INT({ return Module['UE4_fullscreenFilteringMode']; });

	// If the WebGL render target size is going to change when entering & exiting fullscreen mode, track those changes
	// to be able to resize the viewport accordingly.
	if (FSStrat.canvasResolutionScaleMode != EMSCRIPTEN_FULLSCREEN_CANVAS_SCALE_NONE)
	{
		FSStrat.canvasResizedCallback = canvas_resized_on_fullscreen_change;
	}

	// TODO: UE4_useSoftFullscreenMode does not quite work right now because the "mainarea" div on the main page
	// has margins, which cause it to not align up, so this parameter is not exposed to the main html page
	// at the moment. Also page will need to manually hook e.g. esc button to exit the soft fullscreen mode,
	// which is not added. However this could be an useful feature to add at some point in the future.
	bool softFullscreen = EM_ASM_INT({ return Module['UE4_useSoftFullscreenMode']; });
	EMSCRIPTEN_RESULT result;
	if (softFullscreen)
	{
		result = emscripten_enter_soft_fullscreen("canvas", &FSStrat);
	}
	else
	{
		result = emscripten_request_fullscreen_strategy("canvas", false /* Don't allow deferring the request */, &FSStrat);
	}

	if (result == EMSCRIPTEN_RESULT_SUCCESS)
	{
		// Force keyboard focus on the canvas, so that any other DOM elements having active input control will no longer be accepting
		// input once we are in fullscreen.
		EM_ASM({Module['canvas'].focus()});
		on_canvas_size_changed();
	}
	return 0;
#endif
}

#ifdef __EMSCRIPTEN_PTHREADS__
// Thread ID of the main UE4 application thread.
static pthread_t ue4ThreadId = 0;
#endif

EM_BOOL pointerlockchange_callback(int eventType, const EmscriptenPointerlockChangeEvent *pointerLockChangeEvent, void *userData)
{
	FWasmApplication *application = reinterpret_cast<FWasmApplication*>(userData);
	if (!application) return 0;
	application->OnPointerLockChangeEvent(eventType, pointerLockChangeEvent);
	return 0;
}

static EM_BOOL focus_callback(int eventType, const EmscriptenFocusEvent *focusEvent, void *userData)
{
	FWasmApplication *application = reinterpret_cast<FWasmApplication*>(userData);
	if (!application) return 0;
	application->OnFocusEvent(eventType, focusEvent);
	return 0;
}



EM_BOOL FWasmApplication::OnFocusEvent(int eventType, const EmscriptenFocusEvent *focusEvent)
{
	switch(eventType)
	{
	case EMSCRIPTEN_EVENT_FOCUS:
		UE_LOGF(LogWasmApplication, Verbose, "WindowFocusGained");
		MessageHandler->OnCursorSet();
		MessageHandler->OnWindowActivationChanged(ApplicationWindow, EWindowActivation::Activate);
		WarmUpTicks = 0;
		break;

	case EMSCRIPTEN_EVENT_BLUR:
		UE_LOGF(LogWasmApplication, Verbose, "WindowFocusLost");
		MessageHandler->OnWindowActivationChanged(ApplicationWindow, EWindowActivation::Deactivate);
		break;
	}
	return 0;
}

EM_BOOL FWasmApplication::OnPointerLockChangeEvent(int eventType, const EmscriptenPointerlockChangeEvent *pointerlockChange)
{
	UE_LOGF(LogWasmApplication, Verbose, "PointerLockChangeEvent: Active:%d", pointerlockChange->isActive);

	if (pointerlockChange->isActive)
	{
		MessageHandler->OnCursorSet();
		MessageHandler->OnWindowActivationChanged(ApplicationWindow, EWindowActivation::Activate);
	}
	else
	{
		MessageHandler->OnWindowActivationChanged(ApplicationWindow, EWindowActivation::Deactivate);
	}

	return EM_FALSE;
}

void SetupCallbacksOnBrowserThread(void* Args)
{
	emscripten_set_click_callback("#fullscreen_request", Args, 0, request_fullscreen_callback_browser_thread);
}

FWasmApplication::FWasmApplication()
	: GenericApplication( MakeShareable( new FWasmCursor() ) )
	, InputInterface( FWasmInputInterface::Create(MessageHandler, Cursor ) )
	, ApplicationWindow(FWasmWindow::Make())
	, WarmUpTicks(-1)
{
	// full screen will only be requested after the first click after the window gains focus.
	// the problem is that because of security/UX reasons browsers don't allow pointer lock in main loop
	// but only through callbacks generated by browser.

	// USING EMSCRIPTEN NATIVE -- impliments callbacks
	UE_LOGF(LogWasmApplication, Display, "FWasmApplication -- using emscripten native functions");

#if !ENABLE_WEBGPU_DEVTOOLS
	// @todo wasm - was pasing 0 for first param, found SDL was passing this TARGET_DOCUMENT. no idea
	emscripten_set_pointerlockchange_callback(EMSCRIPTEN_EVENT_TARGET_DOCUMENT, 0, true, pointerlockchange_callback);
#endif

//	emscripten_set_focus_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, this, 1, focus_callback);
//	emscripten_set_blur_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, this, 1, focus_callback);

//	emscripten_set_click_callback("fullscreen_request", this, 0, request_fullscreen_callback_browser_thread);
	em_proxying_queue* SystemQueue = emscripten_proxy_get_system_queue();
	pthread_t MainThreadId = emscripten_main_runtime_thread_id();

	if (!emscripten_proxy_async(SystemQueue, MainThreadId, SetupCallbacksOnBrowserThread, this))
	{
		UE_LOGF(LogWasmApplication, Fatal, "emscripten_proxy_async failed");
	}


	// Register to listen to when web developer decides to change the size of the WebGL canvas.
//	UE_EngineRegisterCanvasResizeListener(on_canvas_size_changed);
}


void FWasmApplication::SetMessageHandler( const TSharedRef< FGenericApplicationMessageHandler >& InMessageHandler )
{
	GenericApplication::SetMessageHandler(InMessageHandler);
	InputInterface->SetMessageHandler( MessageHandler );
}

void FWasmApplication::PollGameDeviceState( const float TimeDelta )
{
	InputInterface->Tick(TimeDelta);
	InputInterface->SendControllerEvents();

/*


	if ( WarmUpTicks >= 0)
		WarmUpTicks ++;


	if ( WarmUpTicks == MaxWarmUpTicks  )
	{
		// browsers don't allow locking and hiding to work independently. use warmup ticks after the application has settled
		// on its mouse lock/visibility status.  This is necessary even in cases where the game doesn't want to locking because
		// the lock status oscillates for few ticks before settling down. This causes a Browser UI pop even when we don't intend to lock.
		// see http://www.w3.org/TR/pointerlock more for information.
		if (((FWasmCursor*)Cursor.Get())->LockStatus && !((FWasmCursor*)Cursor.Get())->CursorStatus)
		{
			UE_LOGF(LogWasmApplication, Verbose, "Request pointer lock");
			emscripten_request_pointerlock ( "#canvas" , true);
		}
		else
		{
			UE_LOGF(LogWasmApplication, Verbose, "Exit pointer lock");
			//emscripten_exit_pointerlock();
		}
		WarmUpTicks = -1;
	}
*/

	// If the WebGL canvas has changed its size, pick up the changes and propagate the viewport
	// resize throughout the engine.
	if (canvas_size_changed)
	{
		canvas_size_changed = false;

		int canvas_w, canvas_h;
		emscripten_get_canvas_element_size("#canvas", &canvas_w, &canvas_h);

		printf("DETECTED CANVAS SIZE CHANGE %d x %d\n", canvas_w, canvas_h);

		UE_LOGF(LogWasmApplication, Display, "Canvas size changed: New size: %dx%d", canvas_w, canvas_h);

		FDisplayMetrics DisplayMetrics;
		FDisplayMetrics::RebuildDisplayMetrics(DisplayMetrics);

		MessageHandler->OnSizeChanged(ApplicationWindow,canvas_w,canvas_h, false);
		MessageHandler->OnResizingWindow(ApplicationWindow);
		BroadcastDisplayMetricsChanged(DisplayMetrics);
	}
}

FPlatformRect FWasmApplication::GetWorkArea( const FPlatformRect& CurrentWindow ) const
{
	return FWasmWindow::GetScreenRect();
}

void FDisplayMetrics::RebuildDisplayMetrics(FDisplayMetrics& OutDisplayMetrics)
{
	OutDisplayMetrics.PrimaryDisplayWorkAreaRect = FWasmWindow::GetScreenRect();
	OutDisplayMetrics.VirtualDisplayRect    =	OutDisplayMetrics.PrimaryDisplayWorkAreaRect;
	OutDisplayMetrics.PrimaryDisplayWidth   =	OutDisplayMetrics.PrimaryDisplayWorkAreaRect.Right;
	OutDisplayMetrics.PrimaryDisplayHeight  =	OutDisplayMetrics.PrimaryDisplayWorkAreaRect.Bottom;
	UE_LOGF(LogWasmApplication, Verbose, "GetDisplayMetrics Width:%d, Height:%d", OutDisplayMetrics.PrimaryDisplayWorkAreaRect.Right, OutDisplayMetrics.PrimaryDisplayWorkAreaRect.Bottom);

	// Apply the debug safe zones
	OutDisplayMetrics.ApplyDefaultSafeZones();
}

TSharedRef< FGenericWindow > FWasmApplication::MakeWindow()
{
	return ApplicationWindow;
}
