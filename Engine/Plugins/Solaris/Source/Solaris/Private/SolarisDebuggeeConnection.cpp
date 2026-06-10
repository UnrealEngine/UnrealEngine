// Copyright Epic Games, Inc. All Rights Reserved.

// Must include its own header first
#include "SolarisDebuggeeConnection.h"
#include "SolarisDebuggee.h"
#include "SolarisDebugSnapshot.h"
#include "SolarisDebugMessage.h"
#include "VerseVM/VVMNames.h"
#include "ULangUEUtils.h"
#include "UObject/Stack.h"
#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "uLang/JSON/JSON.h"

/* FSolarisBreakpointManager
 *****************************************************************************/

class FSolarisBreakpointManager
{
public:
	FSolarisBreakpointManager(TWeakPtr<FSolarisDebugDatabase> InDatabase) 
		: Database(InDatabase) 
	{}

	~FSolarisBreakpointManager()
	{ 
		RemoveAllBreakpoints(); 
	}

	enum EId : int32 { Unspecified = -1 };

	// Describes the source location of a breakpoint
	struct FSourceLocus
	{
		FSolarisDebugSnippetPath  Path;
		uLang::STextPosition      Locus; // 0-based locus
	};

	// Get the source locus of a given breakpoint
	const FSourceLocus* GetBreakpointLocus(EId Id)
	{
		const FBreakpoint* Breakpoint = ActiveBreakpoints.Find(Id);
		return Breakpoint ? &Breakpoint->Locus : nullptr;
	}

	// Replace database with updated one
	bool SetDatabase(TWeakPtr<FSolarisDebugDatabase> InDatabase)
	{ 
		if (InDatabase == Database)
		{
			return false;
		}

		// For now, just remove all existing breakpoints
		RemoveAllBreakpoints();

		// Then modify database
		Database = InDatabase;

		return true;
	}

	// Get pointer to database
	const TWeakPtr<FSolarisDebugDatabase>& GetDatabase() const { return Database; }

	// Check if a given code location is one of our breakpoints
	bool IsActiveBreakpoint(const uint8* Code)
	{
		return ActiveBreakpointCodeLocations.Contains(Code);
	}

	// Add and map a breakpoint
	EId AddBreakpoint(const FSolarisDebugSnippetPath& Path, const uLang::STextPosition& Locus)
	{
		// Check that database is still there
		if (!ensure(Database.IsValid()))
		{
			return EId::Unspecified;
		}

		TSharedPtr<FSolarisDebugDatabase> DatabasePin = Database.Pin();

		// Find snippet
		FSolarisDebugDatabase::ESnippetId SnippetId = DatabasePin->FindSnippet(Path);
		if (SnippetId == FSolarisDebugDatabase::ESnippetId::Unspecified)
		{
			return EId::Unspecified;
		}

		// Find tracepoint
		FSolarisDebugDatabase::ETracepointId TracepointId = DatabasePin->FindFirstTracepointAfterSourceCodeLocus(SnippetId, Locus);
		if (TracepointId == FSolarisDebugDatabase::ETracepointId::Unspecified)
		{
			return EId::Unspecified;
		}

		// Get properties of tracepoint
		TOptional<FSolarisDebugDatabase::FTracepoint> Tracepoint = DatabasePin->GetTracepoint(TracepointId);
		if (!Tracepoint)
		{
			return EId::Unspecified;
		}

		// Set the breakpoint
		check(*Tracepoint->Code == (IsActiveBreakpoint(Tracepoint->Code) ? EX_Breakpoint : EX_Tracepoint)); // Sanity check
		*Tracepoint->Code = EX_Breakpoint;

		// Remember the mapping
		CurrentId = EId(int32(CurrentId) + 1);
		ActiveBreakpoints.Add(CurrentId, FBreakpoint{ { Path, Tracepoint->Locus }, TracepointId });
		ActiveBreakpointCodeLocations.Add(Tracepoint->Code, CurrentId);

		return CurrentId;
	}

	// Remove and unmap a breakpoint
	bool RemoveBreakpoint(EId Id)
	{
		FBreakpoint* ActiveBreakpoint = ActiveBreakpoints.Find(Id);
		if (ensure(ActiveBreakpoint))
		{
			// Check that database is still there
			if (!ensure(Database.IsValid()))
			{
				return false;
			}

			TSharedPtr<FSolarisDebugDatabase> DatabasePin = Database.Pin();

			// Check with the database if the tracepoint is still valid
			TOptional<FSolarisDebugDatabase::FTracepoint> Tracepoint = DatabasePin->GetTracepoint(ActiveBreakpoint->TracepointId);
			if (Tracepoint)
			{
				// Tracepoint still exists - remove the breakpoint
				ActiveBreakpointCodeLocations.Remove(Tracepoint->Code, Id);
				if (!IsActiveBreakpoint(Tracepoint->Code))
				{
					check(*Tracepoint->Code == EX_Breakpoint);
					*Tracepoint->Code = EX_Tracepoint;
				}
			}
			else
			{
				// Remove code location for the breakpoint without attempting to access it
				uint8 const * const * CodeKey = ActiveBreakpointCodeLocations.FindKey(Id);
				if (ensure(CodeKey))
				{
					ActiveBreakpointCodeLocations.Remove(*CodeKey, Id);
				}
			}

			// And forget it
			ActiveBreakpoints.Remove(Id);

			return true;
		}

		return false;
	}

	// Remove all breakpoints associated with a given path
	void RemoveBreakpointsForPath(const FSolarisDebugSnippetPath& Path)
	{
		// Determine what to remove
		TArray<EId, TInlineAllocator<32>> BreakpointsToRemove;
		for (const TPair<EId, FBreakpoint>& Entry : ActiveBreakpoints)
		{
			if (Entry.Value.Locus.Path == Path)
			{
				BreakpointsToRemove.Add(Entry.Key);
			}
		}

		// Then remove it
		for (EId Id : BreakpointsToRemove)
		{
			RemoveBreakpoint(Id);
		}
	}

	// Remove all breakpoints
	void RemoveAllBreakpoints()
	{
		TArray<EId, TInlineAllocator<32>> BreakpointsToRemove;
		for (const TPair<EId, FBreakpoint>& Entry : ActiveBreakpoints)
		{
			BreakpointsToRemove.Add(Entry.Key);
		}
		for (EId Id : BreakpointsToRemove)
		{
			RemoveBreakpoint(Id);
		}
	}

private:

	// An active breakpoint
	struct FBreakpoint
	{
		FSourceLocus Locus; // Corresponding source location
		FSolarisDebugDatabase::ETracepointId TracepointId; // Corresponding tracepoint in the debug database
	};

	// Currently set and mapped breakpoints
	TMap<EId, FBreakpoint> ActiveBreakpoints;
	TMultiMap<const uint8*, EId> ActiveBreakpointCodeLocations;

	// The shared database of tracepoints
	TWeakPtr<FSolarisDebugDatabase> Database;

	// Global counter for generating new breakpoint ids
	static EId CurrentId;
};

FSolarisBreakpointManager::EId FSolarisBreakpointManager::CurrentId = FSolarisBreakpointManager::EId(0);

/* FSolarisDebuggeeConnection
 *****************************************************************************/

FSolarisDebuggeeConnection::FSolarisDebuggeeConnection(FSolarisDebuggee* InOwner, ESolarisDebugMessageClientId InClientId, TSharedPtr<FSolarisDebugDatabase> InDatabase)
	: Owner(InOwner)
	, ClientId(InClientId)
	, Dispatcher(this, this)
	, Breakpoints(new FSolarisBreakpointManager(InDatabase))
	, bRunning(true)
	, bDisconnectRequested(false)
{
	Owner->EnableBreakpointHandling(true);
}

FSolarisDebuggeeConnection::~FSolarisDebuggeeConnection()
{
	if (bRunning)
	{
		Owner->EnableBreakpointHandling(false);
	}
}

void FSolarisDebuggeeConnection::SetDatabase(TSharedPtr<FSolarisDebugDatabase> InDatabase)
{
	if (Breakpoints->SetDatabase(InDatabase))
	{
		// Notify client that things changed
		Dispatcher.SendEvent("initialized");
	}
}

bool FSolarisDebuggeeConnection::ProcessMessage(const TArray<uint8>& MessageBodyUTF8)
{
	return Dispatcher.ProcessMessage(uLang::CUTF8StringView(MessageBodyUTF8.GetData(), MessageBodyUTF8.GetData() + MessageBodyUTF8.Num())) == uLang::EResult::OK;
}

bool FSolarisDebuggeeConnection::ProcessPackageMapping(const TArray<uint8>& PackageMappingJsonUTF8)
{
	return ExplicitPackageMapping.UnSerialize(PackageMappingJsonUTF8);
}

void FSolarisDebuggeeConnection::OnBreakpointHit(const UObject* ActiveObject, const FFrame& StackFrame)
{
	if (bRunning)
	{
		// Check if this breakpoint was set by us
		if (Breakpoints->IsActiveBreakpoint(StackFrame.Code - 1))
		{
			// Capture current stack frame
			Snapshot.Reset(new FSolarisDebugSnapshot(ActiveObject, StackFrame, 3));

			// Notify client that we stopped on a breakpoint
			Dispatcher.SendEvent("stopped", R"({"reason": "breakpoint", "threadId": 0})");

			// We now no longer listen for breakpoints
			Owner->EnableBreakpointHandling(false);
			bRunning = false;
		}
	}
}

bool FSolarisDebuggeeConnection::SendMessage(const uLang::CUTF8String& MessageJSON) const
{
	if (ensure(Owner->GetClientInterface()))
	{
		Owner->GetClientInterface()->ProcessMessageForClient({ ClientId, ESolarisDebugMessageCommand::Message, { MessageJSON.AsUTF8(), MessageJSON.ByteLen() } });
	}
	return true;
}

uLang::TOptional<uLang::CUTF8String> FSolarisDebuggeeConnection::OnInitialize(const uLang::DAP::SInitializeRequestArguments& Arguments)
{
	// Remember the client's properties and capabilities for later
	ClientInfo = Arguments;

#if 1
	return uLang::CUTF8String(R"({
	"supportsConfigurationDoneRequest": true,
	"supportsInstructionBreakpoints": true
})");
#else
	return uLang::CUTF8String(R"({
	"supportsConfigurationDoneRequest": false,
	"supportsFunctionBreakpoints": false,
	"supportsConditionalBreakpoints": false,
	"supportsHitConditionalBreakpoints": false,
	"supportsEvaluateForHovers": false,
	"exceptionBreakpointFilters": [],
	"supportsStepBack": false,
	"supportsSetVariable": false,
	"supportsGotoTargetsRequest": false,
	"supportsStepInTargetsRequest": false,
	"supportsCompletionsRequest": false,
	"completionTriggerCharacters": [],
	"supportsModulesRequest": false,
	"additionalModuleColumns": [],
	"supportedChecksumAlgorithms": [],
	"supportsRestartRequest": false,
	"supportsExceptionOptions": false,
	"supportsValueFormattingOptions": false,
	"supportsExceptionInfoRequest": false,
	"supportTerminateDebuggeeConnection": false,
	"supportsDelayedStackTraceLoading": false,
	"supportsLoadedSourcesRequest": false,
	"supportsLogPoints": false,
	"supportsTerminateThreadsRequest": false,
	"supportsSetExpression": false,
	"supportsTerminateRequest": false,
	"supportsDataBreakpoints": false,
	"supportsReadMemoryRequest": false,
	"supportsDisassembleRequest": false,
	"supportsCancelRequest": false,
	"supportsBreakpointLocationsRequest": false,
	"supportsClipboardContext": false,
	"supportsSteppingGranularity": false,
	"supportsInstructionBreakpoints": true,
	"supportsExceptionFilterOptions": false
})");
#endif
}

uLang::TOptional<uLang::CUTF8String> FSolarisDebuggeeConnection::OnAttach(const uLang::DAP::SAttachRequestArguments& Arguments)
{
	Dispatcher.SendEvent("initialized");
	return uLang::EResult::Unspecified;
}

uLang::TOptional<uLang::CUTF8String> FSolarisDebuggeeConnection::OnDisconnect(const uLang::DAP::SDisconnectArguments& Arguments)
{
	bDisconnectRequested = true;
	return uLang::EResult::Unspecified;
}

uLang::TOptional<uLang::CUTF8String> FSolarisDebuggeeConnection::OnConfigurationDone(const uLang::DAP::SConfigurationDoneArguments& Arguments)
{
	return uLang::EResult::Unspecified;
}

uLang::TOptional<uLang::CUTF8String> FSolarisDebuggeeConnection::OnSetBreakpoints(const uLang::DAP::SSetBreakpointsArguments& Arguments)
{	
	// We rely on the path to exist
	if (!Arguments._Source._Path)
	{
		return uLang::EResult::Error;
	}

	// Database must exist, otherwise we cannot set breakpoints
	const TSharedPtr<FSolarisDebugDatabase>& Database = Breakpoints->GetDatabase().Pin();
	if (!Database.IsValid())
	{
		return uLang::EResult::Error;
	}

	// Try to resolve the given snippet path
	FSolarisDebugDatabase::ESnippetId SnippetId = FSolarisDebugDatabase::ESnippetId::Unspecified;
	// 1) Try looking up in the explicit package mapping
	FSolarisDebugSnippetPath BreakpointPath = ExplicitPackageMapping.MapPathFromClient(*Arguments._Source._Path);
	if (!BreakpointPath.VersePackageName.IsNone())
	{
		SnippetId = Database->FindSnippet(BreakpointPath);
	}
	if (SnippetId == FSolarisDebugDatabase::ESnippetId::Unspecified)
	{
		// 2) Try looking up in the implicit package mapping
		BreakpointPath = ImplicitPackageMapping.MapPathFromClient(*Arguments._Source._Path);
		if (BreakpointPath.VersePackageName.IsNone())
		{
			// 3) Search the debug database for a snippet with matching relative path
			SnippetId = Database->FuzzyFindSnippet(*Arguments._Source._Path, &BreakpointPath);
			if (SnippetId == FSolarisDebugDatabase::ESnippetId::Unspecified)
			{
				return uLang::EResult::Error;
			}

			uLang::CUTF8StringView ClientDirPath = Arguments._Source._Path->ToStringView().SubViewTrimEnd(BreakpointPath.PackageRelativePath.ByteLen() + 1);
			ImplicitPackageMapping.PackageNameToClientDirPath.Add(BreakpointPath.VersePackageName, uLang::FilePathUtils::NormalizePath(ClientDirPath));
		}
	}

	bool bLinesStartAt1 = !ClientInfo._LinesStartAt1 || *ClientInfo._LinesStartAt1; // true is the default if unspecified
	bool bColumnsStartAt1 = !ClientInfo._ColumnsStartAt1 || *ClientInfo._ColumnsStartAt1; // true is the default if unspecified

	// 1) Remove all existing breakpoints in the current file
	Breakpoints->RemoveBreakpointsForPath(BreakpointPath);

	// 2) Add new breakpoints
	TArray<FSolarisBreakpointManager::EId, TInlineAllocator<32>> BreakpointIds;
	if (Arguments._BreakPoints)
	{
		for (const uLang::DAP::SSourceBreakpoint& Breakpoint : *Arguments._BreakPoints)
		{
			uint32 Line0 = Breakpoint._Line - uint32(bLinesStartAt1); // 0-based line number
			uint32 Column0 = Breakpoint._Column ? *Breakpoint._Column - uint32(bLinesStartAt1) : uLang::uint32_invalid; // 0-based column number or unspecified
			FSolarisBreakpointManager::EId BreakpointId = Breakpoints->AddBreakpoint(BreakpointPath, { Line0, Column0 });
			if (BreakpointId != FSolarisBreakpointManager::Unspecified)
			{
				BreakpointIds.Add(BreakpointId);
			}
		}
	}

	// 3) Send response, informing the client which breakpoints were actually set
	uLang::CUTF8StringBuilder ResponseBody;
	ResponseBody.Append(R"({"breakpoints":[)");
	const char* Separator = "";
	for (FSolarisBreakpointManager::EId Id : BreakpointIds)
	{
		const FSolarisBreakpointManager::FSourceLocus* Locus = Breakpoints->GetBreakpointLocus(Id);
		if (Locus)
		{
			ResponseBody.AppendFormat(R"(%s{"id": %d, "verified": true, "line": %d})",
				Separator,
				int32(Id),
				int32(Locus->Locus._Row) + int32(bLinesStartAt1));
		}
		else
		{
			ResponseBody.AppendFormat(R"(%s{"verified": false})", Separator);
		}
		Separator = ", ";
	}
	ResponseBody.Append("]}");

	return ResponseBody.MoveToString();
}

uLang::TOptional<uLang::CUTF8String> FSolarisDebuggeeConnection::OnThreads(const uLang::DAP::SNoArguments& Arguments)
{
	return uLang::CUTF8String(R"({"threads": [{"id": 0, "name": "Game Thread"}]})");
}

uLang::TOptional<uLang::CUTF8String> FSolarisDebuggeeConnection::OnStackTrace(const uLang::DAP::SStackTraceArguments& Arguments)
{
	if (!Snapshot.IsValid())
	{
		return uLang::EResult::Error;
	}

	TSharedPtr<FSolarisDebugDatabase> Database = Breakpoints->GetDatabase().Pin();
	bool bLinesStartAt1 = !ClientInfo._LinesStartAt1 || *ClientInfo._LinesStartAt1; // true is the default if unspecified
	bool bColumnsStartAt1 = !ClientInfo._ColumnsStartAt1 || *ClientInfo._ColumnsStartAt1; // true is the default if unspecified

	uLang::CUTF8StringBuilder ResponseBody;
	ResponseBody.Append(R"({"stackFrames":[)");
	const char* Separator = "";
	for (const FSolarisStackFrame& Frame : Snapshot->StackFrames)
	{
		// Figure out the source locus of this stack frame
		TOptional<FSolarisDebugDatabase::FTracepoint> Tracepoint;
        FSolarisDebugDatabase::FFoundFunction FoundFunction = Database->FindFunction(Frame.Scope);
		if (FoundFunction)
		{
			FSolarisDebugDatabase::ETracepointId TracepointId = Database->FindLastTracepointBeforeByteCodeOffset(FoundFunction.Id, Frame.ByteCodeOffset);
			if (TracepointId != FSolarisDebugDatabase::ETracepointId::Unspecified)
			{
				Tracepoint = Database->GetTracepoint(TracepointId);
			}
		}

		if (Tracepoint)
		{
			const uLang::CUTF8String& SnippetPath = Database->GetSnippetPath(Tracepoint->SnippetId);
			FName VersePackageName = Database->GetVersePackageName(Tracepoint->SnippetId);
			uLang::CUTF8String ClientPath = ExplicitPackageMapping.MapPathToClient(VersePackageName, SnippetPath);
			if (ClientPath.IsEmpty())
			{
				ClientPath = ImplicitPackageMapping.MapPathToClient(VersePackageName, SnippetPath);
			}
			ResponseBody.AppendFormat(R"(%s{"id": %d, "name": "%s", "source": {"path": "%s"}, "line": %d, "column": %d})",
				Separator,
				int32(Frame.Id),
				FoundFunction.Name.AsCString(),
				*uLang::EscapeJSON(ClientPath.IsFilled() ? ClientPath : SnippetPath),
				Tracepoint->Locus._Row + int32(bLinesStartAt1),
				Tracepoint->Locus._Column + int32(bColumnsStartAt1));
		}
		else
		{
			ResponseBody.AppendFormat(R"(%s{"id": %d, "name": "%s", "line": 0, "column": 0})",
				Separator,
				int32(Frame.Id),
				FULangConversionUtils::FStringToULangStr(Frame.Scope->GetName()).AsCString());
		}
		Separator = ", ";
	}
	ResponseBody.Append("]}");

	return ResponseBody.MoveToString();
}

uLang::TOptional<uLang::CUTF8String> FSolarisDebuggeeConnection::OnScopes(const uLang::DAP::SScopesArguments& Arguments)
{
	uLang::CUTF8StringBuilder ResponseBody;
	ResponseBody.Append(R"({"scopes":[)");

	const FSolarisStackFrame* StackFrame = Snapshot->StackFrames.FindByPredicate([&Arguments](const FSolarisStackFrame& StackFrame) { return (StackFrame.Id == FSolarisStackFrame::EId(Arguments._FrameId)); });
	if (ensure(StackFrame))
	{
		ResponseBody.AppendFormat(R"({ "name": "Arguments", "presentationHint": "arguments", "variablesReference": %d, "expensive": false })", StackFrame->AggregateIndexParams + 1 );
		ResponseBody.Append(',');
		ResponseBody.AppendFormat(R"({ "name": "Locals", "presentationHint": "locals", "variablesReference": %d, "expensive": false })", StackFrame->AggregateIndexLocals + 1);
		if (StackFrame->AggregateIndexSelf != INDEX_NONE)
		{
			ResponseBody.Append(',');
			ResponseBody.AppendFormat(R"({ "name": "Self", "presentationHint": "locals", "variablesReference": %d, "expensive": false })", StackFrame->AggregateIndexSelf + 1);
		}
	}

	ResponseBody.Append("]}");

	return ResponseBody.MoveToString();
}

uLang::TOptional<uLang::CUTF8String> FSolarisDebuggeeConnection::OnVariables(const uLang::DAP::SVariablesArguments& Arguments)
{
	uLang::CUTF8StringBuilder ResponseBody;
	ResponseBody.Append(R"({"variables":[)");

	if (ensure(Snapshot->Aggregates.IsValidIndex(Arguments._VariablesReference - 1)))
	{
		const FSolarisAggregate& Aggregate = Snapshot->Aggregates[Arguments._VariablesReference - 1];
		const char* Separator = "";
		for (const FSolarisVariable& Variable : Aggregate.Variables)
		{
			ResponseBody.AppendFormat(R"(%s{ "name": "%s", "value": "%s", "variablesReference": %d, "expensive": false })",
				Separator,
				FULangConversionUtils::FStringToULangStr(DemangleVariableName(Variable.Name)).AsCString(),
				*uLang::EscapeJSON(Variable.Value),
				Variable.ChildAggregateIndex != INDEX_NONE ? Variable.ChildAggregateIndex + 1 : 0);
			Separator = ", ";
		}
	}

	ResponseBody.Append("]}");

	return ResponseBody.MoveToString();
}

uLang::TOptional<uLang::CUTF8String> FSolarisDebuggeeConnection::OnContinue(const uLang::DAP::SContinueArguments& Arguments)
{
	// The client now thinks we are running
	bRunning = true;

	// Listen for breakpoints again
	Owner->EnableBreakpointHandling(true);

	return uLang::EResult::Unspecified;
}

FString FSolarisDebuggeeConnection::DemangleVariableName(const FName PotentiallyMangledName)
{
	return Verse::Names::UEPropToVerseName(PotentiallyMangledName);
}
