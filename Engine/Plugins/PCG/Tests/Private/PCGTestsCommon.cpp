// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGTestsCommon.h"

#include "PCGCommon.h"
#include "PCGGraph.h"
#include "PCGModule.h"
#include "PCGParamData.h"
#include "PCGSubgraph.h"
#include "Graph/PCGGraphExecutor.h"
#include "Logging/StructuredLog.h"

namespace PCGTests
{
	FPCGBaseTest::FPCGBaseTest()
	{
		PCGModule = MakeUnique<FPCGModule>();
		PCGModule->StartupModule();
	}

	FPCGBaseTest::~FPCGBaseTest()
	{
		PCGModule->ShutdownModule();
	}

	UPCGBasePointData* FPCGBaseTestWithContext::CreatePointData()
	{
		return FPCGContext::NewPointData_AnyThread(GetContext());
	}

	FPCGTestsLogOutputDevice::FPCGTestsLogOutputDevice(bool bInSuppressErrors):
		bSuppressErrors(bInSuppressErrors),
		OldContext(GWarn)
	{
		GWarn = this;
		GLog->AddOutputDevice(this);
	}

	FPCGTestsLogOutputDevice::~FPCGTestsLogOutputDevice()
	{
		GLog->RemoveOutputDevice(this);
		GWarn = OldContext;
	}

	void FPCGTestsLogOutputDevice::Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const class FName& Category)
	{
		if (Verbosity <= ELogVerbosity::Warning)
		{
			RecordMessage(Verbosity, Category, FString(V));
			if (!bSuppressErrors)
			{
				OldContext->Serialize(V, Verbosity, Category);
			}
		}
		else
		{
			OldContext->Serialize(V, Verbosity, Category);
		}
	}

	void FPCGTestsLogOutputDevice::SerializeRecord(const UE::FLogRecord& Record)
	{
		// Making sure we catch any re-entry
		thread_local bool bReentryGuard = false;

		if (bReentryGuard)
		{
			return;
		}

		bReentryGuard = true;

		const ELogVerbosity::Type Verbosity = ResolveVerbosity(Record.GetVerbosity());
		if (Verbosity <= ELogVerbosity::Warning)
		{
			TStringBuilder<512> Text;
			Record.FormatMessageTo(Text);
			RecordMessage(Verbosity, Record.GetCategoryName(), FString(*Text));
			if (!bSuppressErrors)
			{
				OldContext->SerializeRecord(Record);
			}
		}
		else
		{
			OldContext->SerializeRecord(Record);
		}

		bReentryGuard = false;
	}

	void FPCGTestsLogOutputDevice::RecordMessage(ELogVerbosity::Type Verbosity, FName Category, FString&& Text)
	{
		FScopeLock Lock(&MessagesLock);
		NbMessageReceived.FindOrAdd(Verbosity)++;
		Messages.Add({ Verbosity, Category, MoveTemp(Text) });
	}

	TArray<FString> FPCGTestsLogOutputDevice::GetMessages(ELogVerbosity::Type Verbosity, FName Category) const
	{
		FScopeLock Lock(&MessagesLock);

		TArray<FString> Result;
		for (const FMessage& Message : Messages)
		{
			if (Message.Verbosity == Verbosity && (Category.IsNone() || Message.Category == Category))
			{
				Result.Add(Message.Text);
			}
		}

		return Result;
	}

	FPCGElementPtr UPCGInputForwardingSettings::CreateElement() const
	{
		return MakeShared<FPCGInputForwardingElement>(InputData);
	}

	TArray<FPCGPinProperties> UPCGInputForwardingSettings::InputPinProperties() const
	{
		return {};
	}

	TArray<FPCGPinProperties> UPCGInputForwardingSettings::OutputPinProperties() const
	{
		TArray<FPCGPinProperties> Properties;
		Properties.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Any);
		return Properties;
	}

	FPCGElementPtr UPCGTestExecutionSettings::CreateElement() const
	{
		return MakeShared<FPCGTestExecutionElement>();
	}

	static const FString InputDataNumString = TEXT("InputDataNum");

	int32 UPCGTestExecutionSettings::ExtractInputDataNumFromTags(const FPCGTaggedData& InData)
	{
		for (const FString& InTag : InData.Tags)
		{
			if (InTag.Contains(InputDataNumString))
			{
				return FCString::Atoi(*InTag.RightChop(13));	
			}
		}

		return -1;
	}

	TArray<FPCGPinProperties> UPCGTestExecutionSettings::OutputPinProperties() const
	{
		TArray<FPCGPinProperties> Properties;
		Properties.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Param);
		return Properties;
	}

	bool FPCGTestExecutionElement::ExecuteInternal(FPCGContext* Context) const
	{
		check(Context);
		const UPCGTestExecutionSettings* Settings = Context->GetInputSettings<UPCGTestExecutionSettings>();
		check(Settings);

		FPCGTaggedData& OutData = Context->OutputData.TaggedData.Emplace_GetRef();
		OutData.Data = NewObject<UPCGParamData>();
		OutData.Pin = PCGPinConstants::DefaultOutputLabel;
		OutData.Tags.Add(Settings->TagToAppend);
		OutData.Tags.Add(FString::Printf(TEXT("%ls:%d"), *InputDataNumString, Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel).Num()));

		return true;
	}

	FPCGGraphExecutionTest::FPCGGraphExecutionTest()
		: Executor(MakeShared<FPCGGraphExecutor>())
		, ExecutionSource(NewObject<UPCGTestExecutionSource>())
	{
	}

	FPCGGraphExecutionTest::~FPCGGraphExecutionTest() = default;

	/**
	 * The execution is in 2 parts (same as a PCG Component)
	 * We first schedule the graph, keep the task ID.
	 * And then schedule a generic task that will have a data dependency on the generation task
	 * This allow to capture the Output Data of the graph.
	 */
	void FPCGGraphExecutionTest::Execute(UPCGGraph* InGraph)
	{
		check(Executor && ExecutionSource);

		static_cast<FPCGTestExecutionState&>(ExecutionSource->GetExecutionState()).Reset();

		ExecutionSource->SetGraphInterface(InGraph);
		FPCGTaskId GenerationTaskId = Executor->Schedule(ExecutionSource.Get());

		REQUIRE_NOT_EQUAL(GenerationTaskId, InvalidPCGTaskId);

		FPCGScheduleGenericParams Params([this](FPCGContext* InContext) -> bool
		{
			static_cast<FPCGTestExecutionState&>(ExecutionSource->GetExecutionState()).OnPostProcess(InContext->InputData);
			return true;
		}, ExecutionSource.Get());

		Params.DataDependencies = {GenerationTaskId};

		FPCGTaskId WaitTaskId = Executor->ScheduleGeneric(Params);
		REQUIRE_NOT_EQUAL(WaitTaskId, InvalidPCGTaskId);

		do
		{
			Executor->Execute();
		} while (Executor->IsAnyGraphCurrentlyExecuting());

		REQUIRE(static_cast<const FPCGTestExecutionState&>(ExecutionSource->GetExecutionState()).bDoneExecuting);
	}

	const FPCGDataCollection& FPCGGraphExecutionTest::GetOutputData() const
	{
		check(ExecutionSource);
		return static_cast<const FPCGTestExecutionState&>(ExecutionSource->GetExecutionState()).OutputData;
	}
}
