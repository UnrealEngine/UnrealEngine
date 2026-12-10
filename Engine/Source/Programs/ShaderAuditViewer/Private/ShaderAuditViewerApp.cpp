// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderAuditViewer.h"
#include "ShaderAuditProjectSelection.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Commands/UICommandList.h"
#include "Styling/StarshipCoreStyle.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/SBoxPanel.h"
#include "DesktopPlatformModule.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IDesktopPlatform.h"
#include "ProjectUtilities.h"
#include "Misc/Parse.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SSeparator.h"

// ShaderAudit data model & top-level widget (provided by ShaderAuditCore module).
#include "ShaderAuditCore.h" // for LogShaderAudit
#include "ShaderAuditSession.h"
#include "ShaderAuditZenDownload.h"
#include "ShaderHashResolver.h"
#include "ShaderBytecodeDatabase.h"
#include "ShaderPlatformHashes.h"
#include "String/BytesToHex.h"
#include "ZenShaderLibraryInput.h"
#include "ShaderLibrary/ShaderLibraryInput.h"
#include "Widgets/SShaderAuditWidget.h"


#include "TreeMapStyle.h"

#if PLATFORM_MAC
#include "Mac/MacProgramDelegate.h"
#endif

#include "RequiredProgramMainCPPInclude.h"

#define LOCTEXT_NAMESPACE "ShaderAuditViewer"

IMPLEMENT_APPLICATION(ShaderAuditViewer, "ShaderAuditViewer");

DEFINE_LOG_CATEGORY_STATIC(LogShaderAuditViewer, Log, All);

// ============================================================================

// ============================================================================
// Main application
// ============================================================================

static int RunShaderAuditViewer(int32 ArgC, TCHAR* ArgV[])
{
	FTaskTagScope Scope(ETaskTag::EGameThread);
	ON_SCOPE_EXIT
	{
		LLM(FLowLevelMemTracker::Get().UpdateStatsPerFrame());
		RequestEngineExit(TEXT("Exiting"));
		FEngineLoop::AppPreExit();
		FModuleManager::Get().UnloadModulesAtShutdown();
		FEngineLoop::AppExit();
	};

	TArray<FString> OriginalArguments;
	bool bUnattended = false;
	for (int32 Index = 0; Index < ArgC; ++Index)
	{
		const FString& Argument = OriginalArguments.Add_GetRef(ArgV[Index]);
		// Headless runs (see bHeadless below) must not open the project picker either.
		bUnattended |= Argument.Equals(TEXT("-unattended"), ESearchCase::IgnoreCase)
			|| Argument.StartsWith(TEXT("-ZenBuild="), ESearchCase::IgnoreCase)
			|| Argument.StartsWith(TEXT("-ResolveStableHashes="), ESearchCase::IgnoreCase)
			|| Argument.StartsWith(TEXT("-ResolvePlatformHashes="), ESearchCase::IgnoreCase);
	}
	// DiscoverStartupProjects runs before PreInit sets the command line. It loads files with FFileHelper, which calls
	// FCommandLine::Get (via FScopedLoadingState) and that is fatal while the command line is unset.
	FCommandLine::Set(*FCommandLine::BuildFromArgV(TEXT(""), ArgC, ArgV, TEXT("")));
	const TArray<FString> Projects = UE::ShaderAudit::DiscoverStartupProjects();
	FString Project = UE::ShaderAudit::SelectStartupProject(OriginalArguments, Projects, UE::ShaderAudit::ReadRememberedProject());
	if (!Project.IsEmpty())
	{
		// Candidates are already absolute; this resolves a relative command-line project against the shell's directory.
		Project = FPaths::ConvertRelativePathToFull(FPlatformProcess::GetCurrentWorkingDirectory(), Project);
	}
	TArray<FString> StartupArguments = UE::ShaderAudit::BuildProjectArguments(OriginalArguments, Project);
	TArray<TCHAR*> StartupPointers;
	for (FString& Argument : StartupArguments)
	{
		StartupPointers.Add(Argument.GetCharArray().GetData());
	}
	UE::ProjectUtilities::ParseProjectDirFromCommandline(StartupPointers.Num(), StartupPointers.GetData());

	if (int32 Ret = GEngineLoop.PreInit(StartupPointers.Num(), StartupPointers.GetData()))
	{
		return Ret;
	}

	ProcessNewlyLoadedUObjects();
	FModuleManager::Get().StartProcessingNewlyLoadedObjects();

	if (bUnattended && Project.IsEmpty())
	{
		UE_LOGF(LogShaderAuditViewer, Error, "Specify a .uproject for unattended startup when project discovery is ambiguous.");
		return 1;
	}
	if (!Project.IsEmpty())
	{
		if (!IFileManager::Get().FileExists(*Project))
		{
			UE_LOGF(LogShaderAuditViewer, Error, "Project file '%ls' does not exist.", *Project);
			return 1;
		}
		UE::ShaderAudit::RememberProject(Project);
	}

	FSlateApplication::InitializeAsStandaloneApplication(GetStandardStandaloneRenderer());
	FSlateApplication::InitHighDPI(true);

	FAppStyle::SetAppStyleSetName(FStarshipCoreStyle::GetCoreStyle().GetStyleSetName());

	// TreeMap module styles must be initialized before constructing any STreeMap widgets.
	FTreeMapStyle::Initialize();

	// Load ToolWidgets module so FDialogCommands is registered (needed by SCustomDialog)
	FModuleManager::Get().LoadModule("ToolWidgets");
	if (Project.IsEmpty())
	{
		const bool bRestarted = UE::ShaderAudit::PickProjectAndRelaunch(Projects, OriginalArguments);
		FCoreDelegates::OnExit.Broadcast();
		FSlateApplication::Shutdown();
		return bRestarted ? 0 : 1;
	}

	// Explicit command-line selection is initialized after PreInit's project/config setup,
	// before any session source import. Its neutral readers retain the selected source.
	TArray<TPair<FString, TUniquePtr<IShaderLibraryInput>>> StartupZenInputs;
	FString ProjectStorePath;
	const bool bHasStartupZenInputs = FParse::Value(FCommandLine::Get(), TEXT("-ProjectStore="), ProjectStorePath);
	if (bHasStartupZenInputs)
	{
		FString Error;
		if (!OpenZenShaderLibraryInputs(ProjectStorePath, StartupZenInputs, Error))
		{
			UE_LOGF(LogShaderAuditViewer, Error, "Cannot initialize ProjectStore %ls: %ls", *ProjectStorePath, *Error);
			return 1;
		}
	}

	// --- Shared app state ---
	TArray<TSharedPtr<FShaderAuditSession>>& Sessions = FShaderAuditSession::GetSessions();
	TSharedPtr<FOnSessionsChanged> OnSessionsChanged = MakeShared<FOnSessionsChanged>();
	TSharedPtr<SShaderAuditWidget> AuditWidget;

	// --- Create the main window ---
	TSharedRef<SWindow> MainWindow = SNew(SWindow)
		.Title(LOCTEXT("AppTitle", "Shader Audit Viewer"))
		.ClientSize(FVector2f(1400.f, 900.f))
		.SupportsMinimize(true)
		.SupportsMaximize(true);

	// ========================================================================
	// Menu bar
	// ========================================================================
	TSharedRef<FUICommandList> CommandList = MakeShared<FUICommandList>();
	FMenuBarBuilder MenuBarBuilder(CommandList);

	// --- File menu ---
	MenuBarBuilder.AddPullDownMenu(
		LOCTEXT("FileMenu", "File"),
		LOCTEXT("FileMenuTooltip", "Open and manage SHK files"),
		FNewMenuDelegate::CreateLambda([&AuditWidget, OriginalArguments](FMenuBuilder& Builder)
		{
			Builder.AddMenuEntry(
				LOCTEXT("OpenSHK_Label", "Open SHK..."),
				LOCTEXT("OpenSHK_Tooltip", "Browse NAS and cached SHK files for analysis."),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Open"),
				FExecuteAction::CreateLambda([&AuditWidget]()
				{
					if (AuditWidget.IsValid())
					{
						AuditWidget->ShowBrowserTab();
					}
				})
			);

			Builder.AddSeparator();

			Builder.AddMenuEntry(
				LOCTEXT("ChangeProject_Label", "Change Project..."),
				LOCTEXT("ChangeProject_Tooltip", "Close sessions and restart the viewer with another project."),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateLambda([&AuditWidget, OriginalArguments]()
					{
						if (AuditWidget.IsValid() && !AuditWidget->HasWorkInFlight()
							&& UE::ShaderAudit::PickProjectAndRelaunch(UE::ShaderAudit::DiscoverStartupProjects(), OriginalArguments, true))
						{
							// The new process is already running; close this one.
							RequestEngineExit(TEXT("Changing project"));
						}
					}),
					FCanExecuteAction::CreateLambda([&AuditWidget]()
					{
						return AuditWidget.IsValid() && !AuditWidget->HasWorkInFlight();
					}))
			);

			Builder.AddMenuEntry(
				LOCTEXT("Exit_Label", "Exit"),
				LOCTEXT("Exit_Tooltip", "Exit Shader Audit Viewer"),
				FSlateIcon(),
				FExecuteAction::CreateLambda([]()
				{
					RequestEngineExit(TEXT("User requested exit"));
				})
			);
		})
	);

	// --- Session menu ---
	MenuBarBuilder.AddPullDownMenu(
		LOCTEXT("SessionMenu", "Session"),
		LOCTEXT("SessionMenuTooltip", "Load optional data for the active session"),
		FNewMenuDelegate::CreateLambda([&Sessions, &AuditWidget](FMenuBuilder& Builder)
		{
			Builder.AddMenuEntry(
				LOCTEXT("AttachShaderArchive_Label", "Attach Shader Archives..."),
				LOCTEXT("AttachShaderArchive_Tooltip", "Load .ushaderbytecode files into the active session."),
				FSlateIcon(),
				FUIAction(
				FExecuteAction::CreateLambda([&Sessions, &AuditWidget]()
				{
					// Use most recently loaded session
					TSharedPtr<FShaderAuditSession> Session = Sessions.Num() > 0 ? Sessions.Last() : nullptr;
					if (!Session.IsValid() || (AuditWidget.IsValid() && AuditWidget->HasWorkInFlight()))
					{
						return;
					}

					IDesktopPlatform* const DesktopPlatform = FDesktopPlatformModule::Get();
					if (!DesktopPlatform)
					{
						return;
					}

					FString SelectedDir;
					if (DesktopPlatform->OpenDirectoryDialog(
						FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr),
						TEXT("Select shader archive directory"),
						FPaths::GetPath(Session->Filename),
						SelectedDir))
					{
						// An ordinary selection replaces a selected Zen source; ordinary directories
						// may still be appended to one another as before.
						bool bSelectedZenSource = false;
						if (Session->BytecodeDatabase.IsValid())
						{
							for (const FShaderArchiveSource& Source : Session->BytecodeDatabase->GetArchives())
							{
								bSelectedZenSource |= Source.FilePath.IsEmpty();
							}
						}
						TSharedPtr<FShaderBytecodeDatabase> Database = Session->BytecodeDatabase;
						if (!Database.IsValid() || bSelectedZenSource)
						{
							Database = MakeShared<FShaderBytecodeDatabase>();
						}
						if (Database->ImportDirectory(SelectedDir) == 0)
						{
							UE_LOGF(LogShaderAuditViewer, Warning, "No shader archives imported from '%ls'; keeping the current source.", *SelectedDir);
							return;
						}
						Session->BytecodeDatabase = MoveTemp(Database);
						UE::ShaderAudit::LoadOrComputePlatformHashes(*Session);
						UE_LOGF(LogShaderAuditViewer, Log, "Attached shader archives from '%ls'.", *SelectedDir);
					}
				}),
				FCanExecuteAction::CreateLambda([&Sessions, &AuditWidget]()
				{
					return Sessions.Num() > 0 && AuditWidget.IsValid() && !AuditWidget->HasWorkInFlight();
				}))
			);

			Builder.AddSeparator();

			Builder.AddMenuEntry(
				LOCTEXT("DiffSessions_Label", "Diff Sessions..."),
				LOCTEXT("DiffSessions_Tooltip", "Compare two loaded sessions side by side."),
				FSlateIcon(),
				FExecuteAction::CreateLambda([&AuditWidget]()
				{
					if (AuditWidget.IsValid())
					{
						AuditWidget->ShowDiffPicker();
					}
				})
			);
		})
	);

	// ========================================================================
	// Assemble main window: menu bar + SShaderAuditWidget
	// ========================================================================
	MainWindow->SetContent(
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			MenuBarBuilder.MakeWidget()
		]
		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		[
			SAssignNew(AuditWidget, SShaderAuditWidget)
				.OnSessionsChangedEvent(OnSessionsChanged)
		]
	);

	FString ZenBuild;
	FString ResolveText;
	FString ResolvePlatformText;
	const bool bZenBuild = FParse::Value(FCommandLine::Get(), TEXT("-ZenBuild="), ZenBuild, false);
	const bool bResolveStableHashes = FParse::Value(FCommandLine::Get(), TEXT("-ResolveStableHashes="), ResolveText, false);
	const bool bResolvePlatformHashes = FParse::Value(FCommandLine::Get(), TEXT("-ResolvePlatformHashes="), ResolvePlatformText, false);
	// Headless runs log their results and exit, so they show no main window.
	const bool bHeadless = bZenBuild || bResolveStableHashes || bResolvePlatformHashes;
	if (!bHeadless)
	{
		FSlateApplication::Get().AddWindow(MainWindow);
	}

	int32 ExitCode = 0;
	auto TickFrame = []()
	{
		BeginExitIfRequested();

		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		UE::Stats::FStats::AdvanceFrame(false);
		FTSTicker::GetCoreTicker().Tick(FApp::GetDeltaTime());
		FSlateApplication::Get().PumpMessages();
		FSlateApplication::Get().Tick();
		FPlatformProcess::Sleep(0.01f);

		GFrameCounter++;
	};

	auto LoadSHKs = [&Sessions, &OnSessionsChanged](const TArray<FString>& FilesToLoad)
	{
		FSessionFileInventory Inventory = FSessionFileInventory::Gather(MakeArrayView(FilesToLoad));
		TArray<TSharedPtr<FShaderAuditSession>> NewSessions = FShaderAuditSession::LoadFromInventory(Inventory);
		Sessions.Append(NewSessions);
		OnSessionsChanged->Broadcast();
		return NewSessions.Num();
	};

	if (bZenBuild)
	{
		FString Platform;
		if (!FParse::Value(FCommandLine::Get(), TEXT("-Platform="), Platform) || Platform.IsEmpty())
		{
			UE_LOGF(LogShaderAuditViewer, Error, "-ZenBuild= requires -Platform=<cook target type>, e.g. -Platform=WindowsClient.");
			ExitCode = 1;
		}
		else
		{
			struct FZenBuildResult
			{
				bool bSucceeded = false;
				TArray<TArray<FString>> SHKPathsPerFormat;
				FString Error;
			};
			const TSharedRef<TOptional<FZenBuildResult>> Result = MakeShared<TOptional<FZenBuildResult>>();
			TArray<FStringView, TInlineAllocator<3>> Extensions = { TEXTVIEW(".shk"), TEXTVIEW(".assetinfo.json") };
			// Stable hashes resolve from the SHKs alone, so skip the shader archives unless platform hashes need them.
			if (!bResolveStableHashes || bResolvePlatformHashes)
			{
				Extensions.Add(TEXTVIEW(".ushaderbytecode"));
			}
			UE::ShaderAudit::DownloadZenBuild(ZenBuild, Platform, Extensions, [Result](bool bSucceeded, TArray<TArray<FString>>&& SHKPathsPerFormat, FString&& Error)
			{
				Result->Emplace(FZenBuildResult{ bSucceeded, MoveTemp(SHKPathsPerFormat), MoveTemp(Error) });
			});
			while (!Result->IsSet() && !IsEngineExitRequested())
			{
				TickFrame();
			}
			if (Result->IsSet() && Result->GetValue().bSucceeded)
			{
				// The manifest's SHKs only: the cache folder may hold SHKs of another build of the same CL.
				for (const TArray<FString>& SHKFiles : Result->GetValue().SHKPathsPerFormat)
				{
					const int32 NumLoaded = LoadSHKs(SHKFiles);
					UE_LOGF(LogShaderAuditViewer, Log, "Loaded %d session(s) from '%ls'.", NumLoaded, *FString::Join(SHKFiles, TEXT(", ")));
				}
			}
			else
			{
				UE_LOGF(LogShaderAuditViewer, Error, "Zen build download failed: %ls",
					Result->IsSet() ? *Result->GetValue().Error : TEXT("the viewer is exiting."));
				ExitCode = 1;
			}
		}
	}

	// --- Load files from command line if provided ---
	FString SHKPath;
	// Comma-separated: cache folder names contain '+' (stream names such as ++Project+Branch).
	if (FParse::Value(FCommandLine::Get(), TEXT("-shk="), SHKPath, false))
	{
		TArray<FString> FilesToLoad;
		SHKPath.ParseIntoArray(FilesToLoad, TEXT(","), true);

		if (FilesToLoad.Num() > 0)
		{
			// Expand siblings if a single file was provided
			if (FilesToLoad.Num() == 1)
			{
				FilesToLoad = FSessionFileInventory::FindSHKSiblings(FilesToLoad[0]);
			}
			FSessionFileInventory Inventory = FSessionFileInventory::Gather(MakeArrayView(FilesToLoad));
			if (bHasStartupZenInputs)
			{
				// Reuse Gather's build-specific cache paths and manifest SHK naming,
				// but never import its ordinary archives for an explicitly selected cook.
				Inventory.BytecodeFiles.Reset();
				Inventory.BytecodeTotalBytes = 0;
			}
			TArray<TSharedPtr<FShaderAuditSession>> NewSessions = FShaderAuditSession::LoadFromInventory(Inventory);
			if (bHasStartupZenInputs)
			{
				// Match ordinary discovery's session-format filter before shader payload acquisition.
				TArray<FString> SessionTags;
				SessionTags.Reserve(NewSessions.Num());
				for (const TSharedPtr<FShaderAuditSession>& Session : NewSessions)
				{
					SessionTags.Add(Session->SessionName.IsEmpty() ? FString() : TEXT("-") + Session->SessionName);
				}
				TSharedPtr<FShaderBytecodeDatabase> StartupZenDatabase = MakeShared<FShaderBytecodeDatabase>();
				for (auto& Pair : StartupZenInputs)
				{
					if (!SessionTags.ContainsByPredicate([&Pair](const FString& Tag)
						{ return Tag.IsEmpty() || Pair.Key.Contains(Tag, ESearchCase::IgnoreCase); }))
					{
						continue;
					}
					if (StartupZenDatabase->ImportShaderInput(MoveTemp(Pair.Value), Pair.Key) < 0)
					{
						UE_LOGF(LogShaderAuditViewer, Error, "Invalid selected shader input: %ls", *Pair.Key);
						return 1;
					}
				}
				StartupZenInputs.Reset();
				for (const TSharedPtr<FShaderAuditSession>& Session : NewSessions)
				{
					Session->BytecodeDatabase = StartupZenDatabase;
					UE::ShaderAudit::LoadOrComputePlatformHashes(*Session);
				}
			}
			Sessions.Append(NewSessions);
			OnSessionsChanged->Broadcast();

			UE_LOGF(LogShaderAuditViewer, Log, "Loaded %d session(s) from command line.", NewSessions.Num());
		}
	}

	if ((bResolveStableHashes || bResolvePlatformHashes) && ExitCode == 0)
	{
		if (Sessions.IsEmpty())
		{
			UE_LOGF(LogShaderAuditViewer, Error, "No session loaded, so no hash was resolved. Pass -shk= or -ZenBuild=.");
			ExitCode = 1;
		}
		const TArray<FShaderHash> OutputHashes = UE::ShaderAudit::ParseShaderHashes(ResolveText);
		const TArray<TArray<uint8>> PlatformHashes = UE::ShaderAudit::ParsePlatformShaderHashes(ResolvePlatformText);
		for (const TSharedPtr<FShaderAuditSession>& Session : Sessions)
		{
			const double StartSeconds = FPlatformTime::Seconds();
			TArray<FShaderHash> Hashes = OutputHashes;
			if (!PlatformHashes.IsEmpty() && Session->BytecodeDatabase)
			{
				TArray<UE::ShaderAudit::FShaderPlatformHash> Matches;
				UE::ShaderAudit::FindShadersByPlatformHash(*Session, PlatformHashes, Matches);
				for (const UE::ShaderAudit::FShaderPlatformHash& Match : Matches)
				{
					Hashes.AddUnique(Match.OutputHash);
				}
				UE_LOGF(LogShaderAuditViewer, Display, "Session=%d matched %d shader(s) to %d platform hash(es)", Session->SessionId, Matches.Num(), PlatformHashes.Num());
			}
			const TArray<UE::ShaderAudit::FShaderHashResolution> Results = UE::ShaderAudit::ResolveShaderHashes(*Session, Hashes);
			const double ResolveMilliseconds = (FPlatformTime::Seconds() - StartSeconds) * 1000.0;
			for (const UE::ShaderAudit::FShaderHashResolution& Result : Results)
			{
				const TCHAR* Source = TEXT("NotFound");
				switch (Result.Source)
				{
				case UE::ShaderAudit::EShaderHashSource::StableKey:
					Source = TEXT("StableKey");
					break;
				case UE::ShaderAudit::EShaderHashSource::ShaderMapAssetInfo:
					Source = TEXT("ShaderMapAssetInfo");
					break;
				case UE::ShaderAudit::EShaderHashSource::ShaderMapSiblings:
					Source = TEXT("ShaderMapSiblings");
					break;
				case UE::ShaderAudit::EShaderHashSource::ArchiveOnly:
					Source = TEXT("ArchiveOnly");
					break;
				default:
					break;
				}
				TArray<FString> MapHashes;
				for (const FShaderHash& MapHash : Result.ShaderMapHashes)
				{
					MapHashes.Add(MapHash.ToString());
				}
				TArray<FString> AssetPaths;
				for (FName Asset : Result.AssetPaths)
				{
					AssetPaths.Add(Asset.ToString());
				}
				// Big shader maps have thousands of siblings; log a few as examples.
				constexpr int32 MaxLoggedSiblings = 3;
				TArray<FString> Siblings;
				for (int32 Index : TConstArrayView<int32>(Result.SiblingStableKeyIndices).Left(MaxLoggedSiblings))
				{
					Siblings.Add(FString::Printf(TEXT("%d:%s"), Index, *Session->StableShaderKeyAndValueArray[Index].ToString()));
				}
				TStringBuilder<64> PlatformHash;
				UE::String::BytesToHexLower(Result.PlatformHash, PlatformHash);
				TStringBuilder<64> PlatformHashSecondary;
				UE::String::BytesToHexLower(Result.PlatformHashSecondary, PlatformHashSecondary);
				const int32* UniqueShaderId = Session->ShaderHashToIndex.Find(Result.Hash);
				const FString StableKey = UniqueShaderId && Session->UniqueShaders[*UniqueShaderId].FirstEntryIdx != INDEX_NONE ? Session->GetShaderEntry(*UniqueShaderId).ToString() : FString();
				UE_LOGF(LogShaderAuditViewer, Display, "Session=%d Hash=%ls Source=%ls StableKey=[%ls] Frequency=%d CompressedSize=%u PlatformHash=%ls PlatformHashSecondary=%ls Symbols=[%ls] Archives=[%ls] ShaderMaps=[%ls] Assets=[%ls] SiblingStableKeys=%d [%ls]",
					Session->SessionId, *Result.Hash.ToString(), Source, *StableKey, Result.Frequency, Result.CompressedSize, *PlatformHash, *PlatformHashSecondary, *FString::Join(Result.SymbolNames, TEXT(";")),
					*FString::Join(Result.Archives, TEXT(";")), *FString::Join(MapHashes, TEXT(";")),
					*FString::Join(AssetPaths, TEXT(";")), Result.SiblingStableKeyIndices.Num(), *FString::Join(Siblings, TEXT(";")));
			}
			UE_LOGF(LogShaderAuditViewer, Display, "Session=%d resolved %d hash(es) in %.2f ms", Session->SessionId, Results.Num(), ResolveMilliseconds);
		}
	}
	// Headless runs: the results are in the log.
	if (bHeadless)
	{
		RequestEngineExit(TEXT("Headless run done"));
	}

	// --- Main loop ---
	while (!IsEngineExitRequested())
	{
		TickFrame();
	}

	FCoreDelegates::OnExit.Broadcast();
	FSlateApplication::Shutdown();

	return ExitCode;
}

#undef LOCTEXT_NAMESPACE

#if PLATFORM_MAC
// AppKit only delivers input while the main thread runs the NSApp loop. MacProgramDelegate runs that loop and
// starts the viewer on a game thread; a viewer running on the main thread draws its windows but never responds.
static TArray<FString> GMacArguments;
static int32 GMacExitCode = 0;

@interface FShaderAuditViewerAppDelegate : MacProgramDelegate
@end

@implementation FShaderAuditViewerAppDelegate
- (void)applicationWillTerminate:(NSNotification*)Notification
{
	[super applicationWillTerminate:Notification];
	// NSApp exits with code 0 after this returns, and headless runs report failure through the exit code.
	if (GMacExitCode != 0)
	{
		exit(GMacExitCode);
	}
}
@end

static int32 RunShaderAuditViewerOnGameThread(const TCHAR*)
{
	// The game thread starts with the static-init task tag, which FTaskTagScope(EGameThread) must not see.
	FTaskTagScope::SetTagNone();
	TArray<TCHAR*> Pointers;
	for (FString& Argument : GMacArguments)
	{
		Pointers.Add(Argument.GetCharArray().GetData());
	}
	GMacExitCode = RunShaderAuditViewer(Pointers.Num(), Pointers.GetData());
	return GMacExitCode;
}

int main(int argc, char* argv[])
{
	// The viewer selects its project from argv, so it takes these instead of the delegate's joined command line.
	for (int32 Index = 0; Index < argc; ++Index)
	{
		GMacArguments.Add(UTF8_TO_TCHAR(argv[Index]));
	}
	FShaderAuditViewerAppDelegate* Delegate = [[FShaderAuditViewerAppDelegate alloc] initWithProgramMain:RunShaderAuditViewerOnGameThread programExit:FEngineLoop::AppExit];
	return [MacProgramDelegate mainWithArgc:argc argv:argv existingDelegate:Delegate];
}
#else
INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	return RunShaderAuditViewer(ArgC, ArgV);
}
#endif
