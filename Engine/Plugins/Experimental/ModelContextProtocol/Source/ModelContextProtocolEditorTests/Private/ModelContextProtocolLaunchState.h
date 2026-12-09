// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

namespace UE::ModelContextProtocol::Tests
{
	/**
	 * State of the editor's MCP server right after editor launch, recorded once by the ModelContextProtocolEditorTests module.
	 *
	 * Auto-start runs on FCoreDelegates::OnPostEngineInit. The module records this state on the first core ticker tick after that, so the
	 * record does not depend on the order in which OnPostEngineInit listeners run. Specs read it instead of the live server because other
	 * specs in the same editor process stop and restart the editor's server (AIAssistant.ModelContextProtocol.Module, for example).
	 */
	struct FLaunchState
	{
		/** False when the module loaded after engine initialization (e.g. a late plugin load), so there was no launch to observe. */
		bool bRecorded = false;

		/** UE::ModelContextProtocol::ShouldAutoStartServer() at launch: the Auto Start Server setting or -ModelContextProtocolStartServer. */
		bool bAutoStartRequested = false;

		/** The port and URL path auto-start resolves from settings and the command line (-ModelContextProtocolPort=N). */
		uint32 ConfiguredPort = 0;
		FString ConfiguredUrlPath;

		/** Whether the module's server existed and was listening at launch, and where. */
		bool bServerRunning = false;
		uint32 Port = 0;
		FString UrlPath;

		/** LogModelContextProtocol errors logged between module startup and the record (start, bind and URL path failures). */
		TArray<FString> Errors;
	};

	/** The launch state recorded by the ModelContextProtocolEditorTests module. */
	const FLaunchState& GetLaunchState();
}
