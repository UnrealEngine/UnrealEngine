// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WebTestFixtures.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

const FString& UE::WebTests::GetWritableTestDir()
{
	static const FString WritableTestDir = []() -> FString
	{
		// The user settings dir is not writable everywhere: on some device sandboxes it maps to a storage area which
		// the test app has not been given, while the saved dir or the temp dir is
		const FString CandidateDirectories[] =
		{
			FString(FPlatformProcess::UserSettingsDir()),
			FPaths::ProjectSavedDir(),
			FString(FPlatformProcess::UserTempDir()),
		};

		for (const FString& Directory : CandidateDirectories)
		{
			IFileManager::Get().MakeDirectory(*Directory, true);
			// A new, unique file, so the probe neither replaces an existing file nor passes where only that file is writable
			const FString ProbePath = Directory / FString::Printf(TEXT("WebTestsWriteProbe-%s.tmp"), *FGuid::NewGuid().ToString());
			if (FFileHelper::SaveStringToFile(TEXT("probe"), *ProbePath))
			{
				IFileManager::Get().Delete(*ProbePath);
				UE_LOGF(LogHttp, Display, "WebTests writes test files to %ls", *Directory);
				return Directory;
			}

			UE_LOGF(LogHttp, Display, "WebTests cannot write to %ls, trying the next directory", *Directory);
		}

		UE_LOGF(LogHttp, Warning, "WebTests found no writable directory, tests which write files will fail");
		return FString();
	}();

	return WritableTestDir;
}

FString UE::WebTests::GetWritableTestFilePath(const TCHAR* FileName)
{
	// An empty dir would turn the path into a bare file name, resolved against whatever the working dir is
	REQUIRE(!GetWritableTestDir().IsEmpty());
	return GetWritableTestDir() / FileName;
}

uint64 FHttpModuleTestFixture::GetDownloadBytesPerSecond()
{
	static uint64 BytesPerSecond = 0;
	if (BytesPerSecond == 0)
	{
		const auto TimeDownload = [this](uint32 Size) -> double
		{
			bool bCompleted = false;
			bool bDownloadSucceeded = false;

			TSharedRef<IHttpRequest> HttpRequest = HttpModule->CreateRequest();
			HttpRequest->SetURL(UrlStreamDownload(1, Size));
			// The module has no total timeout by default, and a download that only trickles would never end the wait below.
			HttpRequest->SetTimeout(60.0f);
			HttpRequest->OnProcessRequestComplete().BindLambda([&bCompleted, &bDownloadSucceeded, Size](FHttpRequestPtr HttpRequest, FHttpResponsePtr HttpResponse, bool bSucceeded) {
				bCompleted = true;
				// An error response completes just as fast as a one byte download and would read as a very fast connection.
				bDownloadSucceeded = bSucceeded && HttpResponse != nullptr && HttpResponse->GetResponseCode() == 200 && HttpResponse->GetContent().Num() == static_cast<int32>(Size);
			});

			const double StartSeconds = FPlatformTime::Seconds();
			HttpRequest->ProcessRequest();
			while (!bCompleted)
			{
				HttpModule->GetHttpManager().Tick(0.001f);
				FPlatformProcess::Sleep(0.001f);
			}
			REQUIRE(bDownloadSucceeded);
			return FPlatformTime::Seconds() - StartSeconds;
		};

		// Where connections are reused, this keeps opening the connection out of the timed downloads.
		TimeDownload(1);
		// A download of one byte takes as long as sending the request and waiting for the response, which is not download time.
		// The shorter of two samples is used, because one that was delayed would make the download below look faster than it is.
		const double LatencySeconds = FMath::Min(TimeDownload(1), TimeDownload(1));
		const uint32 ProbeSize = 512 * 1024;
		const double ElapsedSeconds = FMath::Max(TimeDownload(ProbeSize) - LatencySeconds, 0.001);
		BytesPerSecond = FMath::Max<uint64>(static_cast<uint64>(ProbeSize / ElapsedSeconds), 1);
		UE_LOGF(LogHttp, Display, "Measured download speed from the web server: %" UINT64_FMT " bytes per second", BytesPerSecond);
	}
	return BytesPerSecond;
}

uint32 FHttpModuleTestFixture::GetAbandonedDownloadChunkSize(uint32 TotalChunks, uint32 MaxChunkSize)
{
	const uint64 SecondsToDrain = 5;
	const uint64 MinChunkSize = 1024;
	return static_cast<uint32>(FMath::Clamp<uint64>(GetDownloadBytesPerSecond() * SecondsToDrain / TotalChunks, MinChunkSize, FMath::Max<uint64>(MaxChunkSize, MinChunkSize)));
}
