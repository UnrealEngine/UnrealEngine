// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundNodeTestHarness.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "HAL/PlatformTLS.h"
#include "MetasoundBuilderInterface.h"
#include "MetasoundDataReference.h"
#include "MetasoundEnvironment.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundLog.h"
#include "MetasoundVertex.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDevice.h"

namespace MetasoundNodeTestsPrivate
{
	using namespace Metasound;
	using namespace Metasound::Frontend;

	// This file's own helpers. Named rather than anonymous so that a unity build cannot merge them with a same-named helper
	// from another file in the blob, and so they stay invisible to the test .cpp files that reopen this namespace.
	namespace HarnessInternal
	{
		// Fills any input the caller did not bind. Writable inputs with a registry test mutator are driven per InMode, audio
		// buffers included. Types without a mutator keep the default from CreateDefaultsIfNotBound.
		void FillInputData(FInputVertexInterfaceData& InOutInputData, const FInputVertexInterface& InInputInterface,
			const FOperatorSettings& InSettings, EInputFuzzMode InMode)
		{
			IDataTypeRegistry& Registry = IDataTypeRegistry::Get();

			TSet<FVertexName> PreBound;
			for (const FInputDataVertex& Vertex : InInputInterface)
			{
				if (InOutInputData.IsVertexBound(Vertex.VertexName))
				{
					PreBound.Add(Vertex.VertexName);
				}
			}

			// Registered defaults for everything else.
			CreateDefaultsIfNotBound(InSettings, InOutInputData);

			for (const FInputDataVertex& Vertex : InInputInterface)
			{
				if (PreBound.Contains(Vertex.VertexName))
				{
					continue;
				}

				const FAnyDataReference* Ref = InOutInputData.FindDataReference(Vertex.VertexName);
				if (!Ref || Ref->GetAccessType() != EDataReferenceAccessType::Write)
				{
					continue;
				}

				const FName DataTypeName = Vertex.DataTypeName;
				TSharedPtr<const IDataTypeTestInterface> TestInterface = Registry.GetTestInterfaceForDataType(DataTypeName);
				// Random fuzzes writable inputs. Default leaves the value from CreateDefaultsIfNotBound in place.
				if (InMode == EInputFuzzMode::Random && TestInterface && TestInterface->SupportsRandom())
				{
					TestInterface->SetRandom(InSettings, *Ref);
				}
				else if (InMode == EInputFuzzMode::Random)
				{
					// No fuzz support: the input keeps its registered default. Log once per type so it is visible the pin is
					// not being exercised, rather than silently unfuzzed.
					static TSet<FName> LoggedUnfuzzedTypes;
					bool bAlreadyLogged = false;
					LoggedUnfuzzedTypes.Add(DataTypeName, &bAlreadyLogged);
					if (!bAlreadyLogged)
					{
						UE_LOGF(LogMetaSound, Log, "Node test fuzz: type '%ls' has no random support, left at its default.", *DataTypeName.ToString());
					}
				}
			}
		}

		// Renders every input as "Name (Type) = Value" so a failure on fuzzed inputs can be reproduced. A pin the registry cannot
		// print still appears with a placeholder, so no input drops out of the record.
		FString DescribeInputValues(const FInputVertexInterfaceData& InInputData, const FInputVertexInterface& InInputInterface)
		{
			IDataTypeRegistry& Registry = IDataTypeRegistry::Get();

			TArray<FString> Entries;
			for (const FInputDataVertex& Vertex : InInputInterface)
			{
				const FAnyDataReference* Ref = InInputData.FindDataReference(Vertex.VertexName);
				const TSharedPtr<const IDataTypeTestInterface> TestInterface = Registry.GetTestInterfaceForDataType(Vertex.DataTypeName);

				FString Value;
				if (!Ref)
				{
					Value = TEXT("<unbound>");
				}
				else if (!TestInterface)
				{
					Value = TEXT("<no registered test interface>");
				}
				else
				{
					Value = TestInterface->ToString(*Ref);
				}

				Entries.Add(FString::Printf(TEXT("%s (%s) = %s"), *Vertex.VertexName.ToString(), *Vertex.DataTypeName.ToString(), *Value));
			}

			return FString::Join(Entries, TEXT(", "));
		}
	}

	FPreparedOperator PrepareOperator(FAutomationTestBase& InTest, const INode& InNode, const FOperatorSettings& InSettings,
		EInputFuzzMode InFuzzRemaining, FInputInitializer InBindExplicitInputs)
	{
		const FMetasoundEnvironment Environment;

		FPreparedOperator Prepared;

		// Caller's explicit inputs first, then fill the rest.
		const FInputVertexInterface& InputInterface = InNode.GetVertexInterface().GetInputInterface();
		FInputVertexInterfaceData InputData(InputInterface);
		if (InBindExplicitInputs && !InBindExplicitInputs(InputData, InSettings))
		{
			// The initializer logged which input it could not bind. Stop rather than let FillInputData fuzz that pin and report a
			// pass on inputs the test never asked for.
			InTest.AddError(FString::Printf(TEXT("Failed to bind the explicit inputs for node %s"), *InNode.GetMetadata().ClassName.ToString()));
			
			return Prepared;
		}
		HarnessInternal::FillInputData(InputData, InputInterface, InSettings, InFuzzRemaining);

		FBuildResults BuildResults;
		const FBuildOperatorParams BuildParams{ InNode, InSettings, InputData, Environment };
		Prepared.Operator = InNode.GetDefaultOperatorFactory()->CreateOperator(BuildParams, BuildResults);
		if (!Prepared.Operator.IsValid())
		{
			// A failed build is a test failure, not a harness bug, so log and continue. The inputs come along since a constructor
			// pin can fail a build, and under fuzzing that value is gone once the call returns.
			InTest.AddError(FString::Printf(TEXT("Failed to create an operator for node %s. Inputs were: %s"),
				*InNode.GetMetadata().ClassName.ToString(), *HarnessInternal::DescribeInputValues(InputData, InputInterface)));
			return Prepared;
		}

		Prepared.VertexData = FVertexInterfaceData{ InNode.GetVertexInterface() };
		Prepared.Operator->BindInputs(Prepared.VertexData.GetInputs());
		Prepared.Operator->BindOutputs(Prepared.VertexData.GetOutputs());
		Prepared.Execute = Prepared.Operator->GetExecuteFunction();
		Prepared.PostExecute = Prepared.Operator->GetPostExecuteFunction();

		if (Prepared.Execute == nullptr && Prepared.PostExecute == nullptr)
		{
			InTest.AddError(FString::Printf(TEXT("Node %s has neither an execute nor a post execute function, so its DSP cannot be exercised"), *InNode.GetMetadata().ClassName.ToString()));
		}

		return Prepared;
	}

	void RunNode(FPreparedOperator& InOp, int32 InNumBlocks)
	{
		for (int32 Block = 0; Block < InNumBlocks; ++Block)
		{
			if (InOp.Execute)
			{
				InOp.Execute(InOp.Operator.Get());
			}
			if (InOp.PostExecute)
			{
				InOp.PostExecute(InOp.Operator.Get());
			}
		}
	}

	namespace HarnessInternal
	{
		// Binds the shared input references onto an operator's input data, under their remapped names. Returns false if a
		// reference did not land: SetVertex no-ops with only a log warning when the data type is not castable, which would
		// leave the two operators running on different inputs and make the comparison meaningless.
		bool BindSharedInputs(const FInputVertexInterfaceData& InShared, const FInputVertexInterface& InInputInterface,
			FInputVertexInterfaceData& OutInputData, const FNodeVertexRemap& InRemap)
		{
			bool bAllBound = true;
			for (const FInputDataVertex& Vertex : InInputInterface)
			{
				if (const FAnyDataReference* Ref = InShared.FindDataReference(Vertex.VertexName))
				{
					const FVertexName TargetName = InRemap.MapInput(Vertex.VertexName);
					OutInputData.SetVertex(TargetName, *Ref);
					if (!OutInputData.IsVertexBound(TargetName))
					{
						UE_LOGF(LogMetaSound, Error, "Could not share input vertex '%ls' of type '%ls' with the node under test as '%ls'.",
							*Vertex.VertexName.ToString(), *Vertex.DataTypeName.ToString(), *TargetName.ToString());
						bAllBound = false;
					}
				}
			}

			return bAllBound;
		}

		// Collects the LogMetaSound lines written on the constructing thread into whichever transcript is armed. Other threads
		// are ignored, so audio or task threads logging at the same time cannot land in a transcript.
		class FLogMetaSoundCapture final : public FOutputDevice
		{
		public:
			FLogMetaSoundCapture()
				: ThreadId(FPlatformTLS::GetCurrentThreadId())
			{
				if (GLog)
				{
					GLog->AddOutputDevice(this);
				}
			}

			virtual ~FLogMetaSoundCapture() override
			{
				if (GLog)
				{
					GLog->RemoveOutputDevice(this);
				}
			}

			// Null stops collecting.
			void Arm(TArray<FString>* InTranscript)
			{
				Transcript = InTranscript;
			}

			virtual void Serialize(const TCHAR* InData, ELogVerbosity::Type InVerbosity, const FName& InCategory) override
			{
				// Thread first, so no other thread reads Transcript.
				if (FPlatformTLS::GetCurrentThreadId() == ThreadId && Transcript && InCategory == LogMetaSound.GetCategoryName())
				{
					Transcript->Add(InData);
				}
			}

			// Unbuffered, so each line arrives on the thread that logged it while the transcript is still armed.
			virtual bool CanBeUsedOnAnyThread() const override { return true; }
			virtual bool CanBeUsedOnMultipleThreads() const override { return true; }

		private:
			const uint32 ThreadId;
			TArray<FString>* Transcript = nullptr;
		};

		// What each operator logged during a lockstep run.
		struct FLockstepLogs
		{
			FLogMetaSoundCapture Capture;
			TArray<FString> Old;
			TArray<FString> New;
		};

		// Executes each block on both operators before either PostExecute, so both read identical inputs every block. A graph's
		// input node advances a shared trigger in PostExecute, so running one operator to completion first would leave the other
		// reading a trigger already stripped of its fuzzed frames. With InLogs, each operator's LogMetaSound lines go to its own
		// transcript.
		void RunNodesInLockstep(FPreparedOperator& InOldOp, FPreparedOperator& InNewOp, int32 InNumBlocks, FLockstepLogs* InLogs = nullptr)
		{
			auto Run = [InLogs](FPreparedOperator& InOp, auto InFunction, TArray<FString>* InTranscript)
			{
				if (InFunction)
				{
					if (InLogs)
					{
						InLogs->Capture.Arm(InTranscript);
					}
					InFunction(InOp.Operator.Get());
					if (InLogs)
					{
						InLogs->Capture.Arm(nullptr);	// Null stops the collection.
					}
				}
			};

			TArray<FString>* OldTranscript = InLogs ? &InLogs->Old : nullptr;
			TArray<FString>* NewTranscript = InLogs ? &InLogs->New : nullptr;

			for (int32 Block = 0; Block < InNumBlocks; ++Block)
			{
				Run(InOldOp, InOldOp.Execute, OldTranscript);
				Run(InNewOp, InNewOp.Execute, NewTranscript);

				Run(InOldOp, InOldOp.PostExecute, OldTranscript);
				Run(InNewOp, InNewOp.PostExecute, NewTranscript);
			}
		}

		// Compares two lockstep transcripts line by line. Both empty is a failure, since there was then nothing to compare.
		bool CompareLoggedLines(FAutomationTestBase& InTest, const FLockstepLogs& InLogs, const FString& InInputValues)
		{
			if (InLogs.Old.IsEmpty() && InLogs.New.IsEmpty())
			{
				InTest.AddError(TEXT("No comparable outputs were found between the two nodes, and neither logged anything to compare instead"));

				return false;
			}

			// Case sensitive, since FString's operator== is not.
			bool bMatch = InLogs.Old.Num() == InLogs.New.Num();
			for (int32 Index = 0; bMatch && Index < InLogs.Old.Num(); ++Index)
			{
				bMatch = InLogs.Old[Index].Equals(InLogs.New[Index], ESearchCase::CaseSensitive);
			}
			if (!bMatch)
			{
				InTest.AddError(FString::Printf(TEXT("Logged lines differ after execution:\n  old: %s\n  new: %s\nInputs were: %s"),
					*FString::Join(InLogs.Old, TEXT("\n       ")), *FString::Join(InLogs.New, TEXT("\n       ")), *InInputValues));

				return false;
			}

			return true;
		}

		// A vertex reduced to the parts that must match between an old and new node.
		struct FVertexSummary
		{
			FVertexName Name;
			FVertexName RemappedName;
			FName DataTypeName;
		};

		// Renders a vertex for an error message, naming the remap target when it differs.
		FString DescribeVertex(const FVertexSummary& InSummary)
		{
			return InSummary.Name == InSummary.RemappedName
				? InSummary.Name.ToString()
				: FString::Printf(TEXT("%s (remapped to %s)"), *InSummary.Name.ToString(), *InSummary.RemappedName.ToString());
		}

		// Compares one side of an interface (inputs or outputs), logging each specific difference.
		bool CompareVertexSummaries(FAutomationTestBase& InTest, const TArray<FVertexSummary>& InOld,
			const TArray<FVertexSummary>& InNew, const TCHAR* InDirection)
		{
			bool bMatch = true;

			TMap<FVertexName, FName> NewByName;
			for (const FVertexSummary& Summary : InNew)
			{
				NewByName.Add(Summary.Name, Summary.DataTypeName);
			}

			for (const FVertexSummary& OldSummary : InOld)
			{
				const FName* NewType = NewByName.Find(OldSummary.RemappedName);
				if (!NewType)
				{
					InTest.AddError(FString::Printf(TEXT("New node is missing %s vertex %s"), InDirection, *DescribeVertex(OldSummary)));
					bMatch = false;
				}
				else if (*NewType != OldSummary.DataTypeName)
				{
					InTest.AddError(FString::Printf(TEXT("%s vertex %s data type differs: %s versus %s"),
						InDirection, *DescribeVertex(OldSummary), *OldSummary.DataTypeName.ToString(), *NewType->ToString()));
					bMatch = false;
				}
			}

			if (InOld.Num() != InNew.Num())
			{
				InTest.AddError(FString::Printf(TEXT("%s vertex count differs: %d versus %d"), InDirection, InOld.Num(), InNew.Num()));
				bMatch = false;
			}

			return bMatch;
		}

		// Checks that the two nodes expose the same input and output vertices (name plus data type, and count), through InRemap.
		bool CompareInterfaces(FAutomationTestBase& InTest, const INode& InOldNode, const INode& InNewNode, const FNodeVertexRemap& InRemap)
		{
			const FVertexInterface& OldInterface = InOldNode.GetVertexInterface();
			const FVertexInterface& NewInterface = InNewNode.GetVertexInterface();

			TArray<FVertexSummary> OldInputs;
			for (const FInputDataVertex& Vertex : OldInterface.GetInputInterface())
			{
				OldInputs.Add({ Vertex.VertexName, InRemap.MapInput(Vertex.VertexName), Vertex.DataTypeName });
			}
			TArray<FVertexSummary> NewInputs;
			for (const FInputDataVertex& Vertex : NewInterface.GetInputInterface())
			{
				NewInputs.Add({ Vertex.VertexName, Vertex.VertexName, Vertex.DataTypeName });
			}

			TArray<FVertexSummary> OldOutputs;
			for (const FOutputDataVertex& Vertex : OldInterface.GetOutputInterface())
			{
				OldOutputs.Add({ Vertex.VertexName, InRemap.MapOutput(Vertex.VertexName), Vertex.DataTypeName });
			}
			TArray<FVertexSummary> NewOutputs;
			for (const FOutputDataVertex& Vertex : NewInterface.GetOutputInterface())
			{
				NewOutputs.Add({ Vertex.VertexName, Vertex.VertexName, Vertex.DataTypeName });
			}

			bool bMatch = CompareVertexSummaries(InTest, OldInputs, NewInputs, TEXT("input"));
			bMatch &= CompareVertexSummaries(InTest, OldOutputs, NewOutputs, TEXT("output"));

			return bMatch;
		}

		// Compares every comparable output of the two operators, tagging each failure with the phase (init or execute) and
		// InInputValues, a snapshot of the inputs taken before either operator ran.
		bool CompareOutputValues(FAutomationTestBase& InTest, const FPreparedOperator& InOldOp, const FPreparedOperator& InNewOp,
			const FOutputVertexInterface& InOutputInterface, float InTolerance, const TCHAR* InPhase, const FString& InInputValues,
			const FNodeVertexRemap& InRemap)
		{
			IDataTypeRegistry& Registry = IDataTypeRegistry::Get();

			bool bAllMatch = true;
			for (const FOutputDataVertex& Vertex : InOutputInterface)
			{
				TSharedPtr<const IDataTypeTestInterface> TestInterface = Registry.GetTestInterfaceForDataType(Vertex.DataTypeName);
				if (!TestInterface || !TestInterface->SupportsEquality())
				{
					continue;
				}

				const FAnyDataReference* OldRef = InOldOp.VertexData.GetOutputs().FindDataReference(Vertex.VertexName);
				const FAnyDataReference* NewRef = InNewOp.VertexData.GetOutputs().FindDataReference(InRemap.MapOutput(Vertex.VertexName));
				if (!OldRef || !NewRef)
				{
					InTest.AddError(FString::Printf(TEXT("Output vertex %s is missing on one of the nodes (%s)"), *Vertex.VertexName.ToString(), InPhase));
					bAllMatch = false;

					continue;
				}

				if (!TestInterface->AreEqual(*OldRef, *NewRef, InTolerance))
				{
					InTest.AddError(FString::Printf(TEXT("Output %s differs %s: %s versus %s. Inputs were: %s"),
						*Vertex.VertexName.ToString(), InPhase, *TestInterface->ToString(*OldRef), *TestInterface->ToString(*NewRef), *InInputValues));
					bAllMatch = false;
				}
			}

			return bAllMatch;
		}
	}

	bool NodesAreEquivalent(FAutomationTestBase& InTest, const INode& InOldNode, const INode& InNewNode,
		const FOperatorSettings& InSettings, float InTolerance, int32 InNumBlocks, EInputFuzzMode InFuzz,
		FInputInitializer InBindSharedInputs, const FNodeVertexRemap& InVertexRemap)
	{
		// Interfaces must match, but still compare values on shared vertices even if they differ.
		bool bResult = HarnessInternal::CompareInterfaces(InTest, InOldNode, InNewNode, InVertexRemap);

		// Build one shared input set both nodes replay so the comparison is fair. Caller's inputs first, then fuzz the rest.
		const FInputVertexInterface& InputInterface = InOldNode.GetVertexInterface().GetInputInterface();
		FInputVertexInterfaceData SharedInputs(InputInterface);
		if (InBindSharedInputs && !InBindSharedInputs(SharedInputs, InSettings))
		{
			// The initializer logged which input it could not bind.
			InTest.AddError(TEXT("Failed to bind the shared inputs, so the nodes would not be driven with the intended signal"));
			
			return false;
		}
		HarnessInternal::FillInputData(SharedInputs, InputInterface, InSettings, InFuzz);

		// Snapshot the inputs before anything runs, since an operator can advance its own input pins (triggers especially) and a
		// fuzzed value read after the fact is no longer the one that produced the outputs.
		const FString InputValues = HarnessInternal::DescribeInputValues(SharedInputs, InputInterface);

		// A fresh binder per node since the initializer is move-only. Only the new node binds through the remap.
		const FNodeVertexRemap NoRemap;
		FPreparedOperator OldOp = PrepareOperator(InTest, InOldNode, InSettings, EInputFuzzMode::Default,
			[&SharedInputs, &InputInterface, &NoRemap](FInputVertexInterfaceData& OutInputData, const FOperatorSettings&) { return HarnessInternal::BindSharedInputs(SharedInputs, InputInterface, OutInputData, NoRemap); });
		FPreparedOperator NewOp = PrepareOperator(InTest, InNewNode, InSettings, EInputFuzzMode::Default,
			[&SharedInputs, &InputInterface, &InVertexRemap](FInputVertexInterfaceData& OutInputData, const FOperatorSettings&) { return HarnessInternal::BindSharedInputs(SharedInputs, InputInterface, OutInputData, InVertexRemap); });

		if (!OldOp.IsValid() || !NewOp.IsValid())
		{
			// PrepareOperator already logged it.
			return false;
		}

		// Fail loudly if nothing is comparable rather than passing silently.
		IDataTypeRegistry& Registry = IDataTypeRegistry::Get();
		const FOutputVertexInterface& OutputInterface = InOldNode.GetVertexInterface().GetOutputInterface();
		int32 NumComparable = 0;
		int32 NumSkipped = 0;

		for (const FOutputDataVertex& Vertex : OutputInterface)
		{
			TSharedPtr<const IDataTypeTestInterface> TestInterface = Registry.GetTestInterfaceForDataType(Vertex.DataTypeName);
			if (TestInterface && TestInterface->SupportsEquality())
			{
				++NumComparable;
			}
			else
			{
				// Verbose so a full test run tallies which data types still lack equality support in the registry.
				++NumSkipped;
				UE_LOGF(LogMetaSound, Verbose, "Node test comparison: output '%ls' of type '%ls' is not comparable (%ls), skipping it.",
					*Vertex.VertexName.ToString(), *Vertex.DataTypeName.ToString(),
					TestInterface ? TEXT("test interface does not support equality") : TEXT("no registered test interface"));
			}
		}

		if (NumSkipped > 0)
		{
			UE_LOGF(LogMetaSound, Verbose, "Node test comparison: %d of %d outputs are not comparable.", NumSkipped, NumComparable + NumSkipped);
		}
		
		// A node with nothing to compare on its outputs (Print Log has none) is compared on what it logs while executing.
		if (NumComparable == 0)
		{
			HarnessInternal::FLockstepLogs Logs;
			HarnessInternal::RunNodesInLockstep(OldOp, NewOp, InNumBlocks, &Logs);

			return HarnessInternal::CompareLoggedLines(InTest, Logs, InputValues) && bResult;
		}

		// Metasound nodes are largely deterministic, so outputs match at init and after execution.
		bResult &= HarnessInternal::CompareOutputValues(InTest, OldOp, NewOp, OutputInterface, InTolerance, TEXT("after initialization"), InputValues, InVertexRemap);

		HarnessInternal::RunNodesInLockstep(OldOp, NewOp, InNumBlocks);

		bResult &= HarnessInternal::CompareOutputValues(InTest, OldOp, NewOp, OutputInterface, InTolerance, TEXT("after execution"), InputValues, InVertexRemap);

		return bResult;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
