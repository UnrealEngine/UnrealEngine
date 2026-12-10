// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubtitledDialogueTemplate.h"

#include "DocumentTemplates/MetasoundDocumentConfigurator.h"
#include "Interfaces/MetasoundFrontendSourceInterface.h"
#include "Interfaces/MetasoundOutputFormatInterfaces.h"
#include "MetasoundEngineNodesNames.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendLiteral.h"
#include "MetasoundLog.h"
#include "MetasoundWave.h"
#include "SubtitlesMetaSoundInterface.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SubtitledDialogueTemplate)

#define LOCTEXT_NAMESPACE "SubtitlesAndClosedCaptions"

#if WITH_EDITORONLY_DATA
namespace SubtitledDialogueTemplatePrivate
{
	using namespace Metasound;
	using namespace Metasound::Engine;
	using namespace Metasound::Frontend;

	// Non-interface graph input carrying the wave, shown in the details panel and on the graph.
	const FName WaveInputName = "Wave";

	int32 GetNumChannels(const TObjectPtr<USoundWave>& InSound)
	{
		const USoundWave* SoundPtr = InSound.Get();
		return SoundPtr ? SoundPtr->NumChannels : 0;
	}

	FMetasoundFrontendVersion GetOutputVersion(int32 NumChannels)
	{
		switch (NumChannels)
		{
		case 2:		return OutputFormatStereoInterface::GetVersion();
		case 4:		return OutputFormatQuadInterface::GetVersion();
		case 6:		return OutputFormatFiveDotOneInterface::GetVersion();
		case 8:		return OutputFormatSevenDotOneInterface::GetVersion();
		// Covers no wave chosen yet, which needs some output format to stay a valid source.
		default:	return OutputFormatMonoInterface::GetVersion();
		}
	}

	FMetasoundFrontendClassName GetPlayerClassName(int32 NumChannels)
	{
		FMetasoundFrontendClassName ClassName(EngineNodes::Namespace, "Wave Player");
		switch (NumChannels)
		{
		case 2:		ClassName.Variant = EngineNodes::StereoVariant; break;
		case 4:		ClassName.Variant = EngineNodes::QuadVariant; break;
		case 6:		ClassName.Variant = EngineNodes::FiveDotOneVariant; break;
		case 8:		ClassName.Variant = EngineNodes::SevenDotOneVariant; break;
		default:
			ClassName.Variant = EngineNodes::MonoVariant;
			if (NumChannels != 1)
			{
				UE_LOGF(LogMetaSound, Warning, "SoundWave format with %i NumChannels not recognized: using Mono MetaSound WavePlayer", NumChannels);
			}
			break;
		}
		return ClassName;
	}

	TArray<FDocumentConfigurator::FEdgeToOutput> GetAudioOutputEdges(int32 NumChannels)
	{
		using FDC = FDocumentConfigurator;

		auto Edge = [](FName NodeOutput, FName GraphOutput)
		{
			return FDC::FEdgeToOutput { .Node = "WavePlayer", .NodeOutput = NodeOutput, .GraphOutput = GraphOutput };
		};

		switch (NumChannels)
		{
		case 2:
			return
			{
				Edge("Out Left", OutputFormatStereoInterface::Outputs::LeftOut),
				Edge("Out Right", OutputFormatStereoInterface::Outputs::RightOut)
			};
		case 4:
			return
			{
				Edge("Out Front Left", OutputFormatQuadInterface::Outputs::FrontLeftOut),
				Edge("Out Front Right", OutputFormatQuadInterface::Outputs::FrontRightOut),
				Edge("Out Side Left", OutputFormatQuadInterface::Outputs::SideLeftOut),
				Edge("Out Side Right", OutputFormatQuadInterface::Outputs::SideRightOut)
			};
		case 6:
			return
			{
				Edge("Out Front Left", OutputFormatFiveDotOneInterface::Outputs::FrontLeftOut),
				Edge("Out Front Right", OutputFormatFiveDotOneInterface::Outputs::FrontRightOut),
				Edge("Out Front Center", OutputFormatFiveDotOneInterface::Outputs::FrontCenterOut),
				Edge("Out Low Frequency", OutputFormatFiveDotOneInterface::Outputs::LowFrequencyOut),
				Edge("Out Side Left", OutputFormatFiveDotOneInterface::Outputs::SideLeftOut),
				Edge("Out Side Right", OutputFormatFiveDotOneInterface::Outputs::SideRightOut)
			};
		case 8:
			return
			{
				Edge("Out Front Left", OutputFormatSevenDotOneInterface::Outputs::FrontLeftOut),
				Edge("Out Front Right", OutputFormatSevenDotOneInterface::Outputs::FrontRightOut),
				Edge("Out Front Center", OutputFormatSevenDotOneInterface::Outputs::FrontCenterOut),
				Edge("Out Low Frequency", OutputFormatSevenDotOneInterface::Outputs::LowFrequencyOut),
				Edge("Out Side Left", OutputFormatSevenDotOneInterface::Outputs::SideLeftOut),
				Edge("Out Side Right", OutputFormatSevenDotOneInterface::Outputs::SideRightOut),
				Edge("Out Back Left", OutputFormatSevenDotOneInterface::Outputs::BackLeftOut),
				Edge("Out Back Right", OutputFormatSevenDotOneInterface::Outputs::BackRightOut)
			};
		default:
			return { Edge("Out Mono", OutputFormatMonoInterface::Outputs::MonoOut) };
		}
	}
} // namespace SubtitledDialogueTemplatePrivate

bool FMetaSoundSubtitledDialogueTemplate::ConfigureDocument(FMetaSoundFrontendDocumentBuilder& OutBuilder)
{
	using namespace Metasound;
	using namespace Metasound::Engine;
	using namespace Metasound::Frontend;
	using namespace SubtitledDialogueTemplatePrivate;

	using FDC = FDocumentConfigurator;

	const int32 NumChannels = GetNumChannels(Sound);

	FDC Configurator(FDC::FArgs { .Builder = &OutBuilder });

	// Interfaces first, so the document is a valid source even before a wave is chosen. One at a time because
	// the array overload routes through the unexported FDocumentConfigurator::AddInternal.
	Configurator
		.Add(FDC::FInterface { .Version = SourceInterface::GetVersion() })
		.Add(FDC::FInterface { .Version = SourceOneShotInterface::GetVersion() })
		.Add(FDC::FInterface { .Version = GetOutputVersion(NumChannels) })
		.Add(FDC::FInterface { .Version = SubtitlesMetaSoundInterface::GetVersion() });

	if (NumChannels <= 0)
	{
		// No wave chosen yet; an empty but valid document is correct while the user is still editing.
		return true;
	}

	Configurator
	.Set(FDC::FInputLocation { .Name = "UE.Source.OnPlay", .Location = FVector2D(-300, 0) })

	// A graph input rather than a literal on the Wave Player's pin, because the wave has to reach both the
	// Wave Player and the "Subtitle Wave" output, and a pin literal has nothing to branch from.
	.Add(FDC::FInput
	{
		.Name = WaveInputName,
		.DataType = GetMetasoundDataTypeName<FWaveAsset>(),
		.DefaultValue = MakeFrontendLiteral(static_cast<UObject*>(Sound.Get())),
		.Location = FVector2D(-300, 150)
	})
	.Add(FDC::FInputNode { .NodeName = "WaveInput", .InputName = WaveInputName, .Location = FVector2D(-300, 150) })

	.Add(FDC::FNode { .Name = "WavePlayer", .ClassName = GetPlayerClassName(NumChannels), .Location = FVector2D(0, 0) })

	.Add(FDC::FEdgeFromInput { .GraphInput = "UE.Source.OnPlay", .Node = "WavePlayer", .NodeInput = "Play" })

	// Both the input node's input and output vertex are named "Value" (see FRerouteNodeTemplate).
	.Add(FDC::FEdge { .OutputNode = "WaveInput", .Output = "Value", .InputNode = "WavePlayer", .Input = "Wave Asset" })

	.Add<FDC::FEdgeToOutput>(GetAudioOutputEdges(NumChannels))

	.Add(FDC::FEdgeToOutput { .Node = "WavePlayer", .NodeOutput = "On Finished", .GraphOutput = SourceOneShotInterface::Outputs::OnFinished })

	// The wiring this template exists for: without these two edges the interface is declared but silent.
	.Add<FDC::FEdgeToOutput>(
	{
		{ .Node = "WaveInput", .NodeOutput = "Value", .GraphOutput = SubtitlesMetaSoundInterface::Outputs::SubtitleWave },
		{ .Node = "WavePlayer", .NodeOutput = "Is Playing Audio", .GraphOutput = SubtitlesMetaSoundInterface::Outputs::IsSubtitleAudible }
	});

	return Configurator.Succeeded();
}
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR
const FMetaSoundFrontendDocumentTemplate::FEditorOptions& FMetaSoundSubtitledDialogueTemplate::GetEditorOptions() const
{
	static const FEditorOptions SubtitledDialogueOptions
	{
		.AssetActionClasses = { USoundWave::StaticClass() },
		.bTemplatePropertiesVisible = true
	};
	return SubtitledDialogueOptions;
}

void FMetaSoundSubtitledDialogueTemplate::OnAssetInitialized(TArray<UObject*> SelectedObjects, FMetaSoundFrontendDocumentBuilder& OutBuilder)
{
	// Has to match the type exactly so procedural sounds, SourceBuses, MetaSounds etc. aren't used.
	UObject** FirstWave = SelectedObjects.FindByPredicate([](const UObject* Object)
	{
		return Object && Object->GetClass() == USoundWave::StaticClass();
	});

	Sound = FirstWave ? CastChecked<USoundWave>(*FirstWave) : nullptr;
}
#endif // WITH_EDITOR

#undef LOCTEXT_NAMESPACE
