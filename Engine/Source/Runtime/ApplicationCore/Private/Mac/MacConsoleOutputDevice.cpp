// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Mac/MacConsoleOutputDevice.h"
#include "Apple/ScopeAutoreleasePool.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ConfigCacheIni.h"
#include "Mac/MacApplication.h"
#include "Mac/MacPlatformApplicationMisc.h"
#include "Misc/OutputDeviceHelper.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeLock.h"
#include "Mac/CocoaThread.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "HAL/PlatformApplicationMisc.h"
#include "CoreGlobals.h"

// Bound AppKit text and layout memory; trim in chunks to avoid frequent deletions.
static constexpr NSUInteger MaxConsoleTextLength = 1024 * 1024;
static constexpr NSUInteger TrimmedConsoleTextLength = 768 * 1024;

static void TrimOldestConsoleText( NSMutableAttributedString* Text )
{
	if( [Text length] > MaxConsoleTextLength )
	{
		NSString* TextString = [Text string];
		const NSUInteger TrimIndex = [Text length] - TrimmedConsoleTextLength;
		NSUInteger FirstKeptIndex = [TextString lineRangeForRange:NSMakeRange( TrimIndex, 0 )].location;
		// Keep whole lines unless that would exceed the cap.
		if( [Text length] - FirstKeptIndex > MaxConsoleTextLength )
		{
			FirstKeptIndex = [TextString rangeOfComposedCharacterSequenceAtIndex:TrimIndex].location;
		}
		[Text deleteCharactersInRange:NSMakeRange( 0, FirstKeptIndex )];
	}
}

FMacConsoleOutputDevice::FMacConsoleOutputDevice()
	: ConsoleHandle(NULL)
	, TextView(NULL)
	, ScrollView(NULL)
	, TextViewTextColor(NULL)
	, PendingText(nil)
	, bPendingTextFlushQueued(false)
	, LastScrolledToEndOrigin(NSZeroPoint)
	, OutstandingTasks(0)
{
	if (FParse::Param(FCommandLine::Get(), TEXT("SuppressConsoleOutputVerboseLogging")))
	{
		AllowedLogVerbosity = ELogVerbosity::Log;
	}
}

FMacConsoleOutputDevice::~FMacConsoleOutputDevice()
{
	DestroyConsole();
}

void FMacConsoleOutputDevice::SaveToINI()
{
	if (GConfig && IniFilename.Len())
	{
		__block NSRect Frame = NSZeroRect;
		MainThreadCall(^{
			Frame = [ConsoleHandle frame];
		}, true, UnrealNilEventMode);

		GConfig->SetInt(TEXT("DebugMac"), TEXT("ConsoleWidth"), FMath::TruncToInt(Frame.size.width), IniFilename);
		GConfig->SetInt(TEXT("DebugMac"), TEXT("ConsoleHeight"), FMath::TruncToInt(Frame.size.height), IniFilename);
		GConfig->SetInt(TEXT("DebugMac"), TEXT("ConsoleX"), FMath::TruncToInt(Frame.origin.x), IniFilename);
		GConfig->SetInt(TEXT("DebugMac"), TEXT("ConsoleY"), FMath::TruncToInt(Frame.origin.y), IniFilename);
	}
}

void FMacConsoleOutputDevice::CreateConsole()
{
	if (ConsoleHandle || GIsBuildMachine)
	{
		return;
	}

	SCOPED_AUTORELEASE_POOL;

	int32 ConsoleWidth = 800;
	int32 ConsoleHeight = 600;
	int32 ConsolePosX = 0;
	int32 ConsolePosY = 0;
	bool bHasX = false;
	bool bHasY = false;

	if(GConfig)
	{
		GConfig->GetInt(TEXT("DebugMac"), TEXT("ConsoleWidth"), ConsoleWidth, GGameIni);
		GConfig->GetInt(TEXT("DebugMac"), TEXT("ConsoleHeight"), ConsoleHeight, GGameIni);
		bHasX = GConfig->GetInt(TEXT("DebugMac"), TEXT("ConsoleX"), ConsolePosX, GGameIni);
		bHasY = GConfig->GetInt(TEXT("DebugMac"), TEXT("ConsoleY"), ConsolePosY, GGameIni);
	}

	MainThreadCall(^{
		ConsoleHandle = [[FMacConsoleWindow alloc] initWithContentRect: NSMakeRect(ConsolePosX, ConsolePosY, ConsoleWidth, ConsoleHeight)
										styleMask: (NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable)
										  backing: NSBackingStoreBuffered
											defer: NO];
		[ConsoleHandle setDelegate:ConsoleHandle];
		// Closing the window from its title bar must not free it while ConsoleHandle still points at it
		[ConsoleHandle setReleasedWhenClosed:NO];

		ScrollView = [[NSScrollView alloc] initWithFrame:[[ConsoleHandle contentView] frame]];
		NSSize ContentSize = [ScrollView contentSize];
		
		[ScrollView setBorderType:NSNoBorder];
		[ScrollView setHasVerticalScroller:YES];
		[ScrollView setHasHorizontalScroller:NO];
		[ScrollView setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
		
		// Use TextKit 1 to work around hangs when trimming logs while scrolled up.
		TextView = [[NSTextView alloc] initUsingTextLayoutManager:NO];
		[TextView setFrame:NSMakeRect( 0, 0, ContentSize.width, ContentSize.height )];
		[TextView setMinSize:NSMakeSize( 0.0, ContentSize.height ) ];
		[TextView setMaxSize:NSMakeSize( FLT_MAX, FLT_MAX )];
		[TextView setVerticallyResizable:YES];
		[TextView setHorizontallyResizable:NO];
		[TextView setAutoresizingMask:NSViewWidthSizable];
		[TextView setBackgroundColor: [NSColor blackColor]];
		
		[[TextView textContainer] setContainerSize:NSMakeSize( ContentSize.width, FLT_MAX )];
		[[TextView textContainer] setWidthTracksTextView:YES];
		
		[ScrollView setDocumentView:TextView];
		[ConsoleHandle setContentView:ScrollView];

		if (!bHasX || !bHasY)
		{
			[ConsoleHandle center];
		}

		[ConsoleHandle setOpaque:YES];
		[ConsoleHandle makeKeyAndOrderFront:nil];
		
		if(!MacApplication)
		{
			do
			{
				FMacPlatformApplicationMisc::PumpMessages( true );
			} while(ConsoleHandle && ![ConsoleHandle isVisible]);
		}
		
		SetDefaultTextColor();
	}, true, UnrealNilEventMode);
}

void FMacConsoleOutputDevice::DestroyConsole()
{
	if (ConsoleHandle)
	{
		SaveToINI();

		FMacConsoleWindow* ConsoleWindow = ConsoleHandle;
		ConsoleHandle = nullptr; // Stop further serialization as soon as possible

		if ([NSThread isGameThread])
		{
			do
			{
				FMacPlatformApplicationMisc::PumpMessages( true );
			} while(OutstandingTasks);
		}

		{
			FScopeLock ScopeLock( &CriticalSection );
			if( TextViewTextColor )
			{
				[TextViewTextColor release];
			}
			TextViewTextColor = NULL;
		}

		MainThreadCall(^{
			SCOPED_AUTORELEASE_POOL;
			[ConsoleWindow close];
			[ConsoleWindow release];

			{
				FScopeLock PendingLock( &PendingTextLock );
				[PendingText release];
				PendingText = nil;
			}
		}, true, UnrealNilEventMode);
	}
}

void FMacConsoleOutputDevice::Show( bool ShowWindow )
{
	if( ShowWindow )
	{
		CreateConsole();
	}
	else
	{
		DestroyConsole();
	}
}

bool FMacConsoleOutputDevice::IsShown()
{
	return ConsoleHandle != NULL;
}

void FMacConsoleOutputDevice::Serialize( const TCHAR* Data, ELogVerbosity::Type Verbosity, const class FName& Category )
{
	if ((Verbosity & ELogVerbosity::VerbosityMask) > AllowedLogVerbosity)
		return;

	if( ConsoleHandle )
	{
		FScopeLock ScopeLock( &CriticalSection );

		static bool Entry=0;
		if( !GIsCriticalError || Entry )
		{
			// here we can change the color of the text to display, it's in the format:
			// ForegroundRed | ForegroundGreen | ForegroundBlue | ForegroundBright | BackgroundRed | BackgroundGreen | BackgroundBlue | BackgroundBright
			// where each value is either 0 or 1 (can leave off trailing 0's), so 
			// blue on bright yellow is "00101101" and red on black is "1"
			// An empty string reverts to the normal gray on black
			
			if (Verbosity == ELogVerbosity::SetColor)
			{
				if (FCString::Stricmp(Data, TEXT("")) == 0)
				{
					SetDefaultTextColor();
				}
				else
				{
					SCOPED_AUTORELEASE_POOL;
					
					// turn the string into a bunch of 0's and 1's
					TCHAR String[9];
					FMemory::Memset(String, 0, sizeof(TCHAR) * UE_ARRAY_COUNT(String));
					FCString::Strncpy(String, Data, UE_ARRAY_COUNT(String));
					for (TCHAR* S = String; *S; S++)
					{
						*S -= '0';
					}
					
					NSMutableArray* Colors = [[NSMutableArray alloc] init];
					NSMutableArray* AttributeKeys = [[NSMutableArray alloc] init];
					
					// Get FOREGROUND_INTENSITY and calculate final color
					CGFloat Intensity = String[3] ? 1.0 : 0.5;
					[Colors addObject:[NSColor colorWithSRGBRed:(String[0] ? 1.0 * Intensity : 0.0) green:(String[1] ? 1.0 * Intensity : 0.0) blue:(String[2] ? 1.0 * Intensity : 0.0) alpha:1.0]];
					
					// Get BACKGROUND_INTENSITY and calculate final color
					Intensity = String[7] ? 1.0 : 0.5;
					[Colors addObject:[NSColor colorWithSRGBRed:(String[4] ? 1.0 * Intensity : 0.0) green:(String[5] ? 1.0 * Intensity : 0.0) blue:(String[6] ? 1.0 * Intensity : 0.0) alpha:1.0]];
					
					[AttributeKeys addObject:NSForegroundColorAttributeName];
					[AttributeKeys addObject:NSBackgroundColorAttributeName];
					
					if( TextViewTextColor )
					{
						[TextViewTextColor release];
					}
					
					TextViewTextColor = [[NSDictionary alloc] initWithObjects:Colors forKeys:AttributeKeys];
					
					[Colors release];
					[AttributeKeys release];
				}
			}
			else
			{
				SCOPED_AUTORELEASE_POOL;
				
				FString OutputString = FString::Printf(TEXT("%s%s"), *FOutputDeviceHelper::FormatLogLine(Verbosity, Category, Data, GPrintLogTimes), LINE_TERMINATOR);

				NSAttributedString *AttributedString = [[NSAttributedString alloc] initWithString:OutputString.GetNSString() attributes:TextViewTextColor];

				bool bQueueFlush = false;
				{
					FScopeLock PendingLock( &PendingTextLock );
					if( !PendingText )
					{
						PendingText = [[NSMutableAttributedString alloc] init];
					}
					[PendingText appendAttributedString:AttributedString];
					// The main thread may be too busy to flush for a while.
					TrimOldestConsoleText( PendingText );
					bQueueFlush = !bPendingTextFlushQueued;
					bPendingTextFlushQueued = true;
				}
				[AttributedString release];

				if( bQueueFlush )
				{
					OutstandingTasks++;
					MainThreadCall(^{
						FlushPendingText();
						OutstandingTasks--;
					}, false);
				}
				
				if(!MacApplication)
				{
					FMacPlatformApplicationMisc::PumpMessages( true );
				}
			}
		}
		else
		{
			Entry=1;
			try
			{
				// Ignore errors to prevent infinite-recursive exception reporting.
				Serialize( Data, Verbosity, Category );
			}
			catch( ... )
			{}
			Entry=0;
		}
	}
}

void FMacConsoleOutputDevice::SetDefaultTextColor()
{
	SCOPED_AUTORELEASE_POOL;
	FScopeLock ScopeLock( &CriticalSection );

	NSMutableArray* Colors = [[NSMutableArray alloc] init];
	NSMutableArray* AttributeKeys = [[NSMutableArray alloc] init];
	
	[Colors addObject:[NSColor grayColor]];
	[Colors addObject:[NSColor blackColor]];
	
	[AttributeKeys addObject:NSForegroundColorAttributeName];
	[AttributeKeys addObject:NSBackgroundColorAttributeName];

	if( TextViewTextColor )
	{
		[TextViewTextColor release];
	}
	
	TextViewTextColor = [[NSDictionary alloc] initWithObjects:Colors forKeys:AttributeKeys];
	
	[Colors release];
	[AttributeKeys release];
}

void FMacConsoleOutputDevice::FlushPendingText()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FMacConsoleOutputDevice::FlushPendingText);
	SCOPED_AUTORELEASE_POOL;

	NSMutableAttributedString* Text = nil;
	{
		FScopeLock PendingLock( &PendingTextLock );
		Text = PendingText;
		PendingText = nil;
		bPendingTextFlushQueued = false;
	}

	// The window may have closed while this call was queued.
	if( !Text || !ConsoleHandle )
	{
		[Text release];
		return;
	}

	// Also recognize the position of our last auto-scroll.
	const NSRect VisibleRect = [[ScrollView contentView] documentVisibleRect];
	const bool bWasAtEnd = NSEqualPoints( VisibleRect.origin, LastScrolledToEndOrigin ) || NSMaxY( VisibleRect ) >= NSMaxY( [TextView bounds] ) - 1.0;

	NSTextStorage* TextStorage = [TextView textStorage];
	[TextStorage appendAttributedString:Text];
	[Text release];

	TrimOldestConsoleText( TextStorage );

	if( bWasAtEnd )
	{
		[TextView scrollRangeToVisible:NSMakeRange( [TextStorage length], 0 )];
		LastScrolledToEndOrigin = [[ScrollView contentView] documentVisibleRect].origin;
	}
}

@implementation FMacConsoleWindow
- (void)windowWillClose:(NSNotification*)Notification
{
	// Only force exit when we are not already exiting
	if (!IsEngineExitRequested() && !MacApplication && [[NSApp orderedWindows] count] == 1)
	{
		UE_LOGF(LogCore, Warning, "*** INTERRUPTED *** : Console Window Closed, Shutting Down");
		if (GLog)
		{
			GLog->Panic();
		}
		_Exit(0);
	}
}
@end
