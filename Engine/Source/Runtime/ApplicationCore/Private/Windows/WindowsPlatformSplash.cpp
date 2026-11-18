// Copyright Epic Games, Inc. All Rights Reserved.

#include "Windows/WindowsPlatformSplash.h"
#include "AutoRTFM.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Misc/AssertionMacros.h"
#include "Math/UnrealMathUtility.h"
#include "HAL/UnrealMemory.h"
#include "CoreGlobals.h"
#include "Misc/Parse.h"
#include "Misc/EngineVersionBase.h"
#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"
#include "Misc/ScopeLock.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Internationalization/Text.h"
#include "Internationalization/Internationalization.h"
#include "Stats/Stats.h"
#include "Misc/App.h"
#include "Misc/EngineVersion.h"
#include "Misc/ScopeExit.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Paths.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Windows/WindowsApplication.h"
#include "Windows/WindowsSystemIncludes.h"

#include "Windows/AllowWindowsPlatformTypes.h"
#include "Misc/EngineBuildSettings.h"

#include <atomic>

THIRD_PARTY_INCLUDES_START
#pragma warning(push)
#pragma warning(disable:4005)
#include <dwmapi.h>
#include <strsafe.h>
#include <wincodec.h>
#pragma warning(pop)
THIRD_PARTY_INCLUDES_END

#pragma comment( lib, "windowscodecs.lib" )

#ifndef UE_WINDOWS_SPLASH_USE_TEXT_OUTLINE
#define UE_WINDOWS_SPLASH_USE_TEXT_OUTLINE (1)
#endif//UE_WINDOWS_SPLASH_USE_TEXT_OUTLINE 

#if !defined(UE_WINDOWS_SPLASH_ENABLE_DRAG)
#define UE_WINDOWS_SPLASH_ENABLE_DRAG WITH_EDITOR
#endif

static TAutoConsoleVariable<bool> CVarWindowsApplicationShowSplash(
	TEXT("WindowsApplication.ShowSplash"),
	true,
	TEXT("Whether to show the splash screen on Windows (default = true).")
);

/**
 * Splash screen functions and static globals
 */

static HANDLE GSplashScreenThread = NULL;
static HWND GSplashScreenWnd = NULL; 
static HWND GSplashScreenGuard = NULL; 
static FString GSplashScreenFileNames[ SplashImageType::NumImageTypes ];
static HBITMAP GSplashScreenBitmaps[ SplashImageType::NumImageTypes ];
static FIntPoint GSplashScreenPos[ SplashImageType::NumImageTypes ];
static FText GSplashScreenAppName;
static FText GSplashScreenText[ SplashTextType::NumTextTypes ];
static RECT GSplashScreenTextRects[ SplashTextType::NumTextTypes ];
static ESplashTextSizeType GSplashScreenTextSizes[ SplashTextType::NumTextTypes ];
static ESplashTextBrightnessType GSplashScreenTextBrightness[ SplashTextType::NumTextTypes ];
static ESplashTextFlags GSplashScreenTextFlags[ SplashTextType::NumTextTypes ];
static HFONT GSplashScreenSmallTextFontHandle = NULL;
static HFONT GSplashScreenNormalTextFontHandle = NULL;
static HFONT GSplashScreenTitleTextFontHandle = NULL;
static FCriticalSection GSplashScreenSynchronizationObject;
static HANDLE GSplashWindowCreationEvent = INVALID_HANDLE_VALUE;

/** State of the splash screen that covers the whole editor startup. Only used by the game thread, apart from the atomics and where noted. */
struct FSplashScreenStartupState
{
	/** Set by ShowEarly() until the regular Show() call has caught up with what was loaded in between. */
	bool bShownEarly = false;
	/**
	 * Set by ShowEarly() if the process is expected to become DPI aware, which FSlateApplication::InitHighDPI() only does later on.
	 * The early splash screen is then created DPI aware too, as Windows would otherwise scale it up at first and shrink it afterwards.
	 * Read by the splash thread before it creates the window.
	 */
	bool bEarlyHighDPI = false;
	/**
	 * True while the early splash screen shows the name, version and image that the previous startup ended up with, or no name and
	 * version if those aren't known. A plugin usually sets its own later on; the regular Show() applies the defaults if none did.
	 */
	bool bBrandingPending = false;
	/** The version that the regular Show() applies if no plugin set one. */
	FText DefaultVersionInfo;
	/** True while the splash screen covers the editor startup. It then shows the time elapsed and left, and closing it exits the process. */
	std::atomic<bool> bIsStartupSplash = false;
	/** How long the editor startup is expected to take, zero if unknown. Only written while the splash thread isn't running. */
	double SecondsEstimate = 0.0;
	/** Set when the user closes the startup splash screen. The game thread then exits the process the next time it calls in here, or a timer does. */
	std::atomic<bool> bCloseRequested = false;
	/** Set when a prompt was up during the startup. Its duration isn't saved, as the time the user took to answer says nothing about the next startup. */
	std::atomic<bool> bWasPrompted = false;
	/** Where the time elapsed and left is drawn. Only used by the splash thread. */
	RECT TimeLeftRect = {};
	FDelegateHandle EndFrameHandle;
	FDelegateHandle PreExitHandle;
};
static FSplashScreenStartupState GSplashScreenStartup;
static constexpr UINT_PTR GSplashScreenRepaintTimerId = 1;
static constexpr UINT_PTR GSplashScreenForceExitTimerId = 2;

/** The message box that the game thread is showing, if any. Those have no parent, so nothing else keeps them above the splash screen. */
static HWND FindGameThreadMessageBox()
{
	HWND PromptWindow = nullptr;
	EnumThreadWindows(GGameThreadId, [](HWND Window, LPARAM Param) -> BOOL
	{
		TCHAR ClassName[16];
		if (IsWindowVisible(Window) && GetClassNameW(Window, ClassName, UE_ARRAY_COUNT(ClassName)) && FCString::Strcmp(ClassName, TEXT("#32770")) == 0)
		{
			*reinterpret_cast<HWND*>(Param) = Window;
			return 0;
		}
		return 1;
	}, reinterpret_cast<LPARAM>(&PromptWindow));
	return PromptWindow;
}

/** Game thread file writes are synchronous, so none of them is cut short when the game thread exits from one of its calls into the splash screen. */
static void ExitOnGameThreadIfSplashScreenWasClosed()
{
	if (GSplashScreenStartup.bCloseRequested && IsInGameThread())
	{
		// The game thread is busy loading and can't shut down until it is done, and there is no work to lose yet
		FPlatformMisc::RequestExitWithStatus(true, 0, TEXT("Startup splash screen closed"));
	}
}

static FString GetStartupTimesFilename()
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Splash"), FString::Printf(TEXT("%s-StartupTimes.txt"), FPlatformProcess::ExecutableName()));
}

/** Durations in seconds of the most recent editor startups, oldest first. */
static TArray<double> LoadStartupTimes()
{
	TArray<FString> Lines;
	FFileHelper::LoadFileToStringArray(Lines, *GetStartupTimesFilename());

	TArray<double> StartupTimes;
	for (const FString& Line : Lines)
	{
		const double StartupTime = FCString::Atod(*Line);
		if (StartupTime > 0.0)
		{
			StartupTimes.Add(StartupTime);
		}
	}
	return StartupTimes;
}

static void SaveStartupTime(double StartupTime)
{
	constexpr int32 MaxStartupTimes = 5;
	TArray<double> StartupTimes = LoadStartupTimes();
	StartupTimes.Add(StartupTime);
	StartupTimes.RemoveAt(0, FMath::Max(0, StartupTimes.Num() - MaxStartupTimes));

	TArray<FString> Lines;
	for (const double RecentStartupTime : StartupTimes)
	{
		Lines.Add(FString::Printf(TEXT("%.1f"), RecentStartupTime));
	}
	FFileHelper::SaveStringArrayToFile(Lines, *GetStartupTimesFilename());
}

static FString GetBrandingFilename()
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Splash"), FString::Printf(TEXT("%s-Branding.txt"), FPlatformProcess::ExecutableName()));
}

/** Remembers what the splash screen ended up showing, for the next early splash screen. */
static void SaveBranding()
{
	const TArray<FString> Lines =
	{
		FEngineVersion::Current().ToString(),
		GSplashScreenText[SplashTextType::GameName].ToString(),
		GSplashScreenText[SplashTextType::VersionInfo1].ToString(),
		GSplashScreenFileNames[SplashImageType::Background]
	};
	FFileHelper::SaveStringArrayToFile(Lines, *GetBrandingFilename());
}

/**
 * Gets what SaveBranding() remembered. The name and version are empty and the image is left as it is if there is nothing, if it is
 * from another build, as the version text differs between builds, or if the image no longer exists.
 */
static void LoadBranding(FText& OutAppName, FText& OutVersionInfo, FString& InOutSplashPath)
{
	OutAppName = FText::GetEmpty();
	OutVersionInfo = FText::GetEmpty();

	TArray<FString> Lines;
	FFileHelper::LoadFileToStringArray(Lines, *GetBrandingFilename());
	if (Lines.Num() == 4 && Lines[0] == FEngineVersion::Current().ToString() && FPaths::FileExists(Lines[3]))
	{
		OutAppName = FText::FromString(Lines[1]);
		OutVersionInfo = FText::FromString(Lines[2]);
		InOutSplashPath = Lines[3];
	}
}

/** The median of the recent startups, so that a single unusually slow one doesn't skew the estimate. */
static double EstimateStartupSeconds()
{
	TArray<double> StartupTimes = LoadStartupTimes();
	StartupTimes.Sort();
	return StartupTimes.IsEmpty() ? 0.0 : StartupTimes[StartupTimes.Num() / 2];
}

/** Whole seconds until the editor startup is expected to finish, zero once it is overdue or if that is unknown. */
static int32 GetStartupSecondsLeft()
{
	return FMath::Max(0, FMath::CeilToInt32(GSplashScreenStartup.SecondsEstimate - (FPlatformTime::Seconds() - GStartTime)));
}


/**
 * Window's proc for splash screen
 */
LRESULT CALLBACK SplashScreenWindowProc(HWND hWnd, uint32 message, WPARAM wParam, LPARAM lParam)
{
	HDC hdc;
	PAINTSTRUCT ps;

	switch( message )
	{
		case WM_PAINT:
			{
				// We can continue to receive messages for a period after we've torn down the bitmap resource
				if (!GSplashScreenBitmaps[SplashImageType::Background])
				{
					return 0;
				}

				hdc = BeginPaint(hWnd, &ps);

				{
					// Take a critical section since another thread may be trying to set a splash text or image
					FScopeLock ScopeLock( &GSplashScreenSynchronizationObject );

					// Draw splash bitmap
					for (int32 i = 0; i < SplashImageType::NumImageTypes; ++i)
					{
						if (HBITMAP BitmapHandle = GSplashScreenBitmaps[i])
						{
							const FIntPoint Pos = GSplashScreenPos[i];
							DrawState(hdc, DSS_NORMAL, NULL, (LPARAM)BitmapHandle, 0, Pos.X, Pos.Y, 0, 0, DST_BITMAP);
						}
					}

					// Draw splash text
					for( int32 CurTypeIndex = 0; CurTypeIndex < SplashTextType::NumTextTypes; ++CurTypeIndex )
					{
						const FText& SplashText = GSplashScreenText[ CurTypeIndex ];
						const RECT& TextRect = GSplashScreenTextRects[ CurTypeIndex ];

						if( !SplashText.IsEmpty() )
						{
							if ( GSplashScreenTextSizes[CurTypeIndex] == ESplashTextSizeType::Normal )
							{
								SelectObject( hdc, GSplashScreenNormalTextFontHandle );
							}
							else if ( GSplashScreenTextSizes[CurTypeIndex] == ESplashTextSizeType::Title )
							{
								SelectObject( hdc, GSplashScreenTitleTextFontHandle );
							}
							else
							{
								SelectObject( hdc, GSplashScreenSmallTextFontHandle );
							}

							// Alignment
							SetTextAlign( hdc, TA_LEFT | TA_TOP | TA_NOUPDATECP );

							SetBkColor( hdc, 0x00000000 );
							SetBkMode( hdc, TRANSPARENT );

							RECT ClientRect;
							GetClientRect( hWnd, &ClientRect );

							FString String = SplashText.ToString();
							const ESplashTextFlags TextFlags = GSplashScreenTextFlags[CurTypeIndex];

#if UE_WINDOWS_SPLASH_USE_TEXT_OUTLINE
							// Draw background text passes
							const int32 NumBGPasses = 8;
							for( int32 CurBGPass = 0; CurBGPass < NumBGPasses; ++CurBGPass )
							{
								int32 BGXOffset, BGYOffset;
								switch( CurBGPass )
								{
									default:
									case 0:	BGXOffset = -1; BGYOffset =  0; break;
									case 1:	BGXOffset = -1; BGYOffset = -1; break;
									case 2:	BGXOffset =  0; BGYOffset = -1; break;
									case 3:	BGXOffset =  1; BGYOffset = -1; break;
									case 4:	BGXOffset =  1; BGYOffset =  0; break;
									case 5:	BGXOffset =  1; BGYOffset =  1; break;
									case 6:	BGXOffset =  0; BGYOffset =  1; break;
									case 7:	BGXOffset = -1; BGYOffset =  1; break;
								}

								SetTextColor( hdc, 0x00000000 );

								RECT OffsetRect = RECT(
									TextRect.left + BGXOffset,
									TextRect.top + BGYOffset,
									TextRect.right + BGXOffset,
									TextRect.bottom + BGYOffset
								);

								if (EnumHasAllFlags(TextFlags, ESplashTextFlags::WordWrap))
								{
									DrawTextW(hdc, *String, String.Len(), &OffsetRect, DT_WORDBREAK | DT_LEFT | DT_TOP | DT_NOPREFIX);
								}
								else
								{
									TextOut(hdc, OffsetRect.left, OffsetRect.top, *String, String.Len());
								}
							}
#endif // UE_WINDOWS_SPLASH_USE_TEXT_OUTLINE
							
							// Draw foreground text pass
							if( GSplashScreenTextBrightness[CurTypeIndex] == ESplashTextBrightnessType::Low )
							{
								SetTextColor( hdc, RGB(160, 160, 160) );
							}
							else if( GSplashScreenTextBrightness[CurTypeIndex] == ESplashTextBrightnessType::Medium )
							{
								SetTextColor( hdc, RGB(180, 180, 180) );
							}
							else
							{
								SetTextColor(hdc, RGB(255, 255, 255));
							}

							if (EnumHasAllFlags(TextFlags, ESplashTextFlags::WordWrap))
							{
								RECT DrawRect = TextRect;
								DrawTextW(hdc, *String, String.Len(), &DrawRect, DT_WORDBREAK | DT_LEFT | DT_TOP);
							}
							else
							{
								TextOut(hdc, TextRect.left, TextRect.top, *String, String.Len());
							}
						}
					}

					if (GSplashScreenStartup.bIsStartupSplash)
					{
						// Passed as text, because formatting a number reads the current culture and the game thread sets that, without
						// a lock, while the early splash screen is up
						const FText SecondsElapsed = FText::AsCultureInvariant(FString::FromInt(FMath::FloorToInt32(FPlatformTime::Seconds() - GStartTime)));
						const int32 SecondsLeft = GetStartupSecondsLeft();
						const FString TimeLeft = (SecondsLeft > 0
							? FText::Format(NSLOCTEXT("UnrealEd", "SplashScreen_StartupElapsedAndLeft", "{0}s elapsed - {1}s estimated left"), SecondsElapsed, FText::AsCultureInvariant(FString::FromInt(SecondsLeft)))
							: FText::Format(NSLOCTEXT("UnrealEd", "SplashScreen_StartupElapsed", "{0}s elapsed"), SecondsElapsed)).ToString();

						SelectObject(hdc, GSplashScreenNormalTextFontHandle);
						SetBkMode(hdc, TRANSPARENT);

						const auto DrawTimeLeft = [hdc, &TimeLeft](int32 OffsetX, int32 OffsetY, COLORREF Color)
						{
							// One pixel smaller than the rect that gets invalidated, to leave room for the outline
							RECT DrawRect = GSplashScreenStartup.TimeLeftRect;
							InflateRect(&DrawRect, -1, -1);
							OffsetRect(&DrawRect, OffsetX, OffsetY);
							SetTextColor(hdc, Color);
							DrawTextW(hdc, *TimeLeft, TimeLeft.Len(), &DrawRect, DT_RIGHT | DT_SINGLELINE | DT_NOPREFIX);
						};

#if UE_WINDOWS_SPLASH_USE_TEXT_OUTLINE
						for (int32 OutlinePass = 0; OutlinePass < 9; ++OutlinePass)
						{
							DrawTimeLeft(OutlinePass % 3 - 1, OutlinePass / 3 - 1, RGB(0, 0, 0));
						}
#endif // UE_WINDOWS_SPLASH_USE_TEXT_OUTLINE
						DrawTimeLeft(0, 0, RGB(160, 160, 160));
					}
				}

				EndPaint(hWnd, &ps);
			}
			break;

		case WM_TIMER:
			if (wParam == GSplashScreenForceExitTimerId)
			{
				// The game thread didn't call in here in time, so it is in one long operation. FPlatformMisc::RequestExitWithStatus()
				// isn't for this thread, as it runs the shutdown delegates while the game thread is still loading.
				UE_LOGF(LogInit, Log, "Startup splash screen closed, terminating the process");
				if (GLog)
				{
					GLog->Flush();
				}
				TerminateProcess(GetCurrentProcess(), 0);
			}
			if (FindGameThreadMessageBox())
			{
				GSplashScreenStartup.bWasPrompted = true;
			}
			InvalidateRect(hWnd, &GSplashScreenStartup.TimeLeftRect, false);
			break;

		case WM_ACTIVATE:
			// The splash screen is larger than a message box and would cover it, which looks like a hung startup
			if (LOWORD(wParam) != WA_INACTIVE)
			{
				if (const HWND PromptWindow = FindGameThreadMessageBox())
				{
					SetForegroundWindow(PromptWindow);
				}
			}
			break;

		case WM_CLOSE:
			if (GSplashScreenStartup.bIsStartupSplash)
			{
				// Hide() clears the flag before it closes the window, so this is the user closing it, e.g. from the taskbar.
				// The window is kept, hidden, for the timer that exits the process if the game thread doesn't get to it first.
				if (!GSplashScreenStartup.bCloseRequested.exchange(true))
				{
					constexpr uint32 ForceExitDelayMs = 1000;
					ShowWindow(hWnd, SW_HIDE);
					SetTimer(hWnd, GSplashScreenForceExitTimerId, ForceExitDelayMs, nullptr);
				}
				return 0;
			}
			return DefWindowProc(hWnd, message, wParam, lParam);

		case WM_DESTROY:
			PostQuitMessage(0);
			break;

#if UE_WINDOWS_SPLASH_ENABLE_DRAG
		case WM_NCHITTEST:
			{
				// Report client area as non-client area to allow dragging the splashscreen around.
				LRESULT Result = DefWindowProc(hWnd, message, wParam, lParam);
				if (Result == HTCLIENT)
				{
					Result = HTCAPTION;
				}
				return Result;
			}
#endif

		default:
			return DefWindowProc(hWnd, message, wParam, lParam);
	}

	return 0;
}

/**
 * Helper function to load the splash screen bitmap
 * This replaces the old win32 api call to ::LoadBitmap which couldn't handle more modern BMP formats containing
 *  - colour space information or newer format extensions.
 * This code is largely taken from the WicViewerGDI sample provided by Microsoft on MSDN.
 */
HBITMAP LoadSplashBitmap(SplashImageType::Type Type)
{
	if (GSplashScreenFileNames[Type].IsEmpty())
	{
		return nullptr;
	}

	HRESULT hr = CoInitialize(NULL);

	// The factory pointer
	IWICImagingFactory *Factory = NULL;

	// Create the COM imaging factory
	hr = CoCreateInstance(
		CLSID_WICImagingFactory,
		NULL,
		CLSCTX_INPROC_SERVER,
		IID_PPV_ARGS(&Factory)
		);

	// Decode the source image to IWICBitmapSource
	IWICBitmapDecoder *Decoder = NULL;

	// Create a decoder
	hr = Factory->CreateDecoderFromFilename(
		(LPCTSTR)*GSplashScreenFileNames[Type], // Image to be decoded
		NULL,                            // Do not prefer a particular vendor
		GENERIC_READ,                    // Desired read access to the file
		WICDecodeMetadataCacheOnDemand,  // Cache metadata when needed
		&Decoder                        // Pointer to the decoder
		);

	IWICBitmapFrameDecode *Frame = NULL;

	// Retrieve the first frame of the image from the decoder
	if (SUCCEEDED(hr))
	{
		hr = Decoder->GetFrame(0, &Frame);
	}

	// Retrieve IWICBitmapSource from the frame
	IWICBitmapSource *OriginalBitmapSource = NULL;
	if (SUCCEEDED(hr))
	{
		hr = Frame->QueryInterface( IID_IWICBitmapSource, reinterpret_cast<void **>(&OriginalBitmapSource));
	}

	IWICBitmapSource *ToRenderBitmapSource = NULL;

	// convert the pixel format
	if (SUCCEEDED(hr))
	{
		IWICFormatConverter *Converter = NULL;

		hr = Factory->CreateFormatConverter(&Converter);

		// Format convert to 32bppBGR
		if (SUCCEEDED(hr))
		{
			hr = Converter->Initialize(
				Frame,                          // Input bitmap to convert
				GUID_WICPixelFormat32bppBGR,     // Destination pixel format
				WICBitmapDitherTypeNone,         // Specified dither patterm
				NULL,                            // Specify a particular palette 
				0.f,                             // Alpha threshold
				WICBitmapPaletteTypeCustom       // Palette translation type
				);

			// Store the converted bitmap if successful
			if (SUCCEEDED(hr))
			{
				hr = Converter->QueryInterface(IID_PPV_ARGS(&ToRenderBitmapSource));
			}
		}

		Converter->Release();
	}

	// Create a DIB from the converted IWICBitmapSource
	HBITMAP hDIBBitmap = 0;
	if (SUCCEEDED(hr))
	{
		// Get image attributes and check for valid image
		UINT width = 0;
		UINT height = 0;

		void *ImageBits = NULL;
	
		// Check BitmapSource format
		WICPixelFormatGUID pixelFormat;
		hr = ToRenderBitmapSource->GetPixelFormat(&pixelFormat);

		if (SUCCEEDED(hr))
		{
			hr = (pixelFormat == GUID_WICPixelFormat32bppBGR) ? S_OK : E_FAIL;
		}

		if (SUCCEEDED(hr))
		{
			hr = ToRenderBitmapSource->GetSize(&width, &height);
		}

		// Create a DIB section based on Bitmap Info
		// BITMAPINFO Struct must first be setup before a DIB can be created.
		// Note that the height is negative for top-down bitmaps
		if (SUCCEEDED(hr))
		{
			BITMAPINFO bminfo;
			ZeroMemory(&bminfo, sizeof(bminfo));
			bminfo.bmiHeader.biSize         = sizeof(BITMAPINFOHEADER);
			bminfo.bmiHeader.biWidth        = width;
			bminfo.bmiHeader.biHeight       = -(LONG)height;
			bminfo.bmiHeader.biPlanes       = 1;
			bminfo.bmiHeader.biBitCount     = 32;
			bminfo.bmiHeader.biCompression  = BI_RGB;

			// Get a DC for the full screen
			HDC hdcScreen = GetDC(NULL);

			hr = hdcScreen ? S_OK : E_FAIL;

			// Release the previously allocated bitmap 
			if (SUCCEEDED(hr))
			{
				if (hDIBBitmap)
				{
					ensure(DeleteObject(hDIBBitmap));
				}

				hDIBBitmap = CreateDIBSection(hdcScreen, &bminfo, DIB_RGB_COLORS, &ImageBits, NULL, 0);

				ReleaseDC(NULL, hdcScreen);

				hr = hDIBBitmap ? S_OK : E_FAIL;
			}
		}

		UINT cbStride = 0;
		if (SUCCEEDED(hr))
		{
			// Size of a scan line represented in bytes: 4 bytes each pixel
			hr = UIntMult(width, sizeof(DWORD), &cbStride);
		}
	
		UINT cbImage = 0;
		if (SUCCEEDED(hr))
		{
			// Size of the image, represented in bytes
			hr = UIntMult(cbStride, height, &cbImage);
		}

		// Extract the image into the HBITMAP    
		if (SUCCEEDED(hr) && ToRenderBitmapSource)
		{
			hr = ToRenderBitmapSource->CopyPixels(
				NULL,
				cbStride,
				cbImage, 
				reinterpret_cast<BYTE *> (ImageBits));
		}

		// Image Extraction failed, clear allocated memory
		if (FAILED(hr) && hDIBBitmap)
		{
			ensure(DeleteObject(hDIBBitmap));
			hDIBBitmap = NULL;
		}
	}

	if ( OriginalBitmapSource )
	{
		OriginalBitmapSource->Release();
	}

	if ( ToRenderBitmapSource )
	{
		ToRenderBitmapSource->Release();
	}

	if ( Decoder )
	{
		Decoder->Release();
	}

	if ( Frame )
	{
		Frame->Release();
	}

	if ( Factory )
	{
		Factory->Release();
	}

	return hDIBBitmap;
}

/**
 * Splash screen thread entry function
 */
uint32 WINAPI StartSplashScreenThread( LPVOID unused )
{
	WNDCLASS wc;
	wc.style       = CS_HREDRAW | CS_VREDRAW; 
	wc.lpfnWndProc = (WNDPROC) SplashScreenWindowProc; 
	wc.cbClsExtra  = 0; 
	wc.cbWndExtra  = 0; 
	wc.hInstance   = hInstance; 

	wc.hIcon       = LoadIcon(hInstance, MAKEINTRESOURCE(FPlatformApplicationMisc::GetAppIcon()));
	if(wc.hIcon == NULL)
	{
		wc.hIcon   = LoadIcon((HINSTANCE) NULL, IDI_APPLICATION); 
	}

	wc.hCursor     = LoadCursor((HINSTANCE) NULL, IDC_ARROW); 
	wc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
	wc.lpszMenuName  = NULL;
	wc.lpszClassName = TEXT("SplashScreenClass"); 

	BITMAP bm;
	FMemory::Memzero(bm);

	const bool bAllowFading = false;
	{
		// Ensure that once this scope exits, we signal the main thread that the code constructing the splash window was executed (successfully or not)
		// so the main thread can read GSplashScreenWnd value and act properly to resume the execution.
		ON_SCOPE_EXIT { ::SetEvent(GSplashWindowCreationEvent); };
	
		if(!RegisterClass(&wc)) 
		{
			return 0; 
		} 

		// A window gets the DPI awareness of the thread that creates it
		if (GSplashScreenStartup.bEarlyHighDPI)
		{
			SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE);
		}

		// Load splash screen image, display it and handle all window's messages
		{
			// RegisterUserSplashImage() can be called while this thread is starting, and may have loaded its image already
			FScopeLock ScopeLock(&GSplashScreenSynchronizationObject);
			for (int32 i = 0; i < SplashImageType::NumImageTypes; ++i)
			{
				if (!GSplashScreenBitmaps[i])
				{
					GSplashScreenBitmaps[i] = LoadSplashBitmap(static_cast<SplashImageType::Type>(i));
				}
			}
		}

		if (GSplashScreenBitmaps[SplashImageType::Background])
		{
			GetObjectW(GSplashScreenBitmaps[SplashImageType::Background], sizeof(bm), &bm);
			const int32 WindowWidth = bm.bmWidth;
			const int32 WindowHeight = bm.bmHeight;
			int32 ScreenPosX = (GetSystemMetrics(SM_CXSCREEN) - WindowWidth) / 2;
			int32 ScreenPosY = (GetSystemMetrics(SM_CYSCREEN) - WindowHeight) / 2;

			// Force the editor splash screen to show up in the taskbar and alt-tab lists
			uint32 dwWindowStyle = GIsEditor ? WS_EX_APPWINDOW : WS_EX_TOOLWINDOW;
			if( bAllowFading )
			{
				dwWindowStyle |= WS_EX_LAYERED;
			}

			GSplashScreenWnd = CreateWindowEx(
				dwWindowStyle,
				wc.lpszClassName, 
				TEXT("SplashScreen"),
				WS_POPUP,
				ScreenPosX,
				ScreenPosY,
				WindowWidth,
				WindowHeight,
				(HWND) NULL,
				(HMENU) NULL,
				hInstance,
				(LPVOID) NULL);

#if defined(NTDDI_WIN10_CO) && WDK_NTDDI_VERSION >= NTDDI_WIN10_CO
			// Enable W11 window style (drop shadow, thin border, slightly rounded)
			constexpr DWM_WINDOW_CORNER_PREFERENCE Corners = DWMWCP_ROUND;
			DwmSetWindowAttribute(GSplashScreenWnd, DWMWA_WINDOW_CORNER_PREFERENCE, &Corners, sizeof(Corners));
#endif
		}
	}

	if (GSplashScreenWnd) // also implies GSplashScreenBitmap is not null.
	{
		check(GSplashScreenBitmaps[SplashImageType::Background]);
		if (bAllowFading)
		{
			// Set window to fully transparent to start out
			SetLayeredWindowAttributes( GSplashScreenWnd, 0, 0, LWA_ALPHA );
		}

		// Setup font
		{
			HFONT SystemFontHandle = ( HFONT )GetStockObject( DEFAULT_GUI_FONT );

			// Create small font
			{
				LOGFONT MyFont;
				FMemory::Memzero( &MyFont, sizeof( MyFont ) );
				GetObjectW( SystemFontHandle, sizeof( MyFont ), &MyFont );
				MyFont.lfHeight = 11;
				MyFont.lfQuality = CLEARTYPE_QUALITY;
				//StringCchCopy(MyFont.lfFaceName, LF_FACESIZE, TEXT("Roboto"));
				GSplashScreenSmallTextFontHandle = CreateFontIndirect( &MyFont );
				if( GSplashScreenSmallTextFontHandle == NULL )
				{
					// Couldn't create font, so just use a system font
					GSplashScreenSmallTextFontHandle = SystemFontHandle;
				}
			}

			// Create normal font
			{
				LOGFONT MyFont;
				FMemory::Memzero( &MyFont, sizeof( MyFont ) );
				GetObjectW( SystemFontHandle, sizeof( MyFont ), &MyFont );
				MyFont.lfHeight = 12;
				MyFont.lfQuality = CLEARTYPE_QUALITY;
			//	StringCchCopy(MyFont.lfFaceName, LF_FACESIZE, TEXT("Roboto"));
				GSplashScreenNormalTextFontHandle = CreateFontIndirect( &MyFont );
				if( GSplashScreenNormalTextFontHandle == NULL )
				{
					// Couldn't create font, so just use a system font
					GSplashScreenNormalTextFontHandle = SystemFontHandle;
				}
			}

			// Create title font
			{
				LOGFONT MyFont;
				FMemory::Memzero(&MyFont, sizeof( MyFont ));
				GetObjectW(SystemFontHandle, sizeof( MyFont ), &MyFont);
				MyFont.lfHeight = GIsEditor ? 18 : 28;
				MyFont.lfWeight = FW_BOLD;
				MyFont.lfQuality = CLEARTYPE_QUALITY;
			//	StringCchCopy(MyFont.lfFaceName, LF_FACESIZE, TEXT("Roboto"));
				GSplashScreenTitleTextFontHandle = CreateFontIndirect(&MyFont);
				if ( GSplashScreenTitleTextFontHandle == NULL )
				{
					// Couldn't create font, so just use a system font
					GSplashScreenTitleTextFontHandle = SystemFontHandle;
				}
			}
		}

		// Setup bounds for game name

		if (GIsEditor)
		{
			GSplashScreenTextRects[SplashTextType::GameName].top = bm.bmHeight - 60;
			GSplashScreenTextRects[SplashTextType::GameName].bottom = bm.bmHeight - 45;
			GSplashScreenTextRects[SplashTextType::GameName].left = 10;
			GSplashScreenTextRects[SplashTextType::GameName].right = bm.bmWidth - 20;
		}
		else
		{
			GSplashScreenTextRects[SplashTextType::GameName].top = bm.bmHeight - 45;
			GSplashScreenTextRects[SplashTextType::GameName].bottom = bm.bmHeight - 6;
			GSplashScreenTextRects[SplashTextType::GameName].left = 10;
			GSplashScreenTextRects[SplashTextType::GameName].right = bm.bmWidth - 20;
		}

		GSplashScreenTextSizes[ SplashTextType::GameName ] = ESplashTextSizeType::Title;
		GSplashScreenTextBrightness[ SplashTextType::GameName ] = ESplashTextBrightnessType::High;
		
		// Setup bounds for version info text 1
		GSplashScreenTextRects[ SplashTextType::VersionInfo1 ].top = bm.bmHeight - 40;
		GSplashScreenTextRects[ SplashTextType::VersionInfo1 ].bottom = bm.bmHeight - 20;
		GSplashScreenTextRects[ SplashTextType::VersionInfo1 ].left = 10;
		GSplashScreenTextRects[ SplashTextType::VersionInfo1 ].right = bm.bmWidth - 20;
		GSplashScreenTextSizes[ SplashTextType::VersionInfo1 ] = ESplashTextSizeType::Normal;
		GSplashScreenTextBrightness[ SplashTextType::VersionInfo1 ] = ESplashTextBrightnessType::Low;

		// Setup bounds for copyright info text
		GSplashScreenTextRects[ SplashTextType::CopyrightInfo ].top = bm.bmHeight - 16;
		GSplashScreenTextRects[ SplashTextType::CopyrightInfo ].bottom = bm.bmHeight - 6;
		GSplashScreenTextRects[ SplashTextType::CopyrightInfo ].left = bm.bmWidth - 180;
		GSplashScreenTextRects[ SplashTextType::CopyrightInfo ].right = bm.bmWidth - 20;
		GSplashScreenTextSizes[ SplashTextType::CopyrightInfo ] = ESplashTextSizeType::Small;
		GSplashScreenTextBrightness[ SplashTextType::CopyrightInfo ] = ESplashTextBrightnessType::Low;

		// Setup bounds for startup progress text
		GSplashScreenTextRects[ SplashTextType::StartupProgress ].top = bm.bmHeight - 20;
		GSplashScreenTextRects[ SplashTextType::StartupProgress ].bottom = bm.bmHeight;
		GSplashScreenTextRects[ SplashTextType::StartupProgress ].left = 10;
		GSplashScreenTextRects[ SplashTextType::StartupProgress ].right = bm.bmWidth - 20;
		GSplashScreenTextSizes[ SplashTextType::StartupProgress ] = ESplashTextSizeType::Normal;
		GSplashScreenTextBrightness[ SplashTextType::StartupProgress ] = ESplashTextBrightnessType::Low;

		// Setup bounds for the startup time text, right-aligned on the version info line and clear of the logos in the corner of the stock images
		GSplashScreenStartup.TimeLeftRect.top = bm.bmHeight - 40;
		GSplashScreenStartup.TimeLeftRect.bottom = bm.bmHeight - 20;
		GSplashScreenStartup.TimeLeftRect.left = bm.bmWidth / 3;
		GSplashScreenStartup.TimeLeftRect.right = bm.bmWidth - 110;
		if (GSplashScreenStartup.bIsStartupSplash)
		{
			constexpr uint32 RepaintIntervalMs = 250;
			SetTimer(GSplashScreenWnd, GSplashScreenRepaintTimerId, RepaintIntervalMs, nullptr);
		}

		SetWindowText(GSplashScreenWnd, *GSplashScreenAppName.ToString());
		ShowWindow(GSplashScreenWnd, SW_SHOW); 
		UpdateWindow(GSplashScreenWnd); 
		 
		const double FadeStartTime = FPlatformTime::Seconds();
		const float FadeDuration = 0.2f;
		int32 CurrentOpacityByte = 0;

		MSG message;
		bool bIsSplashFinished = false;
		while (!bIsSplashFinished)
		{
			if( PeekMessage(&message, NULL, 0, 0, PM_REMOVE) )
			{
				TranslateMessage(&message);
				DispatchMessage(&message);

				if( message.message == WM_QUIT )
				{
					bIsSplashFinished = true;
				}
			}

			// Update window opacity
			CA_SUPPRESS(6239)
			if( bAllowFading && CurrentOpacityByte < 255 )
			{
				// Set window to fully transparent to start out
				const float TimeSinceFadeStart = (float)( FPlatformTime::Seconds() - FadeStartTime );
				const float FadeAmount = FMath::Clamp( TimeSinceFadeStart / FadeDuration, 0.0f, 1.0f );
				const int32 NewOpacityByte = (int32)(255 * FadeAmount);
				if( NewOpacityByte != CurrentOpacityByte )
				{
					CurrentOpacityByte = NewOpacityByte;
					SetLayeredWindowAttributes( GSplashScreenWnd, 0, (BYTE)CurrentOpacityByte, LWA_ALPHA );
				}

				// We're still fading, but still yield a timeslice
				FPlatformProcess::Sleep( 0.0f );
			}
			else
			{
				// Give up some time
				FPlatformProcess::Sleep( 1.0f / 60.0f );
			}
		}

		for (int32 i = 0; i < SplashImageType::NumImageTypes; ++i)
		{
			if (GSplashScreenBitmaps[i])
			{
				ensure(DeleteObject(GSplashScreenBitmaps[i]));
				GSplashScreenBitmaps[i] = NULL;
			}
		}
	}

	UnregisterClass(wc.lpszClassName, hInstance);
	return 0;
}

/**
 * Sets the text displayed on the splash screen (for startup/loading progress)
 *
 * @param	InType		Type of text to change
 * @param	InText		Text to display
 */
static void StartSetSplashText( const SplashTextType::Type InType, const FText& InText )
{
	// If we've already been set don't init the string with the default
	if (GSplashScreenText[InType].IsEmpty())
	{
		// Only allow copyright text displayed while loading the game.  Editor displays all.
		GSplashScreenText[InType] = InText;
	}
}

void FWindowsPlatformSplash::Show()
{
	if (GSplashScreenStartup.bShownEarly)
	{
		GSplashScreenStartup.bShownEarly = false;

		if (GSplashScreenStartup.bBrandingPending)
		{
			GSplashScreenStartup.bBrandingPending = false;
			SetSplashText(SplashTextType::GameName, GSplashScreenAppName);
			SetSplashText(SplashTextType::VersionInfo1, GSplashScreenStartup.DefaultVersionInfo);
		}

		// Start over if config or a plugin has since turned the splash screen off or changed its image, or if the process didn't
		// end up with the DPI awareness that the early splash screen was created for
		const bool bIsHighDPI = GetAwarenessFromDpiAwarenessContext(GetThreadDpiAwarenessContext()) == DPI_AWARENESS_PER_MONITOR_AWARE;
		const bool bWasHighDPI = GSplashScreenStartup.bEarlyHighDPI;
		GSplashScreenStartup.bEarlyHighDPI = false;
		FString SplashPath;
		bool bIsCustom;
		if (!CVarWindowsApplicationShowSplash->GetBool()
			|| !GetSplashPath(GIsEditor ? TEXT("EdSplash") : TEXT("Splash"), SplashPath, bIsCustom)
			|| SplashPath != GSplashScreenFileNames[SplashImageType::Background]
			|| bIsHighDPI != bWasHighDPI)
		{
			Hide();
		}
		else if (GSplashScreenWnd)
		{
			// Localization has been loaded since, which the texts pick up when they are next drawn
			SetWindowText(GSplashScreenWnd, *GSplashScreenAppName.ToString());
			InvalidateRect(GSplashScreenWnd, nullptr, false);
		}
	}

	if(!GSplashScreenThread && FParse::Param(FCommandLine::Get(),TEXT("NOSPLASH")) != true && CVarWindowsApplicationShowSplash->GetBool() && IsSplashAllowed())
	{
		const FText GameName = FText::FromString( FApp::GetProjectName() );

		const TCHAR* SplashImage = GIsEditor ?  TEXT("EdSplash") : TEXT("Splash");

		// make sure a splash was found
		FString SplashPath;
		bool IsCustom;
		if ( GetSplashPath(SplashImage, SplashPath, IsCustom ) == true )
		{
			// Don't set the game name if the splash screen is custom.
		
			// In the editor, we'll display loading info
			if( GIsEditor )
			{
				// Set initial startup progress info
				{
					StartSetSplashText( SplashTextType::StartupProgress,
						NSLOCTEXT("UnrealEd", "SplashScreen_InitialStartupProgress", "Loading..." ) );
				}

				// Set version info
				{
					const FText Version = FText::FromString( FEngineVersion::Current().ToString( FEngineBuildSettings::IsPerforceBuild() ? EVersionComponent::Branch : EVersionComponent::Patch ) );

					FText AppName;
					FText VersionInfo = FText::Format(NSLOCTEXT("UnrealEd", "UnrealEdTitleWithVersion_F", "Unreal Editor {0}"), Version);
					if( GameName.IsEmpty() )
					{
						AppName = NSLOCTEXT( "UnrealEd", "UnrealEdTitleNoGameName_F", "Unreal Editor" );
					}
					else
					{
						AppName = FText::Format( NSLOCTEXT( "UnrealEd", "UnrealEdTitle_F", "Unreal Editor - {0}" ), GameName );
					}

					// Change the window text (which will be displayed in the taskbar)
					GSplashScreenAppName = AppName;

					if (GSplashScreenStartup.bBrandingPending)
					{
						GSplashScreenStartup.DefaultVersionInfo = VersionInfo;
						LoadBranding(AppName, VersionInfo, SplashPath);
					}

					StartSetSplashText(SplashTextType::GameName, AppName);
					StartSetSplashText(SplashTextType::VersionInfo1, VersionInfo);
				}

				// Display copyright information in editor splash screen
				{
					const FText CopyrightInfo = NSLOCTEXT( "UnrealEd", "SplashScreen_CopyrightInfo", "Copyright \u00a9   Epic Games, Inc.   All rights reserved." );
					StartSetSplashText( SplashTextType::CopyrightInfo, CopyrightInfo );
				}

				// Splash screens shown once the engine is running (slow tasks, restoring packages) don't cover the startup
				if (!GIsRunning && !IsRunningCommandlet())
				{
					GSplashScreenStartup.bIsStartupSplash = true;
					GSplashScreenStartup.SecondsEstimate = EstimateStartupSeconds();
				}
			}
			else if(!IsCustom)
			{
				StartSetSplashText(SplashTextType::GameName, GameName);
			}
			// Spawn a window to receive the Z-order swap when the splashscreen is destroyed.
			// This will prevent the main window from being sent to the background when the splash window closes.
			GSplashScreenGuard = CreateWindow(
				TEXT("STATIC"), 
				TEXT("SplashScreenGuard"),
				0,
				0,
				0,
				0,
				0,
				HWND_MESSAGE,
				(HMENU) NULL,
				hInstance,
				(LPVOID) NULL); 

			if (GSplashScreenGuard)
			{
				ShowWindow(GSplashScreenGuard, SW_SHOW); 
			}

			GSplashWindowCreationEvent = CreateEvent(NULL, FALSE, FALSE, NULL);
			GSplashScreenFileNames[SplashImageType::Background] = MoveTemp(SplashPath);
			DWORD ThreadID = 0;
			GSplashScreenThread = CreateThread(NULL, 128 * 1024, (LPTHREAD_START_ROUTINE)StartSplashScreenThread, (LPVOID)NULL, STACK_SIZE_PARAM_IS_A_RESERVATION, &ThreadID);
			// A startup that fails doesn't hide the splash screen, which would then still draw its texts while localization is shut down
			GSplashScreenStartup.PreExitHandle = FCoreDelegates::OnPreExit.AddStatic(&FWindowsPlatformSplash::Hide);
#if	STATS
			AutoRTFM::UnreachableIfClosed("TODO: Could remove if we marked `FWindowsPlatformSplash` as `AUTORTFM_DISABLE`!");
			FStartupMessages::Get().AddThreadMetadata( FName( "SplashScreenThread" ), ThreadID );
#endif // STATS
		}
	}
}

void FWindowsPlatformSplash::ShowEarly()
{
	if (!FParse::Param(FCommandLine::Get(), TEXT("NoEarlySplash")))
	{
		GSplashScreenStartup.bBrandingPending = true;
		// What FSlateApplication::InitHighDPI() and FWindowsPlatformApplicationMisc::SetHighDPIMode() will go by. GConfig isn't loaded
		// yet, so this reads the file that the editor preference is saved to. A default set in another config layer isn't seen here.
		bool bEnableHighDPI = true;
		FConfigFile EditorSettings;
		EditorSettings.Read(FConfigCacheIni::GetDestIniFilename(TEXT("EditorSettings"), nullptr, *FPaths::EngineEditorSettingsDir()));
		EditorSettings.GetBool(TEXT("HDPI"), TEXT("EnableHighDPIAwareness"), bEnableHighDPI);
		GSplashScreenStartup.bEarlyHighDPI = bEnableHighDPI && !FParse::Param(FCommandLine::Get(), TEXT("nohighdpi"))
			&& !IsRunningCommandlet() && !FApp::IsUnattended();
		Show();
		GSplashScreenStartup.bShownEarly = IsShown();
		GSplashScreenStartup.bBrandingPending = GSplashScreenStartup.bShownEarly;
		// Otherwise a splash screen that is shown later on would be created for a DPI awareness that the process may not have
		if (!GSplashScreenStartup.bShownEarly)
		{
			GSplashScreenStartup.bEarlyHighDPI = false;
		}
	}
}

void FWindowsPlatformSplash::Hide()
{
	if(GSplashScreenThread)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FWindowsPlatformSplash::Hide);

		ExitOnGameThreadIfSplashScreenWasClosed();

		const bool bWasStartupSplash = GSplashScreenStartup.bIsStartupSplash.exchange(false);

		// The call to Hide() can be executed on the main thread before GSplashScreenWnd is created on the splash screen thread. Wait until the
		// the thread had a chance to create the splash screen window and then notify the thread back with a WM_DESTROY message that will end
		// the loop in that thread and prevent deadlocking the engine.
		WaitForSingleObject(GSplashWindowCreationEvent, INFINITE);
		if (GSplashScreenWnd)
		{
			// Send message to splash screen window to close itself
			PostMessageW(GSplashScreenWnd, WM_CLOSE, 0, 0);
		}

		// Wait for splash screen thread to finish
		WaitForSingleObject(GSplashScreenThread, INFINITE);

		// Clean up
		CloseHandle(GSplashScreenThread);
		GSplashScreenThread = NULL;
		GSplashScreenWnd = NULL;

		// Close the Z-Order guard window
		if ( GSplashScreenGuard )
		{
			PostMessageW(GSplashScreenGuard, WM_DESTROY, 0, 0);
			GSplashScreenGuard = NULL;
		}

		GSplashScreenStartup.bShownEarly = false;
		GSplashScreenStartup.bEarlyHighDPI = false;
		GSplashScreenStartup.bBrandingPending = false;
		FCoreDelegates::OnEndFrame.Remove(GSplashScreenStartup.EndFrameHandle);
		FCoreDelegates::OnPreExit.Remove(GSplashScreenStartup.PreExitHandle);
		GSplashScreenStartup.EndFrameHandle.Reset();
		GSplashScreenStartup.PreExitHandle.Reset();

		// Only startups that got as far as running the engine count towards the estimate for the next one
		if (bWasStartupSplash && GIsRunning)
		{
			if (!GSplashScreenStartup.bWasPrompted)
			{
				SaveStartupTime(FPlatformTime::Seconds() - GStartTime);
			}
			SaveBranding();
		}
	}
}

void FWindowsPlatformSplash::HideAfterMainWindowShown()
{
	// The main window has nothing on it until the engine frame that draws it for the first time has ended
	if (GSplashScreenThread && !GSplashScreenStartup.EndFrameHandle.IsValid())
	{
		GSplashScreenStartup.EndFrameHandle = FCoreDelegates::OnEndFrame.AddStatic(&FWindowsPlatformSplash::Hide);
	}
}

bool FWindowsPlatformSplash::IsShown()
{
	return (GSplashScreenThread != nullptr);
}

void FWindowsPlatformSplash::RegisterUserSplashText(const SplashTextType::Type InType, const FPlatformRect& InRect,
	const ESplashTextSizeType InSize, const ESplashTextBrightnessType InBrightness, const ESplashTextFlags InFlags)
{
	check(InType >= SplashTextType::Type::User1);

	// The editor shows the splash screen before any plugin is loaded, so it can be drawing already
	FScopeLock ScopeLock(&GSplashScreenSynchronizationObject);
	GSplashScreenTextRects[InType] = RECT(InRect.Left, InRect.Top, InRect.Right, InRect.Bottom);
	GSplashScreenTextSizes[InType] = InSize;
	GSplashScreenTextBrightness[InType] = InBrightness;
	GSplashScreenTextFlags[InType] = InFlags;
}

void FWindowsPlatformSplash::RegisterUserSplashImage(const SplashImageType::Type InType, const FIntPoint& InPos,
	const TCHAR* InFilename)
{
	check(InType >= SplashImageType::User1);

	{
		FScopeLock ScopeLock(&GSplashScreenSynchronizationObject);
		GSplashScreenPos[InType] = InPos;
	}

	SetSplashImage(InType, InFilename);
}

void FWindowsPlatformSplash::SetProgress(int ProgressPercent)
{
	extern FWindowsApplication* WindowsApplication;

	ExitOnGameThreadIfSplashScreenWasClosed();

	// The editor shows the splash screen before the application is created
	if (!WindowsApplication)
	{
		return;
	}

	if (ProgressPercent == 100)
	{
		WindowsApplication->GetTaskbarList()->SetProgressState(GSplashScreenWnd, ETaskbarProgressState::NoProgress);
	}
	else
	{
		WindowsApplication->GetTaskbarList()->SetProgressValue(GSplashScreenWnd, ProgressPercent, 100);
	}
}

void FWindowsPlatformSplash::SetSplashText( const SplashTextType::Type InType, const FText& InText )
{
	ExitOnGameThreadIfSplashScreenWasClosed();

	if (InType == SplashTextType::GameName || InType == SplashTextType::VersionInfo1)
	{
		GSplashScreenStartup.bBrandingPending = false;
	}

	// We only want to bother drawing startup progress in the editor, since this information is
	// not interesting to an end-user (also, it's not usually localized properly.)
	if( GSplashScreenThread )
	{
		// Only allow copyright text displayed while loading the game.  Editor displays all.
		if( InType == SplashTextType::CopyrightInfo || GIsEditor )
		{
			// Take a critical section since the splash thread may already be repainting using this text
			FScopeLock ScopeLock(&GSplashScreenSynchronizationObject);

			bool bWasUpdated = false;
			{
				// Update splash text
				if (!InText.IdenticalTo(GSplashScreenText[InType], ETextIdenticalModeFlags::LexicalCompareInvariants))
				{
					GSplashScreenText[ InType ] = InText;
					bWasUpdated = true;
				}
			}

			if( bWasUpdated )
			{
				// Repaint the window
				const BOOL bErase = false;
				InvalidateRect( GSplashScreenWnd, &GSplashScreenTextRects[ InType ], bErase );
			}
		}
	}
	else // We haven't started drawing yet we can set text ahead of time to show
	{
		// Update splash text
		GSplashScreenText[InType] = InText;
	}
}

void FWindowsPlatformSplash::SetSplashImage(const SplashImageType::Type InType, const TCHAR* InFilename)
{
	{
		FScopeLock ScopeLock(&GSplashScreenSynchronizationObject);
		bool bCustom;
		GetSplashPath(InFilename, GSplashScreenFileNames[InType], bCustom, false);
	}

	// Otherwise the splash thread loads the image when it starts. The editor shows the splash screen before any plugin is loaded.
	if (GSplashScreenThread)
	{
		const HBITMAP ImageHandle = LoadSplashBitmap(InType);
		if (!ImageHandle)
		{
			return;
		}

		// Take a critical section since the splash thread may already be repainting using this image
		FScopeLock ScopeLock(&GSplashScreenSynchronizationObject);

        if (GSplashScreenBitmaps[InType])
        {
            ensure(DeleteObject(GSplashScreenBitmaps[InType]));
        }

		GSplashScreenBitmaps[InType] = ImageHandle;

		// GetBitmapDimensionEx() only returns what SetBitmapDimensionEx() set, which nothing does for these images
		BITMAP Bitmap;
		if (GetObjectW(ImageHandle, sizeof(Bitmap), &Bitmap))
		{
			// Repaint the window
			RECT Rect;
			Rect.left = GSplashScreenPos[InType].X;
			Rect.top = GSplashScreenPos[InType].Y;
			Rect.right = GSplashScreenPos[InType].X + Bitmap.bmWidth;
			Rect.bottom = GSplashScreenPos[InType].Y + Bitmap.bmHeight;

			constexpr BOOL bErase = false;
			InvalidateRect(GSplashScreenWnd, &Rect, bErase);
		}
	}
}

APPLICATIONCORE_API HWND GetSplashScreenWindowHandle()
{
	return GSplashScreenWnd;
}

#include "Windows/HideWindowsPlatformTypes.h"
