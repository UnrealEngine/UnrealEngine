// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Delegates/IDelegateInstance.h"
#include "HAL/Platform.h"
#include "Misc/DateTime.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/Tuple.h"

#define UE_API MODELCONTEXTPROTOCOLEDITOR_API

class FJsonObject;
struct FModelContextProtocolToolResult;
struct IModelContextProtocolTool;

/**
 * Utils for commandlets that support -LoopingIterate, where the commandlet initializes once and then runs in a loop,
 * either when a monitored file changes (including its own source file, which is compiled with Live Coding) or when asked to over MCP.
 * This avoids starting a new editor for each run, eg, when iterating on the commandlet with an agent.
 */
namespace UE::ModelContextProtocol::LoopingIterate
{
	enum class ELoopingIterateArgumentType : uint8
	{
		String,
		StringList,
		Switch,
		SwitchOrStringList,
		Integer,
	};

	/** A command line argument of a -LoopingIterate commandlet that can be changed over MCP */
	struct FLoopingIterateArgument
	{
		const TCHAR* Name;
		ELoopingIterateArgumentType Type;
		const TCHAR* Description;
		/** Delimiter that the commandlet splits StringList and SwitchOrStringList values on */
		TCHAR ListDelimiter = TEXT(',');
		/** Other names that the commandlet reads this argument from, which are also removed from the command line when it is changed */
		TConstArrayView<const TCHAR*> Aliases;
	};

	/**
	 * Applies the MCP argument values in Arguments (keyed by argument name) to CommandLine, replacing any existing value of each argument (or its aliases).
	 * Fails if Arguments contains a name that isn't in AllowedArguments, or a value of the wrong type.
	 */
	UE_API bool ApplyLoopingIterateArguments(const FString& CommandLine, const FJsonObject& Arguments, TConstArrayView<FLoopingIterateArgument> AllowedArguments, FString& OutCommandLine, FString& OutError);

	/** JSON schema of an object whose properties are the given arguments, for the input schema of an MCP tool that calls ApplyLoopingIterateArguments */
	UE_API TSharedRef<FJsonObject> MakeLoopingIterateArgumentsSchema(TConstArrayView<FLoopingIterateArgument> Arguments);

	/** JSON schema of an object with the given properties, that doesn't allow other properties */
	UE_API TSharedRef<FJsonObject> MakeObjectSchema(const TSharedRef<FJsonObject>& Properties, TConstArrayView<FString> Required);

	/** JSON schema of a property of any of the given types ("string", "boolean", "integer", "array" of strings) */
	UE_API TSharedRef<FJsonObject> MakePropertySchema(TConstArrayView<FString> Types, const TCHAR* Description);

	/** The files monitored by a -LoopingIterate loop, and the Live Coding of its source files */
	class FLoopingIterateState
	{
	public:
		bool IsEnabled() const
		{
			return bEnabled && FilesToMonitor.Num() > 0;
		}

		void Enable()
		{
			bEnabled = true;
		}

		void Disable()
		{
			bEnabled = false;
		}

		bool IsWatchingSourceFiles() const
		{
			return bWatchSourceFiles;
		}

		/** Source files changed while not watching keep their old time stamp, so they are compiled once watching again */
		void SetWatchSourceFiles(bool bInWatchSourceFiles)
		{
			bWatchSourceFiles = bInWatchSourceFiles;
		}

		UE_API void AddFileToMonitor(const FString& InFilename);

		UE_API TArray<FString> GetFileNamesToMonitor() const;

		FString GetFirstFileNameToMonitor() const
		{
			return !FilesToMonitor.IsEmpty() ? FilesToMonitor[0].Key : FString();
		}

		/**
		 * Returns true if a monitored file changed since the last call.
		 * A changed source file (.h/.cpp) is compiled with Live Coding, and only counts as a change once it is patched.
		 */
		UE_API bool HasChanged();

		/**
		 * Starts Live Coding before the first source change. Live++ does not compile changes made before its agent loaded the modules,
		 * so starting it on demand from the first Compile() would ignore that first change.
		 * Without bForce, Live Coding is only started when -LiveCoding is on the command line.
		 * @note Does nothing without WITH_LIVE_CODING.
		 */
		UE_API void StartLiveCoding(bool bForce = false);

		/** @note Always false without WITH_LIVE_CODING */
		UE_API bool HasLiveCodingStarted() const;

		/** How often the loop checks the monitored files for changes */
		double SleepTime = 2.0;

	private:
		bool bEnabled = false;
		bool bWatchSourceFiles = true;
		TArray<TPair<FString, FDateTime>> FilesToMonitor;
	};

	/**
	 * The MCP tools served by a -LoopingIterate loop.
	 * The MCP server reads requests and runs tools from the core ticker, so tools only run on the game thread while the loop calls Tick.
	 */
	class FLoopingIterateMcpServer
	{
	public:
		using FRunToolFunction = TFunction<FModelContextProtocolToolResult(const TSharedPtr<FJsonObject>& Params)>;
		using FRegisterToolsFunction = TFunction<void(FLoopingIterateMcpServer& Server)>;

		UE_API FLoopingIterateMcpServer();
		UE_API ~FLoopingIterateMcpServer();

		FLoopingIterateMcpServer(const FLoopingIterateMcpServer&) = delete;
		FLoopingIterateMcpServer& operator=(const FLoopingIterateMcpServer&) = delete;

		/**
		 * Starts the MCP server (only done in a commandlet with -ModelContextProtocolStartServer), and calls RegisterTools to add the tools of the loop.
		 * RegisterTools is called again when the tools are refreshed with ModelContextProtocol.RefreshTools.
		 * @param ToolNamePattern Pattern of the tool names (eg, "my_commandlet_*"), which is logged to tell the user how to control the loop.
		 * @return True if the server is running and the tools were registered.
		 */
		UE_API bool Initialize(const TCHAR* ToolNamePattern, FRegisterToolsFunction InRegisterTools);

		/** Removes the tools of the loop */
		UE_API void Shutdown();

		/** Is the MCP server running with the tools of the loop? */
		bool IsEnabled() const
		{
			return !Tools.IsEmpty();
		}

		/**
		 * Adds a tool of the loop. Only call this from the RegisterTools function given to Initialize.
		 * @param InputSchema The JSON schema of the tool parameters, or null to accept any parameters.
		 */
		UE_API void AddTool(const TCHAR* Name, const TCHAR* Description, TSharedPtr<FJsonObject> InputSchema, FRunToolFunction RunFunction);

		/** Ticks the core ticker and game thread tasks, which is where the MCP server reads requests and runs tools */
		UE_API void Tick(float DeltaSeconds);

		/**
		 * Ticks at most every 0.1 seconds, to keep MCP requests responsive during long operations without slowing them down.
		 * @note Only call this on the game thread between operations, as other core tickers run too.
		 */
		UE_API void TickThrottled();

		/** Sleeps for the given time while ticking, or just sleeps if not enabled */
		UE_API void SleepAndTick(float Seconds);

	private:
		void RegisterTools();
		void RemoveTools();

		FRegisterToolsFunction RegisterToolsFunction;
		TArray<TSharedRef<IModelContextProtocolTool>> Tools;
		FDelegateHandle RefreshToolsHandle;
		double LastThrottledTickTime = 0.0;
	};
}

#undef UE_API
