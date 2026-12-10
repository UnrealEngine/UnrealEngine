// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Part of LaunchLoop.cpp, which programs compile into their own module, so this cannot be a source file of Launch.

static constexpr UE::MainLoop::FStepId GLaunchModeStep("Launch.Mode");

// The run mode, published under GLaunchModeStep. The bools are the mode selector and are mutually exclusive: the
// step selects the mode by calling one of the SetIsRunningAs* functions, which it does based on commandline and
// configuration considerations in a specific order.
// TODO: Convert these bools to an enum since they are mutually exclusive.
struct FLaunchMode
{
	bool bHasCommandletToken = false;
	bool bHasEditorToken = false;
	bool bIsRunningAsDedicatedServer = false;
	bool bIsRegularClient = false;

	FString TokenToForward;

	// these tokens are use later to restore a single commandline string, so keep a version that has quotes around tokens,
	// in case there are spaces in a token which will break parsing that single string
	TArray<FString> TokenArray;
	TArray<FString> QuotedTokenArray;

	bool IsModeSelected() const
	{
		return bHasCommandletToken || bHasEditorToken || bIsRegularClient || bIsRunningAsDedicatedServer;
	}

#if UE_EDITOR || WITH_ENGINE
	FString CommandletCommandLine;

	void SetIsRunningAsCommandlet(FStringView CommandletName)
	{
		checkf(!IsModeSelected(), TEXT("SetIsRunningAsCommandlet should not be called after mode has been selected."));
		bHasCommandletToken = true;

		TokenToForward = CommandletName;

		GIsClient = true;
		GIsServer = true;
#if WITH_EDITORONLY_DATA
		GIsEditor = true;
#endif
#if STATS
		// Leave the stats enabled.
		if (!UE::Stats::FStats::EnabledForCommandlet())
		{
			FThreadStats::PrimaryDisableForever();
		}
#endif

		CommandletCommandLine = FString::Join(QuotedTokenArray, TEXT(" "));
#if WITH_EDITOR && WITH_ENGINE
		if (CommandletName == TEXTVIEW("cookcommandlet") || FParse::Param(FCommandLine::Get(), TEXT("RunAsCookCommandlet")))
		{
			PRIVATE_GIsRunningCookCommandlet = true;
			UE::Cook::InitializeCookGlobals();
			PRIVATE_GIsRunningDLCCookCommandlet = (FCString::Strifind(FCommandLine::Get(), TEXT("-dlcname=")) != nullptr);
		}
#endif
#if WITH_ENGINE
		PRIVATE_GIsRunningCommandlet = true;
#endif
		// Allow commandlet rendering and/or audio based on command line switch (too early to let the commandlet itself override this).
		PRIVATE_GAllowCommandletRendering = FParse::Param(FCommandLine::Get(), TEXT("AllowCommandletRendering"));
		PRIVATE_GAllowCommandletAudio = FParse::Param(FCommandLine::Get(), TEXT("AllowCommandletAudio"));
	}
#endif // UE_EDITOR || WITH_ENGINE

	void SetIsRunningAsRegularClient()
	{
		checkf(!IsModeSelected(), TEXT("SetIsRunningAsRegularClient should not be called after mode has been selected."));
		bIsRegularClient = true;

		// Take the first non-switch command-line parameter (i.e. one not starting with a dash) and remember
		// it to check later as it could be a mistyped commandlet (short name).
		const FString* NonSwitchParam = TokenArray.FindByPredicate(
			[](const FString& Token)
			{
				return Token[0] != TCHAR('-');
			}
		);

		if (NonSwitchParam)
		{
			TokenToForward = *NonSwitchParam;
		}

		GIsClient = true;
		GIsServer = false;
#if WITH_EDITORONLY_DATA
		GIsEditor = false;
#endif
#if WITH_ENGINE
		checkf(!PRIVATE_GIsRunningCommandlet, TEXT("It should not be possible for PRIVATE_GIsRunningCommandlet to have been set when calling SetIsRunningAsRegularClient"));
#endif
	}

	void SetIsRunningAsDedicatedServer()
	{
		checkf(!IsModeSelected(), TEXT("SetIsRunningAsDedicatedServer should not be called after mode has been selected."));
		bIsRunningAsDedicatedServer = true;

		GIsClient = false;
		GIsServer = true;
#if WITH_EDITORONLY_DATA
		GIsEditor = false;
#endif
#if WITH_ENGINE
		checkf(!PRIVATE_GIsRunningCommandlet, TEXT("It should not be possible for PRIVATE_GIsRunningCommandlet to have been set when calling SetIsRunningAsDedicatedServer"));
#endif
	}

#if WITH_EDITORONLY_DATA
	void SetIsRunningAsEditor()
	{
		checkf(!IsModeSelected(), TEXT("SetIsRunningAsEditor should not be called after mode has been selected."));
		bHasEditorToken = true;

		GIsClient = true;
		GIsServer = true;
		GIsEditor = true;
#if WITH_ENGINE
		checkf(!PRIVATE_GIsRunningCommandlet, TEXT("It should not be possible for PRIVATE_GIsRunningCommandlet to have been set when calling SetIsRunningAsEditor"));
#endif
	}
#endif
};

// Reads the command line of the context, which is the one the process was started with.
static void InitLaunchMode(UE::MainLoop::FContext& Context)
{
	const TCHAR* CmdLine = *Context.CommandLine;
	FLaunchMode& Mode = Context.Add<FLaunchMode>(GLaunchModeStep);
	Mode.TokenArray = UE::CommandLine::Tokenize(CmdLine, false);
	Mode.QuotedTokenArray = UE::CommandLine::Tokenize(CmdLine, true);

	const UE::Projects::EProjectToken ProjectToken = UE::Projects::ExtractProjectToken(Mode.TokenArray, Mode.QuotedTokenArray);

	if (IsRunningDedicatedServer())
	{
		Mode.SetIsRunningAsDedicatedServer();
	}

#if UE_EDITOR || WITH_ENGINE
	TArray<FString> NonSwitchTokens;
	TArray<FString> Switches;
	UCommandlet::ParseCommandLine(CmdLine, NonSwitchTokens, Switches);
	if (!Mode.IsModeSelected())
	{
		for (const FString& ParsedToken : NonSwitchTokens)
		{
			if (ParsedToken.EndsWith(TEXT("Commandlet")))
			{
				Mode.SetIsRunningAsCommandlet(ParsedToken.TrimStartAndEnd());
				break;
			}
		}
		if (!Mode.bHasCommandletToken)
		{
			for (const FString& ParsedSwitch : Switches)
			{
				if (ParsedSwitch.StartsWith(TEXT("RUN=")))
				{
					FString LocalToken = ParsedSwitch.RightChop(4);
					LocalToken.TrimStartAndEndInline();
					if (!LocalToken.EndsWith(TEXT("Commandlet")))
					{
						LocalToken += TEXT("Commandlet");
					}
					Mode.SetIsRunningAsCommandlet(LocalToken);
					break;
				}
			}
		}
	}
#endif // UE_EDITOR || WITH_ENGINE
#if WITH_EDITOR
	int32 MultiprocessId;
	if (FParse::Value(CmdLine, TEXT("-MultiprocessId="), MultiprocessId))
	{
		UE::Private::SetMultiprocessId(MultiprocessId);
	}
#endif

	// In the commandlet case, we have set the Token to something other than the first token from commandline.
	// In all other cases we should check for the first token being the Project Specifier
	if (!Mode.bHasCommandletToken)
	{
		// Set a new command-line that doesn't include the game name as the first argument.
		UE::Projects::ApplyProjectToken(ProjectToken, Mode.TokenArray, Mode.QuotedTokenArray);

#if UE_EDITOR
		// Handle the first token being '-game' or '-server'
		if (!Mode.TokenArray.IsEmpty())
		{
			if (Mode.TokenArray[0] == TEXT("-GAME") || Mode.TokenArray[0] == TEXT("-SERVER"))
			{
				// This isn't necessarily pretty, but many requests have been made to allow
				//   UnrealEditor.exe <GAMENAME> -game <map>
				// or
				//   UnrealEditor.exe <GAMENAME> -game 127.0.0.0
				// We don't want to remove the -game from the commandline just yet in case
				// we need it for something later. So, just move it to the end for now...
				FString LocalToken = Mode.TokenArray[0];
				Mode.TokenArray.Add(LocalToken);
				Mode.TokenArray.RemoveAt(0);
				Mode.QuotedTokenArray.Add(LocalToken);
				Mode.QuotedTokenArray.RemoveAt(0);

				FCommandLine::Set(*FString::Join(Mode.QuotedTokenArray, TEXT(" ")));
			}
		}
#endif
	}

	// If we have no Commandlet or -server, test if we are running as the editor, and set the GIsEditor/GIsClient/GIsServer flags if so.
	// Do this early (and certainly before AppInit) so plugin-consumed library code can know (they wouldn't otherwise)
	// Things like the config system behave differently based on these globals, and we aren't the editor by default.
	if (!Mode.IsModeSelected())
	{
#if UE_EDITOR
		if (!Switches.Contains(TEXT("GAME")))
		{
			Mode.SetIsRunningAsEditor();
		}
#elif WITH_ENGINE && WITH_EDITOR && WITH_EDITORONLY_DATA
		// If a non-editor target build w/ WITH_EDITOR and WITH_EDITORONLY_DATA, use the old token check...
		//@todo. Is this something we need to support?
		if (Mode.TokenArray.Contains(TEXT("EDITOR")))
		{
			Mode.SetIsRunningAsEditor();
		}
#endif
		// Game, server and non-engine programs never run as the editor
	}

#if UE_EDITOR
	// In the UE_EDITOR configuration we now know enough to finish the mode decision and decide between commandlet or client
	// In other configurations we still may need to check the Token for whether it is a commandlet and the caller decides later
	if (!Mode.IsModeSelected())
	{
		Mode.SetIsRunningAsRegularClient();
	}
#endif
}
