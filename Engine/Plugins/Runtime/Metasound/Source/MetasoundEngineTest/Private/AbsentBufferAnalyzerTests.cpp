// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Analysis/MetasoundFrontendAnalyzerAddress.h"
#include "Analysis/MetasoundFrontendVertexAnalyzerEnvelopeFollower.h"
#include "BufferTableLeverScope.h"
#include "DSP/AudioBufferLifetime.h"
#include "DSP/FloatArrayMath.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundOperatorSettings.h"
#include "MetasoundOutputStorage.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetasoundEnvelopeFollowerAnalyzerAbsentTest, "Audio.Metasound.AbsentInputs.EnvelopeFollowerAnalyzerReleases", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMetasoundEnvelopeFollowerAnalyzerAbsentTest::RunTest(const FString&)
{
	using namespace Metasound;
	using namespace Metasound::Frontend;

	const EngineTest::FScopedBufferTableLever Lever(1);
	UTEST_TRUE(TEXT("Buffer table lever found"), Lever.IsValid());

	FOperatorSettings Settings(48000, 100.f);
	Audio::FAudioBufferTableRef Table = Audio::FAudioBufferTableRef::Acquire(4, Settings.GetNumFramesPerBlock(), TEXT("EnvelopeFollowerAnalyzerAbsentTest"));
	Settings.SetAudioBufferTable(Table.Get());

	FAudioBufferWriteRef Buffer = FAudioBufferWriteRef::CreateNew(Settings);
	const FAnyDataReference BufferRef(Buffer);

	FAnalyzerAddress Address;
	Address.DataType = GetMetasoundDataTypeName<FAudioBuffer>();
	Address.AnalyzerName = FVertexAnalyzerEnvelopeFollower::GetAnalyzerName();
	Address.AnalyzerInstanceID = FGuid::NewGuid();
	Address.AnalyzerMemberName = FVertexAnalyzerEnvelopeFollower::FOutputs::GetValue().Name;
	FVertexAnalyzerEnvelopeFollower Analyzer({ Address, Settings, BufferRef });

	float Envelope = 0.f;
	Analyzer.OnOutputDataChanged.BindLambda([&Envelope](FName, TSharedPtr<IOutputStorage> InData)
	{
		Envelope = static_cast<TOutputStorage<float>*>(InData.Get())->Get();
	});

	// A loud block, then the row goes back to the table so the buffer is absent.
	for (int32 Block = 0; Block < 10; ++Block)
	{
		Audio::ArraySetToConstantInplace(Buffer->GetOrCreateView(), 1.f);
		Analyzer.Execute();
	}
	UTEST_TRUE(TEXT("Envelope rose on a loud input"), Envelope > 0.5f);

	Table->RecycleAllRows();
	UTEST_TRUE(TEXT("Buffer is absent after its row is recycled"), Buffer->GetView().IsEmpty());

	// One block in, the envelope is releasing, not reset: an analyzer that zeroed it on absence would pass the check below.
	const float LoudEnvelope = Envelope;
	Analyzer.Execute();
	UTEST_TRUE(TEXT("First absent block releases rather than resets"), Envelope > 0.f && Envelope < LoudEnvelope);

	for (int32 Block = 1; Block < 20; ++Block)
	{
		Analyzer.Execute();
	}
	UTEST_TRUE(TEXT("Envelope released through an absent input"), Envelope < 0.01f);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
