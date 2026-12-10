// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Sound/SoundWave.h"
#include "SoundWaveCompiler.h"
#include "ThumbnailRendering/SoundWaveThumbnailRenderer.h"
#include "ThumbnailRendering/ThumbnailManager.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

BEGIN_DEFINE_SPEC(
	FSoundWaveThumbnailRendererSpec,
	TEXT("Audio.Editor.Thumbnails.SoundWave"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	TStrongObjectPtr<USoundWave> SoundWave;
	USoundWaveThumbnailRenderer* Renderer = nullptr;

END_DEFINE_SPEC(FSoundWaveThumbnailRendererSpec)

void FSoundWaveThumbnailRendererSpec::Define()
{
	BeforeEach([this]()
	{
		// With an audio device, a wave with no source data logs this when the device tries to build it
		AddExpectedMessagePlain(TEXT("failed to parse as a wave"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, -1);
		SoundWave.Reset(NewObject<USoundWave>(GetTransientPackage()));
		FThumbnailRenderingInfo* RenderingInfo = UThumbnailManager::Get().GetRenderingInfo(SoundWave.Get());
		Renderer = RenderingInfo ? Cast<USoundWaveThumbnailRenderer>(RenderingInfo->Renderer) : nullptr;
		TestNotNull(TEXT("Sound Wave thumbnail renderer"), Renderer);
	});

	AfterEach([this]()
	{
		// An edit queues an async build of the empty wave, which would log its error during the next spec.
		FSoundWaveCompilingManager::Get().FinishCompilation({ SoundWave.Get() });
		SoundWave.Reset();
		Renderer = nullptr;
	});

	It(TEXT("renders an up-to-date waveform once instead of on every request"), [this]()
	{
		SoundWave->SetRedrawThumbnail(false);
		TestTrue(TEXT("Render frequency is not real-time"), Renderer->GetThumbnailRenderFrequency(SoundWave.Get()) != EThumbnailRenderFrequency::Realtime);
	});

	It(TEXT("re-renders after an import or reimport marks the waveform out of date"), [this]()
	{
		SoundWave->SetRedrawThumbnail(true);
		TestEqual(TEXT("Render frequency"), Renderer->GetThumbnailRenderFrequency(SoundWave.Get()), EThumbnailRenderFrequency::Realtime);
	});

	It(TEXT("dirties the thumbnail when the wave is edited"), [this]()
	{
		bool bDirtied = false;
		const FSoftObjectPath WavePath(SoundWave.Get());
		const FDelegateHandle Handle = UThumbnailManager::Get().GetOnThumbnailDirtied().AddLambda([&bDirtied, &WavePath](const FSoftObjectPath& DirtiedPath)
		{
			bDirtied |= DirtiedPath == WavePath;
		});

		SoundWave->PostEditChange();
		UThumbnailManager::Get().GetOnThumbnailDirtied().Remove(Handle);

		TestTrue(TEXT("Thumbnail dirtied"), bDirtied);
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
