// Copyright Epic Games, Inc. All Rights Reserved.

#include "PythonScriptContentBrowserHooks.h"

#if WITH_EDITOR

namespace PythonScriptContentBrowserHooks
{
	FOnPythonFileEvent& OnPythonFileCreated()
	{
		static FOnPythonFileEvent Delegate;
		return Delegate;
	}

	FOnPythonFileEvent& OnPythonFileRun()
	{
		static FOnPythonFileEvent Delegate;
		return Delegate;
	}
}

#endif	// WITH_EDITOR
