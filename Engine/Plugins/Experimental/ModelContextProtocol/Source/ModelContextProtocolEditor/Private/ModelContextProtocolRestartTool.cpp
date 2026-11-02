// Copyright Epic Games, Inc. All Rights Reserved.
// UE 5.9 (MCP-11): restart_editor, a top-level MCP tool that restarts this editor with the same command line (plus
// optional extra arguments). 5.9-only file (not in //UE6/Main). Clients reconnect through the instance registry (the
// stdio bridge ue_mcp_bridge.py does it for them and keeps their session).

#include "ModelContextProtocolRestartTool.h"

#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/PlatformProcess.h"
#include "IModelContextProtocolModule.h"
#include "IModelContextProtocolTool.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreMisc.h"
#include "Misc/Paths.h"
#include "ModelContextProtocol.h"
#include "ModelContextProtocolToolResults.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UnrealEdMisc.h"

namespace UE::ModelContextProtocol::UE59
{
	namespace RestartTool
	{
		struct FRestartEditorTool : IModelContextProtocolTool
		{
			virtual FString GetName() const override { return TEXT("restart_editor"); }

			virtual FString GetDescription() const override
			{
				return TEXT("Restart this Unreal Editor with the same command line (plus extra_args). The answer comes before the "
					"editor quits. Unsaved changes are not saved. The new process writes a new instance record "
					"(%LOCALAPPDATA%/UnrealEngine/Instances/<pid>.json); send initialize again, or use the stdio bridge "
					"(ue_mcp_bridge.py), which reconnects by itself. Jobs and sessions of the old process are gone.");
			}

			virtual TSharedPtr<FJsonObject> GetInputJsonSchema() const override
			{
				const TSharedRef<FJsonObject> Schema = MakeShared<FJsonObject>();
				Schema->SetStringField(TEXT("type"), TEXT("object"));
				const TSharedRef<FJsonObject> Properties = MakeShared<FJsonObject>();
				const TSharedRef<FJsonObject> ExtraArgs = MakeShared<FJsonObject>();
				ExtraArgs->SetStringField(TEXT("type"), TEXT("string"));
				ExtraArgs->SetStringField(TEXT("description"), TEXT("Arguments appended to the command line of the new process (optional)."));
				Properties->SetObjectField(TEXT("extra_args"), ExtraArgs);
				Schema->SetObjectField(TEXT("properties"), Properties);
				return Schema;
			}

			virtual TSharedPtr<FJsonObject> GetAnnotations() const override
			{
				const TSharedRef<FJsonObject> Annotations = MakeShared<FJsonObject>();
				Annotations->SetBoolField(TEXT("readOnlyHint"), false);
				Annotations->SetBoolField(TEXT("destructiveHint"), true);
				return Annotations;
			}

			virtual FModelContextProtocolToolResult Run(const TSharedPtr<FJsonObject>& Params) override
			{
				if (!GIsEditor || IsRunningCommandlet())
				{
					return MakeErrorResult(TEXT("restart_editor works in an editor only (not a commandlet or game)."));
				}
				if (IsEngineExitRequested())
				{
					return MakeErrorResult(TEXT("The editor is already quitting."));
				}
				FString ExtraArgs;
				if (Params.IsValid())
				{
					Params->TryGetStringField(TEXT("extra_args"), ExtraArgs);
				}
				ExtraArgs.TrimStartAndEndInline();
				TOptional<FString> NewCommandLine;
				if (!ExtraArgs.IsEmpty())
				{
					NewCommandLine = FString(FCommandLine::Get()) + TEXT(" ") + ExtraArgs;
				}
				const uint32 Pid = FPlatformProcess::GetCurrentProcessId();
				UE_LOGF(LogModelContextProtocol, Display, "restart_editor: restarting the editor (pid %u)%ls%ls.", Pid, ExtraArgs.IsEmpty() ? TEXT("") : TEXT(" with "), *ExtraArgs);

				// Restart after this answer has gone out: the HTTP response is written on a later tick.
				FTSTicker::GetCoreTicker().AddTicker(TEXT("UE59McpRestartEditor"), 0.5f, [NewCommandLine](float)
				{
					// The new process is spawned when this one exits (FUnrealEdMisc::OnExit), without a save prompt.
					FUnrealEdMisc::Get().RestartEditor(/*bWarn*/ false, NewCommandLine);
					// RestartEditor closes the main frame; a headless editor (-nullrhi, no main window) may not close by that
					// alone, so ask the engine to exit when it is still running a few seconds later.
					FTSTicker::GetCoreTicker().AddTicker(TEXT("UE59McpRestartEditorExit"), 5.0f, [](float)
					{
						if (!IsEngineExitRequested())
						{
							RequestEngineExit(TEXT("MCP restart_editor"));
						}
						return false;
					});
					return false;
				});

				const TSharedRef<FJsonObject> Answer = MakeShared<FJsonObject>();
				Answer->SetBoolField(TEXT("restarting"), true);
				Answer->SetNumberField(TEXT("pid"), Pid);
				Answer->SetStringField(TEXT("project"), FPaths::IsProjectFilePathSet() ? FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath()) : FString());
				Answer->SetStringField(TEXT("next"), TEXT("Wait for a new instance record of this project (python ue_mcp_instances.py wait --project <project>), then initialize again."));
				FString Text;
				const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
				FJsonSerializer::Serialize(Answer, Writer);
				return MakeTextResult(Text);
			}
		};

		TSharedPtr<IModelContextProtocolTool> RegisteredTool;
		FDelegateHandle RefreshHandle;

		void AddToModule()
		{
			if (IModelContextProtocolModule* Module = IModelContextProtocolModule::Get())
			{
				if (!Module->FindTool(RegisteredTool->GetName()))
				{
					Module->AddTool(RegisteredTool.ToSharedRef());
				}
			}
		}
	}

	void RegisterRestartTool()
	{
		IModelContextProtocolModule* Module = IModelContextProtocolModule::Get();
		if (!Module || RestartTool::RegisteredTool.IsValid())
		{
			return;
		}
		RestartTool::RegisteredTool = MakeShared<RestartTool::FRestartEditorTool>();
		RestartTool::AddToModule();
		// RefreshTools() drops every tool and asks the providers to add theirs again.
		RestartTool::RefreshHandle = Module->OnRefreshTools().AddStatic(&RestartTool::AddToModule);
	}

	void UnregisterRestartTool()
	{
		if (RestartTool::RegisteredTool.IsValid())
		{
			if (IModelContextProtocolModule* Module = IModelContextProtocolModule::Get())
			{
				Module->OnRefreshTools().Remove(RestartTool::RefreshHandle);
				Module->RemoveTool(RestartTool::RegisteredTool.ToSharedRef());
			}
			RestartTool::RegisteredTool.Reset();
		}
	}
}
