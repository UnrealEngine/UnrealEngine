// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_CEF3

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/IDelegateInstance.h"
#include "HAL/FileManager.h"
#include "Input/DragAndDrop.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "IWebBrowserSingleton.h"
#include "IWebBrowserWindow.h"
#include "Layout/Geometry.h"
#include "Math/IntPoint.h"
#include "Math/Vector2D.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/Timespan.h"
#include "Templates/SharedPointer.h"
#include "WebBrowserModule.h"
#include "WebBrowserSingleton.h"

namespace UE::WebBrowser::Private::DraggedFileFilterTest
{
	/** The browser serves ProbePage at this URL through ContentsToLoad. */
	const TCHAR* const ProbeURL = TEXT("http://webbrowser-tests.invalid/draggedfilefilter");

	const FIntPoint ProbeViewportSize(640, 480);

	/** The page reports drag progress and dropped file names through document.title. */
	const TCHAR* const ProbePage = TEXT(R"html(<!DOCTYPE html>
<html><head><title>pending</title><style>html, body { margin: 0; height: 100%; }</style></head><body><script>
document.addEventListener('dragenter', function (Event) { Event.preventDefault(); });
document.addEventListener('dragover', function (Event) { Event.preventDefault(); document.title = 'over'; });
document.addEventListener('drop', function (Event) {
	Event.preventDefault();
	var Names = [];
	for (var Index = 0; Index < Event.dataTransfer.files.length; Index++) { Names.push(Event.dataTransfer.files[Index].name); }
	document.title = 'drop:' + Names.join(',');
});
document.title = 'ready';
</script></body></html>)html");

	/** Files and expected results for one drag onto the probe page. */
	struct FProbeDrag
	{
		TArray<FString> FileNames;
		bool bExpectDropHandled = false;
		FString ExpectedTitle;
	};

	struct FProbeRun
	{
		TSharedPtr<IWebBrowserWindow> BrowserWindow;
		FDelegateHandle TitleChangedHandle;
		FString Title;
		FDateTime Deadline;
		FString FileDirectory;
		TArray<FProbeDrag> Drags;
		int32 DragIndex = 0;
		bool bDragEntered = false;
		bool bDropped = false;
	};

	/** Creates an external file drag at the center of the probe page. */
	FDragDropEvent MakeDragEvent(const FProbeRun& Run)
	{
		TArray<FString> FilePaths;
		for (const FString& FileName : Run.Drags[Run.DragIndex].FileNames)
		{
			FilePaths.Add(Run.FileDirectory / FileName);
		}
		const FVector2f Position(ProbeViewportSize.X / 2.0f, ProbeViewportSize.Y / 2.0f);
		return FDragDropEvent(
			FPointerEvent(0u, Position, Position, TSet<FKey>(), EKeys::Invalid, 0.0f, FModifierKeysState()),
			FExternalDragOperation::NewFiles(MoveTemp(FilePaths)));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWebBrowserDraggedFileFilterTest, "System.Engine.WebBrowser.DraggedFileFilter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

/** Checks native file delivery and Slate drop replies for a CEF window with a file filter. */
bool FWebBrowserDraggedFileFilterTest::RunTest(const FString& Parameters)
{
	using namespace UE::WebBrowser::Private::DraggedFileFilterTest;

	IWebBrowserModule& WebBrowserModule = IWebBrowserModule::Get();
	if (!WebBrowserModule.IsWebModuleAvailable() || WebBrowserModule.GetSingleton() == nullptr)
	{
		AddInfo(TEXT("The embedded browser is not available in this process. Nothing to test."));
		return true;
	}

	// The module and singleton can exist without an initialized CEF instance.
	if (!static_cast<FWebBrowserSingleton*>(WebBrowserModule.GetSingleton())->IsCEFInitialized())
	{
		AddInfo(TEXT("CEF is off or did not start in this process. Nothing to test."));
		return true;
	}

	TSharedRef<FProbeRun> Run = MakeShared<FProbeRun>();
	Run->Drags.Add({ { TEXT("first.png") }, true, TEXT("drop:first.png") });
	Run->Drags.Add({ { TEXT("second.png"), TEXT("notes.log") }, false, TEXT("drop:second.png") });
	Run->Drags.Add({ { TEXT("notes.log") }, false, TEXT("drop:") });

	// The page reads each dropped file's name, so the test writes the files.
	Run->FileDirectory = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("WebBrowserDraggedFileFilter"));
	for (const FProbeDrag& Drag : Run->Drags)
	{
		for (const FString& FileName : Drag.FileNames)
		{
			if (!FFileHelper::SaveStringToFile(TEXT("probe"), *(Run->FileDirectory / FileName)))
			{
				AddError(FString::Printf(TEXT("Could not write %s."), *(Run->FileDirectory / FileName)));
				return true;
			}
		}
	}

	FCreateBrowserWindowSettings Settings;
	Settings.InitialURL = ProbeURL;
	Settings.ContentsToLoad = FString(ProbePage);
	Settings.bShowErrorMessage = false;
	Settings.DraggedFileFilter = [](const FString& FilePath) { return FilePath.EndsWith(TEXT(".png")); };
	Run->BrowserWindow = WebBrowserModule.GetSingleton()->CreateBrowserWindow(Settings);
	if (!Run->BrowserWindow.IsValid())
	{
		AddError(TEXT("CEF is running but created no browser window."));
		return true;
	}

	Run->BrowserWindow->SetViewportSize(ProbeViewportSize);
	Run->TitleChangedHandle = Run->BrowserWindow->OnTitleChanged().AddLambda([WeakRun = TWeakPtr<FProbeRun>(Run)](FString NewTitle)
	{
		if (TSharedPtr<FProbeRun> PinnedRun = WeakRun.Pin())
		{
			PinnedRun->Title = MoveTemp(NewTitle);
		}
	});
	Run->Deadline = FDateTime::UtcNow() + FTimespan::FromSeconds(60.0);

	AddCommand(new FFunctionLatentCommand([this, Run]() -> bool
	{
		// SetViewportSize marks the browser as visible, as a viewport tick would.
		Run->BrowserWindow->SetViewportSize(ProbeViewportSize);

		const FGeometry Geometry = FGeometry::MakeRoot(FVector2f(ProbeViewportSize), FSlateLayoutTransform());
		const bool bTimedOut = FDateTime::UtcNow() >= Run->Deadline;
		bool bFinished = bTimedOut;
		if (bTimedOut)
		{
			AddError(FString::Printf(TEXT("The probe page did not finish drag %d within 60 seconds; last title '%s'."), Run->DragIndex, *Run->Title));
		}
		else if (!Run->bDragEntered)
		{
			// Start the next drag after the page reports readiness or the preceding drop.
			if (Run->Title == TEXT("ready") || Run->Title.StartsWith(TEXT("drop:")))
			{
				Run->BrowserWindow->OnDragEnter(Geometry, MakeDragEvent(*Run));
				Run->bDragEntered = true;
			}
		}
		else if (!Run->bDropped)
		{
			// Wait for the page to accept a drag before sending the drop.
			if (Run->Title == TEXT("over"))
			{
				const FProbeDrag& Drag = Run->Drags[Run->DragIndex];
				const FReply Reply = Run->BrowserWindow->OnDrop(Geometry, MakeDragEvent(*Run));
				TestEqual(*FString::Printf(TEXT("whether the window handled drop %d"), Run->DragIndex), Reply.IsEventHandled(), Drag.bExpectDropHandled);
				Run->bDropped = true;
			}
			else
			{
				Run->BrowserWindow->OnDragOver(Geometry, MakeDragEvent(*Run));
			}
		}
		else if (Run->Title.StartsWith(TEXT("drop:")))
		{
			TestEqual(*FString::Printf(TEXT("files that the page received in drop %d"), Run->DragIndex), Run->Title, Run->Drags[Run->DragIndex].ExpectedTitle);
			++Run->DragIndex;
			Run->bDragEntered = false;
			Run->bDropped = false;
			bFinished = Run->DragIndex == Run->Drags.Num();
		}

		if (!bFinished)
		{
			return false;
		}
		Run->BrowserWindow->OnTitleChanged().Remove(Run->TitleChangedHandle);
		Run->BrowserWindow->CloseBrowser(true);
		Run->BrowserWindow.Reset();
		IFileManager::Get().DeleteDirectory(*Run->FileDirectory, false, true);
		return true;
	}));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_CEF3
