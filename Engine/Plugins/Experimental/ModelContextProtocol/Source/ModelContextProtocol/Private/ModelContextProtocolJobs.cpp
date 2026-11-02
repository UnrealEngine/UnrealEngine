// Copyright Epic Games, Inc. All Rights Reserved.
// UE 5.9 (MCP-10): a job API for tool calls that outlast a client's timeout. 5.9-only file (not in //UE6/Main).

#include "ModelContextProtocolJobs.h"
#include "ModelContextProtocolUE59.h"

#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformTime.h"
#include "Misc/DateTime.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "ModelContextProtocol.h"
#include "ModelContextProtocolSession.h"
#include "ModelContextProtocolToolResults.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace UE::ModelContextProtocol::UE59
{
	namespace Jobs
	{
		constexpr double KeepFinishedSeconds = 30.0 * 60.0;
		constexpr double MaxWaitSeconds = 100.0;

		enum class EStatus : uint8 { Running, Succeeded, Failed, Cancelled };

		const TCHAR* ToString(EStatus Status)
		{
			switch (Status)
			{
			case EStatus::Running: return TEXT("running");
			case EStatus::Succeeded: return TEXT("succeeded");
			case EStatus::Failed: return TEXT("failed");
			default: return TEXT("cancelled");
			}
		}

		struct FJob
		{
			FString Id;
			FString ToolsetName;
			FString ToolName;
			FDateTime StartedUtc;
			double StartSeconds = 0.0;
			double EndSeconds = 0.0;
			EStatus Status = EStatus::Running;
			TSharedPtr<FJsonObject> Result;
			TSharedPtr<IModelContextProtocolTool> Tool;
			FModelContextProtocolToolRequestId RequestId;
			// Partial output (what the tool printed so far) and progress, reported while it runs.
			FString Output;
			int64 OutputDropped = 0; // characters cut from the front to keep Output under MaxOutputChars
			double Progress = -1.0;
			double Total = 0.0;
			FString Message;
		};

		constexpr int32 MaxOutputChars = 1024 * 1024;
		constexpr int32 MaxOutputPerAnswer = 64 * 1024;

		FCriticalSection Lock;
		TMap<FString, TSharedRef<FJob>> AllJobs;

		/** The job whose tool is being started on this thread (start_job sets it around RunAsync). */
		thread_local FString CurrentJobIdOnThisThread;

		void PurgeLocked()
		{
			const double Now = FPlatformTime::Seconds();
			for (auto It = AllJobs.CreateIterator(); It; ++It)
			{
				if (It.Value()->Status != EStatus::Running && Now - It.Value()->EndSeconds > KeepFinishedSeconds)
				{
					It.RemoveCurrent();
				}
			}
		}

		TSharedPtr<FJob> Find(const FString& Id)
		{
			FScopeLock ScopeLock(&Lock);
			PurgeLocked();
			const TSharedRef<FJob>* Job = AllJobs.Find(Id);
			return Job ? TSharedPtr<FJob>(*Job) : TSharedPtr<FJob>();
		}

		/** OutputOffset < 0: no output fields (list_jobs). Otherwise the output from that offset (a character count since the
		 *  job started; output_next_offset is the value to pass next time), at most MaxOutputPerAnswer characters. */
		TSharedRef<FJsonObject> Describe(const FJob& Job, bool bWithResult, int64 OutputOffset = 0)
		{
			FScopeLock ScopeLock(&Lock);
			const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
			Object->SetStringField(TEXT("job_id"), Job.Id);
			Object->SetStringField(TEXT("status"), ToString(Job.Status));
			Object->SetStringField(TEXT("tool"), Job.ToolsetName.IsEmpty() ? Job.ToolName : Job.ToolsetName + TEXT(".") + Job.ToolName);
			Object->SetStringField(TEXT("started_utc"), Job.StartedUtc.ToIso8601());
			const double End = Job.Status == EStatus::Running ? FPlatformTime::Seconds() : Job.EndSeconds;
			Object->SetNumberField(TEXT("elapsed_seconds"), FMath::RoundToDouble((End - Job.StartSeconds) * 10.0) / 10.0);
			if (Job.Progress >= 0.0)
			{
				Object->SetNumberField(TEXT("progress"), Job.Progress);
				if (Job.Total > 0.0)
				{
					Object->SetNumberField(TEXT("total"), Job.Total);
				}
			}
			if (!Job.Message.IsEmpty())
			{
				Object->SetStringField(TEXT("message"), Job.Message);
			}
			if (OutputOffset >= 0)
			{
				const int64 Length = Job.OutputDropped + Job.Output.Len();
				int64 From = FMath::Clamp<int64>(OutputOffset, Job.OutputDropped, Length);
				if (Length - From > MaxOutputPerAnswer)
				{
					From = Length - MaxOutputPerAnswer; // the newest part; output_skipped says how much was left out
					Object->SetNumberField(TEXT("output_skipped"), static_cast<double>(From - FMath::Max<int64>(OutputOffset, 0)));
				}
				Object->SetStringField(TEXT("output"), Job.Output.Mid(static_cast<int32>(From - Job.OutputDropped)));
				Object->SetNumberField(TEXT("output_next_offset"), static_cast<double>(Length));
				Object->SetNumberField(TEXT("output_length"), static_cast<double>(Length));
			}
			if (bWithResult && Job.Result.IsValid())
			{
				Object->SetObjectField(TEXT("result"), Job.Result);
			}
			return Object;
		}

		int64 ReadOutputOffset(const TSharedPtr<FJsonObject>& Params)
		{
			double Offset = 0.0;
			return (Params.IsValid() && Params->TryGetNumberField(TEXT("output_offset"), Offset)) ? FMath::Max<int64>(0, static_cast<int64>(Offset)) : 0;
		}

		FModelContextProtocolToolResult MakeJsonTextResult(const TSharedRef<FJsonObject>& Object, bool bIsError = false)
		{
			FString Text;
			const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
			FJsonSerializer::Serialize(Object, Writer);
			FModelContextProtocolToolResult Result = MakeTextResult(Text);
			if (bIsError && Result.JsonObject.IsValid())
			{
				Result.JsonObject->SetBoolField(TEXT("isError"), true);
			}
			return Result;
		}

		TSharedRef<FJsonObject> MakeSchema(const TArray<TTuple<FString, FString, FString>>& Properties, const TArray<FString>& Required)
		{
			const TSharedRef<FJsonObject> Schema = MakeShared<FJsonObject>();
			Schema->SetStringField(TEXT("type"), TEXT("object"));
			const TSharedRef<FJsonObject> Props = MakeShared<FJsonObject>();
			for (const TTuple<FString, FString, FString>& Property : Properties)
			{
				const TSharedRef<FJsonObject> Prop = MakeShared<FJsonObject>();
				Prop->SetStringField(TEXT("type"), Property.Get<1>());
				Prop->SetStringField(TEXT("description"), Property.Get<2>());
				Props->SetObjectField(Property.Get<0>(), Prop);
			}
			Schema->SetObjectField(TEXT("properties"), Props);
			TArray<TSharedPtr<FJsonValue>> RequiredValues;
			for (const FString& Name : Required)
			{
				RequiredValues.Add(MakeShared<FJsonValueString>(Name));
			}
			Schema->SetArrayField(TEXT("required"), RequiredValues);
			return Schema;
		}

		TSharedPtr<FJsonObject> ReadOnlyAnnotations(bool bReadOnly)
		{
			const TSharedRef<FJsonObject> Annotations = MakeShared<FJsonObject>();
			Annotations->SetBoolField(TEXT("readOnlyHint"), bReadOnly);
			return Annotations;
		}

		struct FJobTool : IModelContextProtocolTool
		{
			FJobTool(FString InName, FString InDescription, TSharedRef<FJsonObject> InSchema, bool bInReadOnly)
				: Name(MoveTemp(InName)), Description(MoveTemp(InDescription)), Schema(MoveTemp(InSchema)), bReadOnly(bInReadOnly) {}
			virtual FString GetName() const override { return Name; }
			virtual FString GetDescription() const override { return Description; }
			virtual TSharedPtr<FJsonObject> GetInputJsonSchema() const override { return Schema; }
			virtual TSharedPtr<FJsonObject> GetAnnotations() const override { return ReadOnlyAnnotations(bReadOnly); }
			FString Name;
			FString Description;
			TSharedRef<FJsonObject> Schema;
			bool bReadOnly = true;
		};

		struct FStartJobTool : FJobTool
		{
			FStartJobTool(FResolveJobToolDelegate InResolve)
				: FJobTool(TEXT("start_job"),
					TEXT("Start a tool call as a job and return its job_id at once. Same arguments as call_tool (toolset_name, tool_name, arguments). Use for calls that may take longer than your client's timeout; then wait_job, get_job or cancel_job."),
					MakeSchema({ MakeTuple(FString(TEXT("toolset_name")), FString(TEXT("string")), FString(TEXT("Toolset of the tool; omit for a top-level MCP tool."))),
						MakeTuple(FString(TEXT("tool_name")), FString(TEXT("string")), FString(TEXT("Name of the tool to run."))),
						MakeTuple(FString(TEXT("arguments")), FString(TEXT("object")), FString(TEXT("The tool's arguments."))) }, { TEXT("tool_name") }),
					/*bReadOnly*/ false)
				, Resolve(MoveTemp(InResolve)) {}

			virtual FModelContextProtocolToolResult Run(const TSharedPtr<FJsonObject>& Params) override
			{
				FString ToolsetName, ToolName;
				if (!Params.IsValid() || !Params->TryGetStringField(TEXT("tool_name"), ToolName) || ToolName.IsEmpty())
				{
					return MakeErrorResult(TEXT("Expected non-empty string parameter: tool_name"));
				}
				Params->TryGetStringField(TEXT("toolset_name"), ToolsetName);
				if (ToolsetName.IsEmpty())
				{
					for (const TCHAR* JobTool : { TEXT("start_job"), TEXT("get_job"), TEXT("wait_job"), TEXT("cancel_job"), TEXT("list_jobs") })
					{
						if (ToolName.Equals(JobTool, ESearchCase::IgnoreCase))
						{
							return MakeErrorResult(TEXT("A job cannot run a job tool."));
						}
					}
				}
				const TSharedPtr<FJsonObject>* ArgumentsObject = nullptr;
				Params->TryGetObjectField(TEXT("arguments"), ArgumentsObject);
				const TSharedPtr<FJsonObject> Arguments = (ArgumentsObject && ArgumentsObject->IsValid()) ? *ArgumentsObject : MakeShared<FJsonObject>();

				const TSharedPtr<IModelContextProtocolTool> Tool = Resolve ? Resolve(ToolsetName, ToolName) : nullptr;
				if (!Tool.IsValid())
				{
					return MakeErrorResult(FString::Printf(TEXT("Tool '%s' not found"), *ToolName));
				}
				// Read-only mode applies to the resolved tool too (a top-level tool when toolset_name is empty).
				if (const TOptional<FString> ReadOnlyRefusal = GetReadOnlyRefusal(*Tool))
				{
					return MakeErrorResult(ReadOnlyRefusal.GetValue());
				}

				const TSharedRef<FJob> Job = MakeShared<FJob>();
				do
				{
					// Not guessable, not time-based (FGuid::NewGuid is timestamp-based on some platforms).
					const FString Random = MakeSecureRandomHex(12);
					Job->Id = TEXT("job-") + (Random.IsEmpty() ? FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower() : Random);
				}
				while (Find(Job->Id).IsValid());
				Job->ToolsetName = ToolsetName;
				Job->ToolName = ToolName;
				Job->StartedUtc = FDateTime::UtcNow();
				Job->StartSeconds = FPlatformTime::Seconds();
				Job->Tool = Tool;
				Job->RequestId = FModelContextProtocolToolRequestId(MakeShared<FJsonValueString>(Job->Id), FGuid::NewGuid());
				{
					FScopeLock ScopeLock(&Lock);
					PurgeLocked();
					AllJobs.Add(Job->Id, Job);
				}
				UE_LOGF(LogModelContextProtocol, Log, "Job %ls started: %ls%ls%ls", *Job->Id, *ToolsetName, ToolsetName.IsEmpty() ? TEXT("") : TEXT("."), *ToolName);
				const TWeakPtr<FJob> WeakJob = Job;
				// A tool that reports output (toolset_registry.report_output, Python's stdout in execute_python) reads the job id
				// while it starts: ModelContextProtocolJobLibrary.GetCurrentJobId.
				const FString PreviousJobId = CurrentJobIdOnThisThread;
				CurrentJobIdOnThisThread = Job->Id;
				ON_SCOPE_EXIT { CurrentJobIdOnThisThread = PreviousJobId; };
				Tool->RunAsync(Job->RequestId, Arguments, [WeakJob](const FModelContextProtocolToolResult& Result)
				{
					if (const TSharedPtr<FJob> Finished = WeakJob.Pin())
					{
						FScopeLock ScopeLock(&Lock);
						if (Finished->Status != EStatus::Running)
						{
							return; // cancelled earlier
						}
						bool bIsError = false;
						if (Result.JsonObject.IsValid())
						{
							Result.JsonObject->TryGetBoolField(TEXT("isError"), bIsError);
						}
						Finished->Result = Result.JsonObject;
						Finished->Status = bIsError ? EStatus::Failed : EStatus::Succeeded;
						Finished->EndSeconds = FPlatformTime::Seconds();
						Finished->Tool.Reset();
					}
				});
				return MakeJsonTextResult(Describe(*Job, /*bWithResult*/ true));
			}

			FResolveJobToolDelegate Resolve;
		};

		struct FGetJobTool : FJobTool
		{
			FGetJobTool()
				: FJobTool(TEXT("get_job"), TEXT("Status of a job (running, succeeded, failed, cancelled), its output so far (from output_offset; pass the returned output_next_offset next time), progress and, when finished, the tool's result."),
					MakeSchema({ MakeTuple(FString(TEXT("job_id")), FString(TEXT("string")), FString(TEXT("The id start_job returned."))),
						MakeTuple(FString(TEXT("output_offset")), FString(TEXT("number")), FString(TEXT("Return output from this offset (default 0: all of it)."))) }, { TEXT("job_id") }), true) {}

			virtual FModelContextProtocolToolResult Run(const TSharedPtr<FJsonObject>& Params) override
			{
				FString Id;
				const TSharedPtr<FJob> Job = (Params.IsValid() && Params->TryGetStringField(TEXT("job_id"), Id)) ? Find(Id) : nullptr;
				if (!Job.IsValid())
				{
					return MakeErrorResult(FString::Printf(TEXT("No job '%s' (finished jobs are kept for 30 minutes)."), *Id));
				}
				return MakeJsonTextResult(Describe(*Job, true, ReadOutputOffset(Params)));
			}
		};

		struct FPendingWait
		{
			TSharedPtr<bool> bDone;
			IModelContextProtocolTool::FResultCallback OnComplete;
			FTSTicker::FDelegateHandle Ticker;
		};
		/** Waits still running (wait_job calls whose job is not done and whose deadline has not passed). Under Lock. */
		TMap<FModelContextProtocolToolRequestId, FPendingWait> AllWaits;

		struct FWaitJobTool : FJobTool
		{
			FWaitJobTool()
				: FJobTool(TEXT("wait_job"), TEXT("Wait until a job finishes or timeout_seconds pass (default 60, at most 100), then return its status, its output since output_offset and, when finished, its result. A job still running is not an error."),
					MakeSchema({ MakeTuple(FString(TEXT("job_id")), FString(TEXT("string")), FString(TEXT("The id start_job returned."))),
						MakeTuple(FString(TEXT("timeout_seconds")), FString(TEXT("number")), FString(TEXT("How long to wait, at most 100."))),
						MakeTuple(FString(TEXT("output_offset")), FString(TEXT("number")), FString(TEXT("Return output from this offset (the output_next_offset of the previous answer)."))) }, { TEXT("job_id") }), true) {}

			using IModelContextProtocolTool::RunAsync;
			virtual void RunAsync(const FModelContextProtocolToolRequestId& RequestId, const TSharedPtr<FJsonObject>& Params, const FResultCallback& OnComplete) override
			{
				FString Id;
				const TSharedPtr<FJob> Job = (Params.IsValid() && Params->TryGetStringField(TEXT("job_id"), Id)) ? Find(Id) : nullptr;
				if (!Job.IsValid())
				{
					OnComplete(MakeErrorResult(FString::Printf(TEXT("No job '%s' (finished jobs are kept for 30 minutes)."), *Id)));
					return;
				}
				double Timeout = 60.0;
				if (Params->TryGetNumberField(TEXT("timeout_seconds"), Timeout))
				{
					Timeout = FMath::Clamp(Timeout, 0.0, MaxWaitSeconds);
				}
				const double Deadline = FPlatformTime::Seconds() + Timeout;
				const TSharedRef<bool> bDone = MakeShared<bool>(false);
				const int64 OutputOffset = ReadOutputOffset(Params);
				auto Check = [Job, Deadline, OnComplete, bDone, RequestId, OutputOffset](float) -> bool
				{
					if (*bDone)
					{
						return false;
					}
					bool bRunning;
					{
						FScopeLock ScopeLock(&Lock);
						bRunning = Job->Status == EStatus::Running;
					}
					if (!bRunning || FPlatformTime::Seconds() >= Deadline)
					{
						*bDone = true;
						{
							FScopeLock ScopeLock(&Lock);
							AllWaits.Remove(RequestId); // finished or timed out: the ticker ends with this return
						}
						OnComplete(MakeJsonTextResult(Describe(*Job, true, OutputOffset)));
						return false;
					}
					return true;
				};
				if (!Check(0.0f))
				{
					return;
				}
				FScopeLock ScopeLock(&Lock);
				AllWaits.Add(RequestId, { bDone, OnComplete, FTSTicker::GetCoreTicker().AddTicker(TEXT("UE59McpWaitJob"), 0.1f, Check) });
			}

			virtual void CancelAsync(const FModelContextProtocolToolRequestId& RequestId) override
			{
				FPendingWait Wait;
				{
					FScopeLock ScopeLock(&Lock);
					if (!AllWaits.RemoveAndCopyValue(RequestId, Wait))
					{
						return;
					}
				}
				FTSTicker::RemoveTicker(Wait.Ticker);
				if (!*Wait.bDone)
				{
					*Wait.bDone = true;
					Wait.OnComplete(MakeErrorResult(TEXT("wait_job cancelled; the job keeps running.")));
				}
			}

		};

		struct FCancelJobTool : FJobTool
		{
			FCancelJobTool()
				: FJobTool(TEXT("cancel_job"), TEXT("Cancel a running job. The tool is asked to stop; get_job then reports cancelled."),
					MakeSchema({ MakeTuple(FString(TEXT("job_id")), FString(TEXT("string")), FString(TEXT("The id start_job returned."))) }, { TEXT("job_id") }), false) {}

			virtual FModelContextProtocolToolResult Run(const TSharedPtr<FJsonObject>& Params) override
			{
				FString Id;
				const TSharedPtr<FJob> Job = (Params.IsValid() && Params->TryGetStringField(TEXT("job_id"), Id)) ? Find(Id) : nullptr;
				if (!Job.IsValid())
				{
					return MakeErrorResult(FString::Printf(TEXT("No job '%s'."), *Id));
				}
				TSharedPtr<IModelContextProtocolTool> Tool;
				FModelContextProtocolToolRequestId RequestId;
				{
					FScopeLock ScopeLock(&Lock);
					if (Job->Status == EStatus::Running)
					{
						Job->Status = EStatus::Cancelled;
						Job->EndSeconds = FPlatformTime::Seconds();
						Tool = MoveTemp(Job->Tool);
						RequestId = Job->RequestId;
					}
				}
				if (Tool.IsValid())
				{
					Tool->CancelAsync(RequestId);
					UE_LOGF(LogModelContextProtocol, Log, "Job %ls cancelled.", *Job->Id);
				}
				return MakeJsonTextResult(Describe(*Job, true));
			}
		};

		struct FListJobsTool : FJobTool
		{
			FListJobsTool()
				: FJobTool(TEXT("list_jobs"), TEXT("List the jobs of this editor: running ones and those finished in the last 30 minutes."), MakeSchema({}, {}), true) {}

			virtual FModelContextProtocolToolResult Run(const TSharedPtr<FJsonObject>& Params) override
			{
				TArray<TSharedRef<FJob>> Snapshot;
				{
					FScopeLock ScopeLock(&Lock);
					PurgeLocked();
					AllJobs.GenerateValueArray(Snapshot);
				}
				TArray<TSharedPtr<FJsonValue>> Values;
				for (const TSharedRef<FJob>& Job : Snapshot)
				{
					Values.Add(MakeShared<FJsonValueObject>(Describe(*Job, false, /*OutputOffset*/ -1)));
				}
				const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
				Object->SetArrayField(TEXT("jobs"), Values);
				return MakeJsonTextResult(Object);
			}
		};
	}

	void CancelAllJobs()
	{
		TArray<TSharedRef<Jobs::FJob>> Running;
		TArray<Jobs::FPendingWait> Waits;
		{
			FScopeLock ScopeLock(&Jobs::Lock);
			for (const TPair<FString, TSharedRef<Jobs::FJob>>& Pair : Jobs::AllJobs)
			{
				if (Pair.Value->Status == Jobs::EStatus::Running)
				{
					Pair.Value->Status = Jobs::EStatus::Cancelled;
					Pair.Value->EndSeconds = FPlatformTime::Seconds();
					Running.Add(Pair.Value);
				}
			}
			Jobs::AllJobs.Reset();
			Jobs::AllWaits.GenerateValueArray(Waits);
			Jobs::AllWaits.Reset();
		}
		for (Jobs::FPendingWait& Wait : Waits)
		{
			FTSTicker::RemoveTicker(Wait.Ticker);
			if (!*Wait.bDone)
			{
				*Wait.bDone = true;
				Wait.OnComplete(MakeErrorResult(TEXT("The MCP server stopped.")));
			}
		}
		for (const TSharedRef<Jobs::FJob>& Job : Running)
		{
			if (Job->Tool.IsValid())
			{
				Job->Tool->CancelAsync(Job->RequestId);
				Job->Tool.Reset();
			}
		}
	}

	FString GetCurrentJobId()
	{
		return Jobs::CurrentJobIdOnThisThread;
	}

	bool AppendJobOutput(const FString& JobId, const FString& Text)
	{
		FScopeLock ScopeLock(&Jobs::Lock);
		const TSharedRef<Jobs::FJob>* Job = Jobs::AllJobs.Find(JobId);
		// A cancelled job still records what its tool prints while it winds down (get_job shows whether it stopped).
		if (!Job || ((*Job)->Status != Jobs::EStatus::Running && (*Job)->Status != Jobs::EStatus::Cancelled))
		{
			return false;
		}
		FString& Output = (*Job)->Output;
		Output += Text;
		if (Output.Len() > Jobs::MaxOutputChars)
		{
			const int32 Cut = Output.Len() - Jobs::MaxOutputChars;
			Output.RightChopInline(Cut);
			(*Job)->OutputDropped += Cut;
		}
		return true;
	}

	bool SetJobProgress(const FString& JobId, double Progress, double Total, const FString& Message)
	{
		FScopeLock ScopeLock(&Jobs::Lock);
		const TSharedRef<Jobs::FJob>* Job = Jobs::AllJobs.Find(JobId);
		if (!Job || (*Job)->Status != Jobs::EStatus::Running)
		{
			return false;
		}
		(*Job)->Progress = Progress;
		(*Job)->Total = Total;
		(*Job)->Message = Message.Left(1024);
		return true;
	}

	void RegisterJobTools(const TFunction<void(const TSharedRef<IModelContextProtocolTool>&)>& Register, FResolveJobToolDelegate Resolve)
	{
		Register(MakeShared<Jobs::FStartJobTool>(MoveTemp(Resolve)));
		Register(MakeShared<Jobs::FGetJobTool>());
		Register(MakeShared<Jobs::FWaitJobTool>());
		Register(MakeShared<Jobs::FCancelJobTool>());
		Register(MakeShared<Jobs::FListJobsTool>());
	}
}
