// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Interfaces/MetasoundFrontendSourceInterface.h"
#include "Interfaces/MetasoundOutputFormatInterfaces.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundEnvironment.h"
#include "MetasoundFrontendGraph.h"
#include "MetasoundFrontendGraphBuilder.h"
#include "MetasoundGenerator.h"
#include "MetasoundOperatorBuilderSettings.h"
#include "MetasoundOperatorSettings.h"
#include "Templates/UniquePtr.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace Metasound::Test::SourceBuilderGenerator
{
	// Environment instance ID of every generator built here, which a graph analyzer view needs to reach the generator's analyzer.
	inline constexpr uint64 InstanceID = 123;

	inline FOperatorSettings MakeOperatorSettings()
	{
		constexpr FSampleRate SampleRate = 48000;
		constexpr int32 SamplesPerBlock = 256;

		return FOperatorSettings{ SampleRate, static_cast<float>(SampleRate) / SamplesPerBlock };
	}

	// Builds a synchronous mono generator from the builder's document, with internal data references kept for graph analysis.
	inline TUniquePtr<FMetasoundGenerator> BuildGeneratorFromBuilder(UMetaSoundSourceBuilder& InBuilder)
	{
		const FMetasoundFrontendDocument& Document = InBuilder.GetConstBuilder().GetConstDocumentChecked();
		const FTopLevelAssetPath AssetPath(GetTransientPackage()->GetFName(), FName("SourceBuilderTest"));

		TUniquePtr<FFrontendGraph> Graph = Frontend::FGraphBuilder::CreateGraph(Document, AssetPath);
		if (!Graph)
		{
			return nullptr;
		}

		FOperatorBuilderSettings BuilderSettings;
		BuilderSettings.bFailOnAnyError = true;
		BuilderSettings.bPopulateInternalDataReferences = true;
		BuilderSettings.bValidateEdgeDataTypesMatch = true;
		BuilderSettings.bValidateNoCyclesInGraph = true;
		BuilderSettings.bValidateNoDuplicateInputs = true;
		BuilderSettings.bValidateOperatorOutputsAreBound = true;
		BuilderSettings.bValidateVerticesExist = true;

		FMetasoundEnvironment Environment;
		Environment.SetValue<uint64>(CoreInterface::Environment::InstanceID, InstanceID);

		FGeneratorInitParams GeneratorInitParams
		{
			.OperatorSettings = MakeOperatorSettings(),
			.BuilderSettings = MoveTemp(BuilderSettings),
			.Graph = MakeShared<const FFrontendGraph, ESPMode::ThreadSafe>(*Graph),
			.Environment = Environment,
			.AudioOutputNames = { Metasound::Engine::OutputFormatMonoInterface::Outputs::MonoOut },
			.bBuildSynchronous = true,
			.AssetPath = FTopLevelAssetPath(FName(), "TestMetasound")
		};

		return MakeUnique<FMetasoundConstGraphGenerator>(MoveTemp(GeneratorInitParams));
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
