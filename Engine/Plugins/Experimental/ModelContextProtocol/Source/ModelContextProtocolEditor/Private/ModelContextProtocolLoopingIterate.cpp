// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ModelContextProtocolLoopingIterate.h"

#include "Algo/AnyOf.h"
#include "Algo/Find.h"
#include "Algo/Transform.h"
#include "Async/TaskGraphInterfaces.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IModelContextProtocolModule.h"
#include "IModelContextProtocolTool.h"
#include "ModelContextProtocolServer.h"
#include "Logging/LogMacros.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"

#if WITH_LIVE_CODING
#include "ILiveCodingModule.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogModelContextProtocolLoopingIterate, Log, All);

namespace UE::ModelContextProtocol::LoopingIterate
{

namespace Private
{

class FLoopingIterateMcpTool final : public IModelContextProtocolTool
{
public:
	FLoopingIterateMcpTool(FString InName, FString InDescription, TSharedPtr<FJsonObject> InInputSchema, FLoopingIterateMcpServer::FRunToolFunction InRunFunction)
		: Name(MoveTemp(InName))
		, Description(MoveTemp(InDescription))
		, InputSchema(MoveTemp(InInputSchema))
		, RunFunction(MoveTemp(InRunFunction))
	{
	}

	virtual FString GetName() const override
	{
		return Name;
	}

	virtual FString GetDescription() const override
	{
		return Description;
	}

	virtual TSharedPtr<FJsonObject> GetInputJsonSchema() const override
	{
		return InputSchema.IsValid() ? InputSchema : IModelContextProtocolTool::GetInputJsonSchema();
	}

	virtual FModelContextProtocolToolResult Run(const TSharedPtr<FJsonObject>& Params) override
	{
		return RunFunction(Params);
	}

private:
	FString Name;
	FString Description;
	TSharedPtr<FJsonObject> InputSchema;
	FLoopingIterateMcpServer::FRunToolFunction RunFunction;
};

IModelContextProtocolModule* GetModelContextProtocolModule()
{
	return FModuleManager::GetModulePtr<IModelContextProtocolModule>(TEXT("ModelContextProtocol"));
}

TArray<TSharedPtr<FJsonValue>> StringsToJson(TConstArrayView<FString> Strings)
{
	TArray<TSharedPtr<FJsonValue>> Values;
	Values.Reserve(Strings.Num());
	for (const FString& String : Strings)
	{
		Values.Add(MakeShared<FJsonValueString>(String));
	}
	return Values;
}

/** Splits on whitespace outside of quotes, keeping the quotes in the token so -logCmds="LogA None,LogB Fatal" stays one argument */
TArray<FString> TokenizeCommandLine(const FString& CommandLine)
{
	TArray<FString> Tokens;
	FString Token;
	bool bInQuotes = false;
	for (const TCHAR Character : CommandLine)
	{
		if (Character == TEXT('"'))
		{
			bInQuotes = !bInQuotes;
		}

		if (!bInQuotes && FChar::IsWhitespace(Character))
		{
			if (!Token.IsEmpty())
			{
				Tokens.Add(MoveTemp(Token));
				Token.Reset();
			}
		}
		else
		{
			Token.AppendChar(Character);
		}
	}

	if (!Token.IsEmpty())
	{
		Tokens.Add(MoveTemp(Token));
	}
	return Tokens;
}

/** Name of a -Name or -Name=Value token (the result is a view into Token) */
FStringView GetCommandLineTokenName(const FString& Token)
{
	FStringView Name(Token);
	if (Name.StartsWith(TEXT('-')) || Name.StartsWith(TEXT('/')))
	{
		Name.RightChopInline(1);
	}

	int32 EqualsIndex = INDEX_NONE;
	if (Name.FindChar(TEXT('='), EqualsIndex))
	{
		Name.LeftInline(EqualsIndex);
	}
	return Name;
}

/** Removes every -Name and -Name=Value token matching one of Names (case-insensitive) */
FString RemoveCommandLineArguments(const FString& CommandLine, TConstArrayView<const TCHAR*> Names)
{
	TArray<FString> Tokens = TokenizeCommandLine(CommandLine);
	Tokens.RemoveAll([Names](const FString& Token)
	{
		const FStringView TokenName = GetCommandLineTokenName(Token);
		return Algo::AnyOf(Names, [TokenName](const TCHAR* Name)
		{
			return TokenName.Equals(Name, ESearchCase::IgnoreCase);
		});
	});
	return FString::Join(Tokens, TEXT(" "));
}

/** Values are always quoted, as FParse::Value otherwise stops at a comma */
FString MakeCommandLineValueArgument(const TCHAR* Name, const FString& Value)
{
	return FString::Printf(TEXT("-%s=\"%s\""), Name, *Value);
}

/** Converts an MCP argument value to a command line argument; OutArgument is empty when the argument is to be removed */
bool MakeLoopingIterateArgument(const FLoopingIterateArgument& Argument, const TSharedPtr<FJsonValue>& Value, FString& OutArgument, FString& OutError)
{
	OutArgument.Reset();
	if (!Value.IsValid() || Value->IsNull())
	{
		return true;
	}

	// The JSON type is checked exactly, as FJsonValue::TryGet* converts between types (eg, 0 to false, or false to "false")
	switch (Argument.Type)
	{
	case ELoopingIterateArgumentType::String:
	{
		if (Value->Type != EJson::String)
		{
			OutError = FString::Printf(TEXT("%s must be a string"), Argument.Name);
			return false;
		}

		FString String = Value->AsString();
		String.TrimStartAndEndInline();
		if (String.Contains(TEXT("\"")))
		{
			OutError = FString::Printf(TEXT("%s cannot contain quotes"), Argument.Name);
			return false;
		}

		if (!String.IsEmpty())
		{
			OutArgument = MakeCommandLineValueArgument(Argument.Name, String);
		}
		return true;
	}

	case ELoopingIterateArgumentType::Switch:
	{
		if (Value->Type != EJson::Boolean)
		{
			OutError = FString::Printf(TEXT("%s must be a boolean"), Argument.Name);
			return false;
		}

		if (Value->AsBool())
		{
			OutArgument = FString::Printf(TEXT("-%s"), Argument.Name);
		}
		return true;
	}

	case ELoopingIterateArgumentType::Integer:
	{
		int32 Number = 0;
		if (Value->Type != EJson::Number || !Value->TryGetNumber(Number))
		{
			OutError = FString::Printf(TEXT("%s must be an integer"), Argument.Name);
			return false;
		}

		if (Number != 0)
		{
			OutArgument = FString::Printf(TEXT("-%s=%d"), Argument.Name, Number);
		}
		return true;
	}

	case ELoopingIterateArgumentType::StringList:
	case ELoopingIterateArgumentType::SwitchOrStringList:
	{
		if (Argument.Type == ELoopingIterateArgumentType::SwitchOrStringList && Value->Type == EJson::Boolean)
		{
			if (Value->AsBool())
			{
				OutArgument = FString::Printf(TEXT("-%s"), Argument.Name);
			}
			return true;
		}

		const TCHAR Delimiter[] = { Argument.ListDelimiter, TEXT('\0') };

		TArray<FString> Strings;
		const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
		if (Value->Type == EJson::String)
		{
			Value->AsString().ParseIntoArray(Strings, Delimiter);
		}
		else if (Value->TryGetArray(Array))
		{
			for (const TSharedPtr<FJsonValue>& Element : *Array)
			{
				if (!Element.IsValid() || Element->Type != EJson::String)
				{
					OutError = FString::Printf(TEXT("%s must only contain strings"), Argument.Name);
					return false;
				}
				Strings.Add(Element->AsString());
			}
		}
		else
		{
			OutError = FString::Printf(TEXT("%s must be an array of strings or a '%s' separated string"), Argument.Name, Delimiter);
			return false;
		}

		for (FString& String : Strings)
		{
			String.TrimStartAndEndInline();
			if (String.Contains(TEXT("\"")) || String.Contains(Delimiter))
			{
				OutError = FString::Printf(TEXT("%s values cannot contain quotes or '%s'"), Argument.Name, Delimiter);
				return false;
			}
		}
		Strings.RemoveAll([](const FString& String) { return String.IsEmpty(); });

		if (!Strings.IsEmpty())
		{
			OutArgument = MakeCommandLineValueArgument(Argument.Name, FString::Join(Strings, Delimiter));
		}
		return true;
	}
	}

	OutError = FString::Printf(TEXT("%s has an unknown type"), Argument.Name);
	return false;
}

}

bool ApplyLoopingIterateArguments(const FString& CommandLine, const FJsonObject& Arguments, TConstArrayView<FLoopingIterateArgument> AllowedArguments, FString& OutCommandLine, FString& OutError)
{
	FString NewCommandLine = CommandLine;
	for (const TPair<FJsonObject::FStringType, TSharedPtr<FJsonValue>>& ArgumentValue : Arguments.Values)
	{
		// FStringType is FString or UE::FSharedString depending on the JSON configuration of the target
		const FStringView ArgumentName = MakeStringView(ArgumentValue.Key);
		const FLoopingIterateArgument* Argument = Algo::FindByPredicate(AllowedArguments, [ArgumentName](const FLoopingIterateArgument& Candidate)
		{
			return ArgumentName.Equals(Candidate.Name, ESearchCase::IgnoreCase);
		});

		if (Argument == nullptr)
		{
			TArray<FString> ArgumentNames;
			Algo::Transform(AllowedArguments, ArgumentNames, [](const FLoopingIterateArgument& Candidate) { return FString(Candidate.Name); });
			OutError = FString::Printf(TEXT("'%s' cannot be changed. Arguments: %s"), *FString(ArgumentName), *FString::Join(ArgumentNames, TEXT(", ")));
			return false;
		}

		FString NewArgument;
		if (!Private::MakeLoopingIterateArgument(*Argument, ArgumentValue.Value, NewArgument, OutError))
		{
			return false;
		}

		TArray<const TCHAR*, TInlineAllocator<4>> ArgumentNames = { Argument->Name };
		ArgumentNames.Append(Argument->Aliases);
		NewCommandLine = Private::RemoveCommandLineArguments(NewCommandLine, ArgumentNames);
		if (!NewArgument.IsEmpty())
		{
			NewCommandLine += TEXT(" ") + NewArgument;
		}
	}

	OutCommandLine = MoveTemp(NewCommandLine);
	return true;
}

TSharedRef<FJsonObject> MakeLoopingIterateArgumentsSchema(TConstArrayView<FLoopingIterateArgument> Arguments)
{
	TSharedRef<FJsonObject> ArgumentProperties = MakeShared<FJsonObject>();
	for (const FLoopingIterateArgument& Argument : Arguments)
	{
		TArray<FString> Types;
		FString Description = Argument.Description;
		switch (Argument.Type)
		{
		case ELoopingIterateArgumentType::String:
			Types = { TEXT("string") };
			Description += TEXT(" Empty string removes it. Relative paths are relative to Engine/Binaries/Win64.");
			break;
		case ELoopingIterateArgumentType::StringList:
		{
			const TCHAR Delimiter[] = { Argument.ListDelimiter, TEXT('\0') };
			Types = { TEXT("array"), TEXT("string") };
			Description += FString::Printf(TEXT(" Array or '%s' separated string, empty removes it."), Delimiter);
			break;
		}
		case ELoopingIterateArgumentType::Switch:
			Types = { TEXT("boolean") };
			break;
		case ELoopingIterateArgumentType::SwitchOrStringList:
			Types = { TEXT("boolean"), TEXT("array"), TEXT("string") };
			Description += TEXT(" false or empty removes it.");
			break;
		case ELoopingIterateArgumentType::Integer:
			Types = { TEXT("integer") };
			break;
		}
		ArgumentProperties->SetObjectField(Argument.Name, MakePropertySchema(Types, *Description));
	}

	TSharedRef<FJsonObject> ArgumentsSchema = MakeObjectSchema(ArgumentProperties, {});
	ArgumentsSchema->SetStringField(TEXT("description"), TEXT("Command line arguments to change, by name. Arguments not listed keep their value."));
	return ArgumentsSchema;
}

TSharedRef<FJsonObject> MakeObjectSchema(const TSharedRef<FJsonObject>& Properties, TConstArrayView<FString> Required)
{
	TSharedRef<FJsonObject> Schema = MakeShared<FJsonObject>();
	Schema->SetStringField(TEXT("type"), TEXT("object"));
	Schema->SetObjectField(TEXT("properties"), Properties);
	Schema->SetArrayField(TEXT("required"), Private::StringsToJson(Required));
	Schema->SetBoolField(TEXT("additionalProperties"), false);
	return Schema;
}

TSharedRef<FJsonObject> MakePropertySchema(TConstArrayView<FString> Types, const TCHAR* Description)
{
	TSharedRef<FJsonObject> Property = MakeShared<FJsonObject>();
	if (Types.Num() == 1)
	{
		Property->SetStringField(TEXT("type"), Types[0]);
	}
	else
	{
		Property->SetArrayField(TEXT("type"), Private::StringsToJson(Types));
	}

	if (Types.Contains(TEXT("array")))
	{
		TSharedRef<FJsonObject> Items = MakeShared<FJsonObject>();
		Items->SetStringField(TEXT("type"), TEXT("string"));
		Property->SetObjectField(TEXT("items"), Items);
	}
	Property->SetStringField(TEXT("description"), Description);
	return Property;
}

void FLoopingIterateState::AddFileToMonitor(const FString& InFilename)
{
	FilesToMonitor.Add(TPair<FString, FDateTime>(InFilename, IFileManager::Get().GetTimeStamp(*InFilename)));
}

TArray<FString> FLoopingIterateState::GetFileNamesToMonitor() const
{
	TArray<FString> FileNames;
	Algo::Transform(FilesToMonitor, FileNames, [](const TPair<FString, FDateTime>& FileToMonitor) { return FileToMonitor.Key; });
	return FileNames;
}

bool FLoopingIterateState::HasChanged()
{
	bool bChanged = false;
	bool bSourceFileChanged = false;
	bool bCppFileChanged = false;
	TArray<TPair<int32, FDateTime>, TInlineAllocator<4>> PreviousSourceFileTimeStamps;
	for (int32 FileIndex = 0; FileIndex < FilesToMonitor.Num(); ++FileIndex)
	{
		TPair<FString, FDateTime>& FileToMonitor = FilesToMonitor[FileIndex];
		const bool bIsSourceFile = FileToMonitor.Key.EndsWith(TEXT(".h")) || FileToMonitor.Key.EndsWith(TEXT(".cpp"));
		if (bIsSourceFile && !bWatchSourceFiles)
		{
			continue;
		}

		FDateTime NewTimeStamp = IFileManager::Get().GetTimeStamp(*FileToMonitor.Key);
		if (NewTimeStamp != FileToMonitor.Value)
		{
			if (bIsSourceFile)
			{
				PreviousSourceFileTimeStamps.Emplace(FileIndex, FileToMonitor.Value);
			}
			FileToMonitor.Value = NewTimeStamp;
			if (bIsSourceFile)
			{
				bSourceFileChanged = true;
				bCppFileChanged |= FileToMonitor.Key.EndsWith(TEXT(".cpp"));
			}
			else
			{
				bChanged = true;
			}
		}
	}
#if WITH_LIVE_CODING
	if (bSourceFileChanged)
	{
		ILiveCodingModule* LiveCoding = FModuleManager::GetModulePtr<ILiveCodingModule>(LIVE_CODING_MODULE_NAME);
		// Compile() starts Live Coding on demand, so IsEnabledForSession() is not checked first
		ELiveCodingCompileResult Result = ELiveCodingCompileResult::NotStarted;
		if (LiveCoding != nullptr)
		{
			LiveCoding->Compile(ELiveCodingCompileFlags::WaitForCompletion, &Result);
		}

		if (Result == ELiveCodingCompileResult::Success)
		{
			bChanged = true;
		}
		else if (Result == ELiveCodingCompileResult::CompileStillActive)
		{
			// The previous time stamps are restored so that the change is compiled by a later check, once the active compile finishes
			for (const TPair<int32, FDateTime>& PreviousSourceFileTimeStamp : PreviousSourceFileTimeStamps)
			{
				FilesToMonitor[PreviousSourceFileTimeStamp.Key].Value = PreviousSourceFileTimeStamp.Value;
			}
			UE_LOGF(LogModelContextProtocolLoopingIterate, Display, "Live Coding is still compiling a previous change, so the changed source file will be compiled once it finishes.");
		}
		else if (Result == ELiveCodingCompileResult::NotStarted && bCppFileChanged)
		{
			UE_LOGF(LogModelContextProtocolLoopingIterate, Warning, "Source file changed but Live Coding is not running in this session, so the change will not be compiled. "
				"Restart the commandlet with -LiveCoding on the command line.");
		}
		else if (Result == ELiveCodingCompileResult::Failure)
		{
			// Live++ only reports compile errors in the Live++ Broker window
			UE_LOGF(LogModelContextProtocolLoopingIterate, Warning, "Live Coding failed to compile or patch the changed source file, see the Live++ Broker window for errors. Waiting for the next change.");
		}
		else if (Result != ELiveCodingCompileResult::NotStarted)
		{
			UE_LOGF(LogModelContextProtocolLoopingIterate, Display, "Live Coding did not apply a patch (result %d), waiting for the next change.", (int32)Result);
		}
	}
#endif
	return bChanged;
}

void FLoopingIterateState::StartLiveCoding(bool bForce)
{
#if WITH_LIVE_CODING
	ILiveCodingModule* LiveCoding = FModuleManager::GetModulePtr<ILiveCodingModule>(LIVE_CODING_MODULE_NAME);
	if (LiveCoding == nullptr || LiveCoding->HasStarted() || (!bForce && !FParse::Param(FCommandLine::Get(), TEXT("LiveCoding"))))
	{
		return;
	}

	UE_LOGF(LogModelContextProtocolLoopingIterate, Display, "Starting Live Coding");
	LiveCoding->EnableForSession(true);

	// Commandlets do not broadcast OnEndFrame, so tick Live Coding until its agent is created
	const double TimeoutTime = FPlatformTime::Seconds() + 30.0;
	while (LiveCoding->IsEnabledForSession() && !LiveCoding->HasStarted() && (FPlatformTime::Seconds() < TimeoutTime))
	{
		LiveCoding->Tick();
		FPlatformProcess::Sleep(0.01f);
	}

	if (!LiveCoding->HasStarted())
	{
		UE_LOGF(LogModelContextProtocolLoopingIterate, Warning, "Live Coding failed to start, source file changes will not be compiled.");
	}
#endif
}

bool FLoopingIterateState::HasLiveCodingStarted() const
{
#if WITH_LIVE_CODING
	const ILiveCodingModule* LiveCoding = FModuleManager::GetModulePtr<ILiveCodingModule>(LIVE_CODING_MODULE_NAME);
	return LiveCoding != nullptr && LiveCoding->HasStarted();
#else
	return false;
#endif
}

FLoopingIterateMcpServer::FLoopingIterateMcpServer() = default;

FLoopingIterateMcpServer::~FLoopingIterateMcpServer()
{
	Shutdown();
}

bool FLoopingIterateMcpServer::Initialize(const TCHAR* ToolNamePattern, FRegisterToolsFunction InRegisterTools)
{
	Shutdown();

	IModelContextProtocolModule* McpModule = Private::GetModelContextProtocolModule();
	if (McpModule == nullptr)
	{
		UE_LOGF(LogModelContextProtocolLoopingIterate, Warning, "The ModelContextProtocol plugin is not available, so LoopingIterate cannot be controlled over MCP");
		return false;
	}

	// The MCP module only starts its server in a commandlet with -ModelContextProtocolStartServer, on its configured port
	McpModule->AutoStartServer();
	if (McpModule->GetServer() == nullptr)
	{
		UE_LOGF(LogModelContextProtocolLoopingIterate, Warning, "LoopingIterate is not controllable over MCP. Pass -ModelContextProtocolStartServer to control it with the %ls MCP tools.", ToolNamePattern);
		return false;
	}

	// A server that failed to start (eg, as its port is in use) is kept, but isn't running
	if (!McpModule->GetServer()->IsRunning())
	{
		UE_LOGF(LogModelContextProtocolLoopingIterate, Warning, "LoopingIterate is not controllable over MCP, as the MCP server failed to start (see the LogModelContextProtocol errors, eg, its port may be in use).");
		return false;
	}

	RegisterToolsFunction = MoveTemp(InRegisterTools);
	RegisterTools();
	RefreshToolsHandle = McpModule->OnRefreshTools().AddRaw(this, &FLoopingIterateMcpServer::RegisterTools);

	UE_LOGF(LogModelContextProtocolLoopingIterate, Display, "LoopingIterate can be controlled over MCP with the %ls tools", ToolNamePattern);
	return IsEnabled();
}

void FLoopingIterateMcpServer::Shutdown()
{
	// This also runs on destruction (eg, of a commandlet CDO during engine shutdown), so the module is only used if something was registered
	if (!RefreshToolsHandle.IsValid() && Tools.IsEmpty())
	{
		RegisterToolsFunction.Reset();
		return;
	}

	if (IModelContextProtocolModule* McpModule = Private::GetModelContextProtocolModule())
	{
		McpModule->OnRefreshTools().Remove(RefreshToolsHandle);
	}
	RefreshToolsHandle.Reset();

	RemoveTools();
	RegisterToolsFunction.Reset();
}

void FLoopingIterateMcpServer::AddTool(const TCHAR* Name, const TCHAR* Description, TSharedPtr<FJsonObject> InputSchema, FRunToolFunction RunFunction)
{
	IModelContextProtocolModule* McpModule = Private::GetModelContextProtocolModule();
	if (McpModule == nullptr)
	{
		return;
	}

	TSharedRef<IModelContextProtocolTool> Tool = MakeShared<Private::FLoopingIterateMcpTool>(Name, Description, MoveTemp(InputSchema), MoveTemp(RunFunction));
	if (McpModule->AddTool(Tool))
	{
		Tools.Add(MoveTemp(Tool));
	}
	else
	{
		UE_LOGF(LogModelContextProtocolLoopingIterate, Warning, "MCP tool '%ls' is already registered", Name);
	}
}

void FLoopingIterateMcpServer::Tick(float DeltaSeconds)
{
	if (!IsEnabled())
	{
		return;
	}

	// Tool results completed off the game thread are handed back with AsyncTask(GameThread)
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	FTSTicker::GetCoreTicker().Tick(DeltaSeconds);
}

void FLoopingIterateMcpServer::TickThrottled()
{
	if (!IsEnabled() || !IsInGameThread())
	{
		return;
	}

	constexpr double McpTickIntervalSeconds = 0.1;
	const double CurrentTime = FPlatformTime::Seconds();
	const double DeltaSeconds = CurrentTime - LastThrottledTickTime;
	if (DeltaSeconds >= McpTickIntervalSeconds)
	{
		LastThrottledTickTime = CurrentTime;
		Tick((float)FMath::Min(DeltaSeconds, 1.0));
	}
}

void FLoopingIterateMcpServer::SleepAndTick(float Seconds)
{
	FPlatformProcess::Sleep(Seconds);
	Tick(Seconds);
}

void FLoopingIterateMcpServer::RegisterTools()
{
	// ModelContextProtocol.RefreshTools releases every tool before asking for them again
	RemoveTools();

	if (RegisterToolsFunction)
	{
		RegisterToolsFunction(*this);
	}
}

void FLoopingIterateMcpServer::RemoveTools()
{
	if (IModelContextProtocolModule* McpModule = Private::GetModelContextProtocolModule())
	{
		for (const TSharedRef<IModelContextProtocolTool>& Tool : Tools)
		{
			McpModule->RemoveTool(Tool);
		}
	}
	Tools.Reset();
}

}
