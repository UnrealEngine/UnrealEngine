// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraEventHandlerAssetOperations.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "EditApi/NiagaraEditApiEventHandlers.h"
#include "EditApi/NiagaraEditApiSubsystem.h"
#include "Editor.h"
#include "IPythonScriptPlugin.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Misc/ScopedCVar.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraScriptMergeManager.h"
#include "NiagaraSystem.h"
#include "PythonScriptTypes.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "UObject/StrongObjectPtr.h"

BEGIN_DEFINE_SPEC(FNiagaraEditApiEventHandlersSpec, "Niagara.Editor.EditApi.EventHandlers", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TUniquePtr<FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer> Transactions;
	TStrongObjectPtr<UNiagaraEmitter> BaseEmitter;
	TStrongObjectPtr<UNiagaraSystem> System;
	FNiagaraEmitterHandle Emitter;
	UNiagaraEditApiEventHandlers* Api = nullptr;

	FString CaptureError(TFunction<void()>&& Call);
END_DEFINE_SPEC(FNiagaraEditApiEventHandlersSpec)

FString FNiagaraEditApiEventHandlersSpec::CaptureError(TFunction<void()>&& Call)
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogScript, ELogVerbosity::Error);
	FScopedScriptExceptionCapture Capture;
	FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Call));
	return Capture.GetCapturedMessage();
}

void FNiagaraEditApiEventHandlersSpec::Define()
{
	BeforeEach([this]()
	{
		Transactions = MakeUnique<FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer>();
		BaseEmitter.Reset(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
		FNiagaraEventScriptProperties Properties;
		Properties.SpawnNumber = 1;
		UE::Niagara::AssetOperations::CreateEventHandler(FNiagaraEmitterHandle(*BaseEmitter, BaseEmitter->GetExposedVersion().VersionGuid), Properties);
		System.Reset(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(BaseEmitter.Get()));
		Emitter = System->GetEmitterHandles()[0];
		Api = GEditor->GetEditorSubsystem<UNiagaraEditApiSubsystem>()->EventHandlers;
		Transactions->Reset();
	});

	AfterEach([this]()
	{
		System->KillAllActiveCompilations();
		FNiagaraScriptMergeManager::Get()->ClearMergeAdapterCache();
		Transactions.Reset();
		Emitter = FNiagaraEmitterHandle();
		System.Reset();
		BaseEmitter.Reset();
		Api = nullptr;
	});

	It("lists creates edits and removes handlers through the shared operations", [this]()
	{
		FNiagaraEventScriptProperties Properties;
		Properties.SpawnNumber = 3;
		const FNiagaraEventHandlerHandle Handler = Api->CreateEventHandler(Emitter, Properties);
		if (!TestTrue(TEXT("Created handler"), Handler.IsValid()))
		{
			return;
		}

		TestTrue(TEXT("Handler appears in discovery"), Api->GetEventHandlers(Emitter).Contains(Handler));
		TestFalse(TEXT("Created handler is local"), Api->IsEventHandlerInherited(Handler));
		Properties = Api->GetEventHandlerProperties(Handler);
		Properties.SpawnNumber = 9;
		TestEqual(TEXT("Editing a value copy does not commit"), Handler.GetProperties()->SpawnNumber, 3u);
		Api->SetEventHandlerProperties(Handler, Properties);
		TestEqual(TEXT("API commits through native settings"), Handler.GetProperties()->SpawnNumber, 9u);
		TestTrue(TEXT("Undo API settings edit"), GEditor->UndoTransaction());
		TestEqual(TEXT("Undo restores previous settings"), Api->GetEventHandlerProperties(Handler).SpawnNumber, 3u);
		TestTrue(TEXT("Redo API settings edit"), GEditor->RedoTransaction());
		TestEqual(TEXT("Redo restores committed settings"), Api->GetEventHandlerProperties(Handler).SpawnNumber, 9u);
		Api->RemoveEventHandler(Handler);
		TestFalse(TEXT("Removed handler leaves discovery"), Api->GetEventHandlers(Emitter).Contains(Handler));
		TestEqual(TEXT("Inherited sibling remains"), Api->GetEventHandlers(Emitter).Num(), 1);
	});

	It("overrides and resets inherited settings but reports inherited deletion", [this]()
	{
		const TArray<FNiagaraEventHandlerHandle> Handlers = Api->GetEventHandlers(Emitter);
		if (!TestEqual(TEXT("Inherited handler is available"), Handlers.Num(), 1))
		{
			return;
		}

		const FNiagaraEventHandlerHandle Handler = Handlers[0];
		TestTrue(TEXT("Inheritance is discoverable"), Api->IsEventHandlerInherited(Handler));
		FNiagaraEventScriptProperties Properties = Api->GetEventHandlerProperties(Handler);
		Properties.SpawnNumber = 5;
		Api->SetEventHandlerProperties(Handler, Properties);
		Api->ResetEventHandlerToBase(Handler);
		TestEqual(TEXT("Reset restores the parent settings"), Api->GetEventHandlerProperties(Handler).SpawnNumber, 1u);
		const FString Error = CaptureError([this, Handler]()
		{
			Api->RemoveEventHandler(Handler);
		});
		TestTrue(TEXT("Deletion explains inheritance"), Error.Contains(TEXT("Inherited")));
		TestTrue(TEXT("Refused deletion preserves the handler"), Api->GetEventHandlers(Emitter).Contains(Handler));
	});

	It("reports invalid handler and emitter identities without changing other handlers", [this]()
	{
		TestTrue(TEXT("Empty handler reports an error"), !CaptureError([this]()
		{
			Api->GetEventHandlerProperties(FNiagaraEventHandlerHandle());
		}).IsEmpty());
		TestTrue(TEXT("Invalid emitter reports an error"), !CaptureError([this]()
		{
			Api->CreateEventHandler(FNiagaraEmitterHandle(), FNiagaraEventScriptProperties());
		}).IsEmpty());
		UNiagaraStatelessEmitter* StatelessEmitter = NewObject<UNiagaraStatelessEmitter>(System.Get());
		const FNiagaraEmitterHandle StatelessHandle(*StatelessEmitter);
		TestTrue(TEXT("Stateless creation reports an error"), !CaptureError([this, &StatelessHandle]()
		{
			Api->CreateEventHandler(StatelessHandle, FNiagaraEventScriptProperties());
		}).IsEmpty());
		TestTrue(TEXT("Stateless discovery reports an error"), !CaptureError([this, &StatelessHandle]()
		{
			Api->GetEventHandlers(StatelessHandle);
		}).IsEmpty());

		const FNiagaraEventHandlerHandle Handler = Api->CreateEventHandler(Emitter, FNiagaraEventScriptProperties());
		if (!TestTrue(TEXT("Created handler"), Handler.IsValid()))
		{
			return;
		}

		Api->RemoveEventHandler(Handler);
		TestTrue(TEXT("Removed script reports an error"), !CaptureError([this, Handler]()
		{
			Api->SetEventHandlerProperties(Handler, FNiagaraEventScriptProperties());
		}).IsEmpty());
		TestEqual(TEXT("Only the inherited handler remains"), Api->GetEventHandlers(Emitter).Num(), 1);
	});

	It("exposes typed discovery and authoring to Python with property access enforced", [this]()
	{
		IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
		if (Python == nullptr || !Python->IsPythonAvailable())
		{
			AddInfo(TEXT("Skipped Python authoring checks: Python is unavailable."));
			return;
		}

		FScopedCVar<bool> EnforceAccess(TEXT("Editor.Scripting.EnforceEditorPropertyAccess"), true);
		FPythonCommandEx PythonCommand;
		PythonCommand.ExecutionMode = EPythonCommandExecutionMode::ExecuteFile;
		const FString PythonSource = FString::Printf(TEXT(
			"import unreal\n"
			"system = unreal.find_object(None, '%s')\n"
			"emitter = system.emitter_handles[0]\n"
			"api = unreal.get_editor_subsystem(unreal.NiagaraEditApiSubsystem).event_handlers\n"
			"before = api.get_event_handlers(emitter)\n"
			"properties = unreal.NiagaraEventScriptProperties()\n"
			"properties.set_editor_property('spawn_number', 3)\n"
			"handler = api.create_event_handler(emitter, properties)\n"
			"assert isinstance(handler, unreal.NiagaraEventHandlerHandle)\n"
			"assert handler in api.get_event_handlers(emitter)\n"
			"properties = api.get_event_handler_properties(handler)\n"
			"properties.set_editor_property('spawn_number', 7)\n"
			"assert api.get_event_handler_properties(handler).get_editor_property('spawn_number') == 3\n"
			"api.set_event_handler_properties(handler, properties)\n"
			"assert api.get_event_handler_properties(handler).get_editor_property('spawn_number') == 7\n"
			"api.remove_event_handler(handler)\n"
			"assert api.get_event_handlers(emitter) == before\n"
			"try:\n"
			"    api.set_event_handler_properties(handler, properties)\n"
			"except Exception:\n"
			"    pass\n"
			"else:\n"
			"    raise AssertionError('A removed handler remained editable')\n"), *System->GetPathName());
		// Isolate console state and keep assertions enabled regardless of interpreter settings.
		PythonCommand.Command = FString::Printf(TEXT("exec(compile(\"%s\", \"<NiagaraEventHandlerTest>\", \"exec\", optimize=0), {})"), *PythonSource.ReplaceCharWithEscapedChar());
		// The removed-handler check raises on purpose, and the script exception it throws is logged as a warning.
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogScript, ELogVerbosity::Error);
		if (!TestTrue(TEXT("Python can discover and edit handlers"), Python->ExecPythonCommandEx(PythonCommand)))
		{
			for (const FPythonLogOutputEntry& Entry : PythonCommand.LogOutput)
			{
				AddError(Entry.Output);
			}
		}
	});
}

#endif
