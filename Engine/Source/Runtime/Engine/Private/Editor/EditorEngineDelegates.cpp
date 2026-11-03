// Copyright Epic Games, Inc. All Rights Reserved.

#include "Editor/EditorEngineDelegates.h"

#if WITH_EDITOR

namespace UE::Editor::PIE
{
	FOnPIEEvent OnStart;
	FOnPIEEvent OnPreBegin;
	FOnPIEEvent OnBegin;
	FOnPIEEvent OnPostStarted;
	FOnPIEStartupFailed OnStartupFailed;
	FOnPIEEvent OnPreEnd;
	FOnPIEEvent OnEnd;
	FOnPIEEvent OnShutdown;
	FOnPIEEvent OnPause;
	FOnPIEEvent OnResume;
	FOnPIEEvent OnSingleStep;
	FOnPIEEvent OnPreSwitchPIEandSIE;
	FOnPIEEvent OnSwitchPIEandSIE;
	FSimpleMulticastDelegate OnCancel;
}

#endif // WITH_EDITOR
