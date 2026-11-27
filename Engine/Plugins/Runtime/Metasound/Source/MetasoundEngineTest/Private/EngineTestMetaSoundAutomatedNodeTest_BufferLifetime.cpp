// Copyright Epic Games, Inc. All Rights Reserved.

#include "AbsentInputTestHarness.h"
#include "BufferTableLeverScope.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "DSP/AudioBufferLifetime.h"
#include "EngineTestMetaSoundAutomatedNodeTest.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IPluginManager.h"
#include "Math/UnrealMathUtility.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundChannelAgnosticType.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundGenerator.h"
#include "MetasoundOperatorInterface.h"
#include "MetasoundPolymorphic.h"
#include "MetasoundVertexData.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "NodeTestGraphBuilder.h"
#include "Templates/UniquePtr.h"

#if WITH_DEV_AUTOMATION_TESTS

#if WITH_EDITORONLY_DATA

namespace Metasound::EngineTest::BufferLifetime
{
	constexpr int32 NumBlocks = 6;

	// What au.AudioBuffer.PoisonRecycledRows fills a recycled row with.
	constexpr uint32 PoisonBits = 0x7FC0DEAD;

	// How an upstream node treats one input across a run.
	enum class EInputPattern : uint8
	{
		Written,
		AbsentAfterFirst,
		NeverWritten,
		GoesAbsentMidRun,
		Num
	};

	const TCHAR* LexToString(const EInputPattern InPattern)
	{
		switch (InPattern)
		{
			case EInputPattern::Written: return TEXT("written");
			case EInputPattern::AbsentAfterFirst: return TEXT("absent");
			case EInputPattern::NeverWritten: return TEXT("never written");
			case EInputPattern::GoesAbsentMidRun: return TEXT("goes absent mid-run");
			default: return TEXT("?");
		}
	}

	bool IsWrittenInBlock(const EInputPattern InPattern, const int32 InBlock)
	{
		switch (InPattern)
		{
			case EInputPattern::Written: return true;
			case EInputPattern::AbsentAfterFirst: return InBlock == 0;
			case EInputPattern::GoesAbsentMidRun: return InBlock < NumBlocks / 2;
			default: return false;
		}
	}

	// Temporary: project plugin nodes (FortMetasound, for one) are skipped until they handle absent inputs.
	bool IsEnginePluginNode(const Frontend::FNodeRegistryKey& InRegistryKey)
	{
#if WITH_EDITORONLY_DATA
		const FName PluginName = Frontend::INodeClassRegistry::GetChecked().GetOwningPluginName(InRegistryKey);
		if (!PluginName.IsNone())
		{
			const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PluginName.ToString());
			return !Plugin.IsValid() || Plugin->GetLoadedFrom() == EPluginLoadedFrom::Engine;
		}
#endif // WITH_EDITORONLY_DATA
		return true;
	}

	// Nodes whose failures are known and triaged. They report as warnings so the sweep keeps guarding the rest.
	const TSet<FString>& KnownFailures()
	{
		static const TSet<FString> Names;
		return Names;
	}

	bool IsCatType(const FName& InDataTypeName)
	{
		static const FName CatRootTypeName = "Cat";
		return IsChildOfByName(InDataTypeName, CatRootTypeName);
	}

	bool IsAudioType(const FName& InDataTypeName)
	{
		return InDataTypeName == GetMetasoundDataTypeName<FAudioBuffer>();
	}

	// Empty is absent, which is fine. Anything present has to be finite and must not carry a recycled row's poison.
	FString FindBadSample(TArrayView<const float> InView)
	{
		for (int32 Index = 0; Index < InView.Num(); ++Index)
		{
			const float Sample = InView[Index];
			if (BitCast<uint32>(Sample) == PoisonBits)
			{
				return FString::Printf(TEXT("poison at sample %d (read a recycled row)"), Index);
			}
			if (!FMath::IsFinite(Sample))
			{
				return FString::Printf(TEXT("non-finite sample %f at %d"), Sample, Index);
			}
		}
		return FString();
	}

	FString FindBadOutput(const FOutputVertexInterface& InOutputs, const FOutputVertexInterfaceData& InOutputData)
	{
		for (const FOutputDataVertex& Vertex : InOutputs)
		{
			const FAnyDataReference* Ref = InOutputData.FindDataReference(Vertex.VertexName);
			if (Ref == nullptr)
			{
				continue;
			}

			if (IsAudioType(Vertex.DataTypeName))
			{
				const FString Bad = FindBadSample(static_cast<const FAudioBuffer*>(Ref->GetRaw())->GetView());
				if (!Bad.IsEmpty())
				{
					return FString::Printf(TEXT("output %s: %s"), *Vertex.VertexName.ToString(), *Bad);
				}
			}
			else if (IsCatType(Vertex.DataTypeName))
			{
				const FChannelAgnosticType& Cat = *static_cast<const FChannelAgnosticType*>(Ref->GetRaw());
				for (int32 Channel = 0; Channel < Cat.NumChannels(); ++Channel)
				{
					const FString Bad = FindBadSample(Cat.GetChannel(Channel));
					if (!Bad.IsEmpty())
					{
						return FString::Printf(TEXT("output %s channel %d: %s"), *Vertex.VertexName.ToString(), Channel, *Bad);
					}
				}
			}
		}
		return FString();
	}

	struct FBufferInput
	{
		FVertexName VertexName;
		bool bIsCat = false;
		EInputPattern Pattern = EInputPattern::Written;
	};

	// Writes what an upstream node would: a full block of a quiet tone. The test plays every upstream node, so it
	// writes through the value itself rather than through a write reference the defaults may not have.
	void WriteInput(const FBufferInput& InInput, const FInputVertexInterfaceData& InInputData, const int32 InBlock)
	{
		const FAnyDataReference* Ref = InInputData.FindDataReference(InInput.VertexName);
		if (Ref == nullptr)
		{
			return;
		}

		auto Fill = [InBlock](TArrayView<float> InOutView)
		{
			for (int32 Index = 0; Index < InOutView.Num(); ++Index)
			{
				InOutView[Index] = 0.25f * FMath::Sin(0.05f * static_cast<float>(InBlock * InOutView.Num() + Index));
			}
		};

		if (InInput.bIsCat)
		{
			FChannelAgnosticType& Cat = *static_cast<FChannelAgnosticType*>(Ref->GetRaw());
			for (int32 Channel = 0; Channel < Cat.NumChannels(); ++Channel)
			{
				Fill(Cat.GetOrCreateChannel(Channel));
			}
		}
		else
		{
			Fill(static_cast<FAudioBuffer*>(Ref->GetRaw())->GetOrCreateView());
		}
	}

	struct FRunContext
	{
		FAutomationTestBase& Test;
		const Frontend::FNodeRegistryKey& RegistryKey;
		const INode& Node;
		const FOperatorSettings& Settings;
		Audio::FAudioBufferTable& Table;
		const FMetasoundEnvironment& Environment;
	};

	void Report(const FRunContext& InContext, const FString& InCase, const FString& InSymptom)
	{
		const FString Name = GetPrettyName(InContext.RegistryKey);
		const FString Message = FString::Printf(TEXT("Buffer lifetime: %s | %s | %s"), *Name, *InCase, *InSymptom);
		if (KnownFailures().Contains(Name))
		{
			InContext.Test.AddWarning(Message);
		}
		else
		{
			InContext.Test.AddError(Message);
		}
	}

	struct FBuiltOperator
	{
		explicit FBuiltOperator(const FVertexInterface& InInterface)
			: InputData(InInterface.GetInputInterface())
			, BoundData(InInterface)
		{
		}

		TUniquePtr<IOperator> Operator;
		FInputVertexInterfaceData InputData;
		FVertexInterfaceData BoundData;
		IOperator::FExecuteFunction Execute = nullptr;
		IOperator::FPostExecuteFunction PostExecute = nullptr;
	};

	// Fresh inputs every time: a never-written input has to start out that way, and nothing can unwrite one.
	TUniquePtr<FBuiltOperator> Build(const FRunContext& InContext, TFunctionRef<void(FInputVertexInterfaceData&)> InPrepareInputs)
	{
		const FVertexInterface& Interface = InContext.Node.GetVertexInterface();
		TUniquePtr<FBuiltOperator> Built = MakeUnique<FBuiltOperator>(Interface);
		CreateDefaultsAndVariables(InContext.Settings, Built->InputData);
		InPrepareInputs(Built->InputData);

		const FBuildOperatorParams BuildParams{InContext.Node, InContext.Settings, Built->InputData, InContext.Environment};
		FBuildResults BuildResults;
		Built->Operator = InContext.Node.GetDefaultOperatorFactory()->CreateOperator(BuildParams, BuildResults);
		if (!Built->Operator.IsValid())
		{
			return {};
		}

		Built->Operator->BindInputs(Built->BoundData.GetInputs());
		Built->Operator->BindOutputs(Built->BoundData.GetOutputs());
		Built->Execute = Built->Operator->GetExecuteFunction();
		Built->PostExecute = Built->Operator->GetPostExecuteFunction();
		return Built;
	}

	void ExecuteOnce(FBuiltOperator& InOutBuilt)
	{
		if (InOutBuilt.Execute != nullptr)
		{
			InOutBuilt.Execute(InOutBuilt.Operator.Get());
		}
		if (InOutBuilt.PostExecute != nullptr)
		{
			InOutBuilt.PostExecute(InOutBuilt.Operator.Get());
		}
	}

	// One node, its buffer inputs following InPatterns, checked after every block.
	void RunPatterns(const FRunContext& InContext, TArray<FBufferInput> InInputs, const FString& InCase)
	{
		TUniquePtr<FBuiltOperator> Built = Build(InContext, [](FInputVertexInterfaceData&) {});
		if (!Built.IsValid())
		{
			// Other arms report a node that will not build.
			return;
		}

		const FOutputVertexInterface& Outputs = InContext.Node.GetVertexInterface().GetOutputInterface();
		for (int32 Block = 0; Block < NumBlocks; ++Block)
		{
			// Recycle before the upstream writes, as the generator does.
			InContext.Table.RecycleAllRows();
			for (const FBufferInput& Input : InInputs)
			{
				if (IsWrittenInBlock(Input.Pattern, Block))
				{
					WriteInput(Input, Built->InputData, Block);
				}
			}

			ExecuteOnce(*Built);

			const FString Bad = FindBadOutput(Outputs, Built->BoundData.GetOutputs());
			if (!Bad.IsEmpty())
			{
				Report(InContext, FString::Printf(TEXT("%s, block %d"), *InCase, Block), Bad);
				return;
			}
		}
	}

	// Two of the same node, the second reading the first's audio, so a downstream read of a recycled upstream row hits
	// poison.
	void RunChained(const FRunContext& InContext, const TArray<FBufferInput>& InInputs, const FVertexName& InUpstreamOutput, const EInputPattern InUpstreamPattern)
	{
		TUniquePtr<FBuiltOperator> Upstream = Build(InContext, [](FInputVertexInterfaceData&) {});
		if (!Upstream.IsValid())
		{
			return;
		}

		const FAnyDataReference* UpstreamOut = Upstream->BoundData.GetOutputs().FindDataReference(InUpstreamOutput);
		if (UpstreamOut == nullptr)
		{
			return;
		}

		const FVertexName DownstreamInput = InInputs[0].VertexName;
		const FAnyDataReference UpstreamOutRef = *UpstreamOut;
		TUniquePtr<FBuiltOperator> Downstream = Build(InContext, [&DownstreamInput, &UpstreamOutRef](FInputVertexInterfaceData& InOutInputs)
		{
			InOutInputs.SetVertex(DownstreamInput, UpstreamOutRef);
		});
		if (!Downstream.IsValid())
		{
			return;
		}

		const FString Case = FString::Printf(TEXT("chained %s -> %s, upstream inputs %s"), *InUpstreamOutput.ToString(), *DownstreamInput.ToString(), LexToString(InUpstreamPattern));
		const FOutputVertexInterface& Outputs = InContext.Node.GetVertexInterface().GetOutputInterface();
		for (int32 Block = 0; Block < NumBlocks; ++Block)
		{
			InContext.Table.RecycleAllRows();
			for (const FBufferInput& Input : InInputs)
			{
				if (IsWrittenInBlock(InUpstreamPattern, Block))
				{
					WriteInput(Input, Upstream->InputData, Block);
				}
			}

			ExecuteOnce(*Upstream);
			ExecuteOnce(*Downstream);

			const FString Bad = FindBadOutput(Outputs, Downstream->BoundData.GetOutputs());
			if (!Bad.IsEmpty())
			{
				Report(InContext, FString::Printf(TEXT("%s, block %d"), *Case, Block), Bad);
				return;
			}
		}
	}

	// Report only. With every buffer input absent from Reset on, an output that is still written, but all zeros for the
	// last blocks, could have been left absent. The list goes to Saved/BufferTableAB/earlyout_candidates.tsv.
	void ReportEarlyOutCandidates(const FRunContext& InContext)
	{
		constexpr int32 NumDetectorBlocks = 8;
		constexpr int32 NumSilentBlocks = 4;

		TUniquePtr<FBuiltOperator> Built = Build(InContext, [](FInputVertexInterfaceData&) {});
		if (!Built.IsValid())
		{
			return;
		}

		// A never-written buffer reads the shared silence, which counts as absent; a probe finds where it lives.
		const FAudioBuffer UnwrittenProbe(InContext.Settings);
		const float* const SharedSilence = UnwrittenProbe.GetView().GetData();

		const FOutputVertexInterface& Outputs = InContext.Node.GetVertexInterface().GetOutputInterface();
		TMap<FVertexName, int32> SilentBlocks;
		for (int32 Block = 0; Block < NumDetectorBlocks; ++Block)
		{
			InContext.Table.RecycleAllRows();
			ExecuteOnce(*Built);

			for (const FOutputDataVertex& Vertex : Outputs)
			{
				const FAnyDataReference* Ref = Built->BoundData.GetOutputs().FindDataReference(Vertex.VertexName);
				if (Ref == nullptr || !(IsAudioType(Vertex.DataTypeName) || IsCatType(Vertex.DataTypeName)))
				{
					continue;
				}

				bool bWritten = false;
				bool bAllZero = true;
				auto Scan = [&bWritten, &bAllZero, SharedSilence](TArrayView<const float> InView)
				{
					bWritten |= !InView.IsEmpty() && InView.GetData() != SharedSilence;
					for (const float Sample : InView)
					{
						bAllZero &= (Sample == 0.f);
					}
				};
				if (IsAudioType(Vertex.DataTypeName))
				{
					Scan(static_cast<const FAudioBuffer*>(Ref->GetRaw())->GetView());
				}
				else
				{
					const FChannelAgnosticType& Cat = *static_cast<const FChannelAgnosticType*>(Ref->GetRaw());
					for (int32 Channel = 0; Channel < Cat.NumChannels(); ++Channel)
					{
						Scan(Cat.GetChannel(Channel));
					}
				}

				int32& Count = SilentBlocks.FindOrAdd(Vertex.VertexName);
				Count = (bWritten && bAllZero) ? Count + 1 : 0;
			}
		}

		FString Lines;
		FString PluginName;
#if WITH_EDITORONLY_DATA
		PluginName = Frontend::INodeClassRegistry::GetChecked().GetOwningPluginName(InContext.RegistryKey).ToString();
#endif // WITH_EDITORONLY_DATA
		for (const TPair<FVertexName, int32>& Pair : SilentBlocks)
		{
			if (Pair.Value >= NumSilentBlocks)
			{
				Lines += FString::Printf(TEXT("%s\t%s\t%s\n"), *PluginName, *GetPrettyName(InContext.RegistryKey), *Pair.Key.ToString());
			}
		}
		if (!Lines.IsEmpty())
		{
			const FString Path = FPaths::ProjectSavedDir() / TEXT("BufferTableAB") / TEXT("earlyout_candidates.tsv");
			FFileHelper::SaveStringToFile(Lines, *Path, FFileHelper::EEncodingOptions::AutoDetect, &IFileManager::Get(), FILEWRITE_Append);
		}
	}

	void RunBufferLifetimeChecks(const FRunContext& InContext)
	{
		TArray<FBufferInput> Inputs;
		for (const FInputDataVertex& Vertex : InContext.Node.GetVertexInterface().GetInputInterface())
		{
			if (IsAudioType(Vertex.DataTypeName) || IsCatType(Vertex.DataTypeName))
			{
				Inputs.Add({Vertex.VertexName, IsCatType(Vertex.DataTypeName)});
			}
		}

		FVertexName FirstAudioOutput;
		bool bHasBufferOutput = false;
		for (const FOutputDataVertex& Vertex : InContext.Node.GetVertexInterface().GetOutputInterface())
		{
			if (IsAudioType(Vertex.DataTypeName) || IsCatType(Vertex.DataTypeName))
			{
				bHasBufferOutput = true;
				if (FirstAudioOutput.IsNone() && IsAudioType(Vertex.DataTypeName))
				{
					FirstAudioOutput = Vertex.VertexName;
				}
			}
		}

		if (Inputs.IsEmpty() && !bHasBufferOutput)
		{
			return;
		}

		if (Inputs.IsEmpty())
		{
			RunPatterns(InContext, Inputs, TEXT("no buffer inputs"));
			return;
		}

		if (bHasBufferOutput)
		{
			ReportEarlyOutCandidates(InContext);
		}

		constexpr int32 NumPatterns = static_cast<int32>(EInputPattern::Num);
		for (int32 PatternIndex = 0; PatternIndex < NumPatterns; ++PatternIndex)
		{
			const EInputPattern Pattern = static_cast<EInputPattern>(PatternIndex);
			for (FBufferInput& Input : Inputs)
			{
				Input.Pattern = Pattern;
			}
			RunPatterns(InContext, Inputs, FString::Printf(TEXT("every input %s"), LexToString(Pattern)));
		}

		// Mixed: each input on a different pattern, rotated so every input meets every pattern.
		if (Inputs.Num() > 1)
		{
			for (int32 Rotation = 0; Rotation < NumPatterns; ++Rotation)
			{
				TArray<FString> Parts;
				for (int32 InputIndex = 0; InputIndex < Inputs.Num(); ++InputIndex)
				{
					Inputs[InputIndex].Pattern = static_cast<EInputPattern>((InputIndex + Rotation) % NumPatterns);
					Parts.Add(FString::Printf(TEXT("%s %s"), *Inputs[InputIndex].VertexName.ToString(), LexToString(Inputs[InputIndex].Pattern)));
				}
				RunPatterns(InContext, Inputs, FString::Printf(TEXT("mixed: %s"), *FString::Join(Parts, TEXT(", "))));
			}
		}

		if (!FirstAudioOutput.IsNone() && !Inputs[0].bIsCat)
		{
			RunChained(InContext, Inputs, FirstAudioOutput, EInputPattern::Written);
			RunChained(InContext, Inputs, FirstAudioOutput, EInputPattern::GoesAbsentMidRun);
		}
	}

	// Restores a cvar the test turned on, whatever path the test leaves by.
	struct FScopedIntCVar
	{
		IConsoleVariable* Variable = nullptr;
		int32 Previous = 0;

		FScopedIntCVar(const TCHAR* InName, const int32 InValue)
			: Variable(IConsoleManager::Get().FindConsoleVariable(InName))
		{
			if (Variable != nullptr)
			{
				Previous = Variable->GetInt();
				Variable->Set(InValue, ECVF_SetByCode);
			}
		}

		~FScopedIntCVar()
		{
			if (Variable != nullptr)
			{
				Variable->Set(Previous, ECVF_SetByCode);
			}
		}

		bool IsValid() const
		{
			return Variable != nullptr;
		}
	};
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FMetasoundAutomatedNodeTest_BufferLifetime, "Audio.Metasound.AutomatedNodeTest.BufferLifetime", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
void FMetasoundAutomatedNodeTest_BufferLifetime::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	using namespace Metasound::EngineTest;
	GetRegisteredNativeNodeTestBatches(OutBeautifiedNames, OutTestCommands);
}

bool FMetasoundAutomatedNodeTest_BufferLifetime::RunTest(const FString& InBatchTestCommand)
{
	using namespace Metasound;
	using namespace Metasound::EngineTest;
	using namespace Metasound::EngineTest::BufferLifetime;
	using namespace Metasound::Frontend;

	static const FOperatorSettings DefaultOperatorSettings{48000 /* samplerate */, 100.f /* block rate */};
	static const FMetasoundEnvironment SourceEnvironment = GetSourceEnvironmentForTest();

	// Read as each buffer is constructed, so both have to be on before any input exists.
	const FScopedBufferTableLever TableLever{1};
	UTEST_TRUE("au.AudioBuffer.UseTable exists", TableLever.IsValid());
	const FScopedIntCVar Poison(TEXT("au.AudioBuffer.PoisonRecycledRows"), 1);
	UTEST_TRUE("au.AudioBuffer.PoisonRecycledRows exists", Poison.IsValid());

	auto RunChecks = [this](const FNodeRegistryKey& RegistryKey, const INode& InNode)
	{
		if (!IsEnginePluginNode(RegistryKey))
		{
			return;
		}

		const Audio::FAudioBufferTableRef BufferTable = Audio::FAudioBufferTableRef::Acquire(64, DefaultOperatorSettings.GetNumFramesPerBlock());
		FOperatorSettings OperatorSettings = DefaultOperatorSettings;
		OperatorSettings.SetAudioBufferTable(BufferTable.Get());

		const FRunContext Context{*this, RegistryKey, InNode, OperatorSettings, *BufferTable.Get(), SourceEnvironment};
		RunBufferLifetimeChecks(Context);
	};

	RunNodeTestBatch(*this, InBatchTestCommand, RunChecks);

	return true;
}

// The sweep is the generator's, so the GetOutputReadReference contract is checked through a generator: after
// OnGenerateAudio returns, a graph output reads as a block of finite samples, sweep at the start or the end of a block.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetasoundBufferLifetimeOutputsReadableAfterGenerateTest, "Audio.Metasound.BufferLifetimes.OutputsReadableAfterGenerate", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMetasoundBufferLifetimeOutputsReadableAfterGenerateTest::RunTest(const FString&)
{
	using namespace Metasound;
	using namespace Metasound::EngineTest;
	using namespace Metasound::EngineTest::BufferLifetime;

	const FScopedBufferTableLever TableLever{1};
	UTEST_TRUE("au.AudioBuffer.UseTable exists", TableLever.IsValid());
	const FScopedIntCVar Poison(TEXT("au.AudioBuffer.PoisonRecycledRows"), 1);

	const bool bHasEndSweep = IConsoleManager::Get().FindConsoleVariable(TEXT("au.AudioBuffer.SweepAtEndOfBlock")) != nullptr;
	if (!bHasEndSweep)
	{
		AddInfo(TEXT("au.AudioBuffer.SweepAtEndOfBlock is not in this build; checking the start-of-block sweep only."));
	}

	for (const int32 EndSweep : { 0, 1 })
	{
		if (EndSweep == 1 && !bHasEndSweep)
		{
			continue;
		}
		const FScopedIntCVar Sweep(TEXT("au.AudioBuffer.SweepAtEndOfBlock"), EndSweep);

		Test::FNodeTestGraphBuilder Builder;
		const Frontend::FNodeHandle Noise = Builder.AddNode(Metasound::Test::AbsentInputs::NoiseClass(), 1);
		UTEST_TRUE("Noise node was created", Noise->IsValid());
		Builder.AddAndConnectDataReferenceOutput(Noise, "Audio", GetMetasoundDataTypeName<FAudioBuffer>(), "Out");
		TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator();
		UTEST_NOT_NULL("Created generator", Generator.Get());

		const TOptional<TDataReadReference<FAudioBuffer>> Out = Generator->GetOutputReadReference<FAudioBuffer>("Out");
		UTEST_TRUE("Found the output", Out.IsSet());

		TArray<float> Interleaved;
		Interleaved.SetNumZeroed(Generator->OperatorSettings.GetNumFramesPerBlock() * Generator->GetNumChannels());
		for (int32 Block = 0; Block < NumBlocks; ++Block)
		{
			Generator->OnGenerateAudio(Interleaved.GetData(), Interleaved.Num());

			const TArrayView<const float> View = (*Out)->GetView();
			const FString Bad = FindBadSample(View);
			UTEST_TRUE(*FString::Printf(TEXT("End sweep %d, block %d: the output reads a block after OnGenerateAudio"), EndSweep, Block),
				View.Num() == Generator->OperatorSettings.GetNumFramesPerBlock());
			UTEST_TRUE(*FString::Printf(TEXT("End sweep %d, block %d: %s"), EndSweep, Block, *Bad), Bad.IsEmpty());
		}
	}

	return true;
}

// A clean sweep only means something if the poison check can fire: a view cached across a recycle has to read as poison.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetasoundBufferLifetimePoisonCheckFiresTest, "Audio.Metasound.BufferLifetimes.PoisonCheckSeesARecycledRow", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMetasoundBufferLifetimePoisonCheckFiresTest::RunTest(const FString&)
{
	using namespace Metasound;
	using namespace Metasound::EngineTest;
	using namespace Metasound::EngineTest::BufferLifetime;

	const FScopedBufferTableLever TableLever{1};
	UTEST_TRUE("au.AudioBuffer.UseTable exists", TableLever.IsValid());
	const FScopedIntCVar Poison(TEXT("au.AudioBuffer.PoisonRecycledRows"), 1);
	UTEST_TRUE("au.AudioBuffer.PoisonRecycledRows exists", Poison.IsValid());

	FOperatorSettings Settings{48000, 100.f};
	const Audio::FAudioBufferTableRef Table = Audio::FAudioBufferTableRef::Acquire(8, Settings.GetNumFramesPerBlock());
	Settings.SetAudioBufferTable(Table.Get());

	FAudioBuffer Buffer(Settings);
	const TArrayView<float> Cached = Buffer.GetOrCreateView();
	UTEST_TRUE("A fresh row reads clean", FindBadSample(Cached).IsEmpty());

	Table.Get()->RecycleAllRows();
	UTEST_TRUE("The cached view of a recycled row reads as poison", FindBadSample(Cached).Contains(TEXT("poison")));
	UTEST_TRUE("The buffer itself reads absent once its row is recycled", Buffer.GetView().IsEmpty());

	return true;
}

#endif // WITH_EDITORONLY_DATA

#endif // WITH_DEV_AUTOMATION_TESTS
