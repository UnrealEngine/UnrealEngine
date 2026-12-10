// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_CEF3

#include "CEF/CEFBrowserByteResource.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/StringConv.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "WebBrowserModule.h"
#include "WebBrowserSingleton.h"

namespace UE::WebBrowser::Private::ByteResourceTest
{
	/**
	 * The post data and response objects below come out of the CEF DLLs, which need CefInitialize() to have run before
	 * they can make any. Getting the singleton starts CEF in a process that has not used the browser yet.
	 */
	bool IsCEFInitialized(FAutomationTestBase& Test)
	{
		IWebBrowserModule& WebBrowserModule = IWebBrowserModule::Get();
		if (!WebBrowserModule.IsWebModuleAvailable() || WebBrowserModule.GetSingleton() == nullptr)
		{
			Test.AddInfo(TEXT("The CEF libraries are not loaded in this process; skipped."));
			return false;
		}

		// The singleton exists even when CEF is switched off or never started, and then the DLLs cannot be used.
		if (!static_cast<FWebBrowserSingleton*>(WebBrowserModule.GetSingleton())->IsCEFInitialized())
		{
			Test.AddInfo(TEXT("CEF is off or did not start in this process; skipped."));
			return false;
		}
		return true;
	}

	CefRefPtr<CefPostDataElement> MakePostData(TConstArrayView<uint8> Bytes)
	{
		CefRefPtr<CefPostDataElement> PostData = CefPostDataElement::Create();
		PostData->SetToBytes(static_cast<size_t>(Bytes.Num()), Bytes.GetData());
		return PostData;
	}

	FString ToUnrealString(const CefString& Value)
	{
		return FString(WCHAR_TO_TCHAR(Value.ToWString().c_str()));
	}
}

/**
 * CEF reads a resource in chunks of its own choosing, so the handler has to hand over the post data from where the
 * last read left off and report the end of it rather than the same bytes again.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWebBrowserByteResourceReadsInChunksTest, "System.Engine.WebBrowser.ByteResource.ReadsInChunks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWebBrowserByteResourceReadsInChunksTest::RunTest(const FString&)
{
	using namespace UE::WebBrowser::Private::ByteResourceTest;

	if (!IsCEFInitialized(*this))
	{
		return true;
	}

	const TArray<uint8> Payload = { 10, 20, 30, 40, 50, 60, 70, 80 };
	const CefRefPtr<FCEFBrowserByteResource> Resource = new FCEFBrowserByteResource(MakePostData(Payload), TEXT("application/json"));

	const CefRefPtr<CefResponse> Response = CefResponse::Create();
	int64_t ResponseLength = -1;
	CefString RedirectUrl;
	Resource->GetResponseHeaders(Response, ResponseLength, RedirectUrl);
	TestEqual(TEXT("the response is as long as the post data"), static_cast<int64>(ResponseLength), static_cast<int64>(Payload.Num()));
	TestEqual(TEXT("the response carries the mime type the resource was made with"), ToUnrealString(Response->GetMimeType()), FString(TEXT("application/json")));
	TestEqual(TEXT("the response is an OK"), Response->GetStatus(), 200);
	TestTrue(TEXT("the response is not a redirect"), RedirectUrl.empty());

	// A chunk size that does not divide the payload leaves a short last read, which still has to be reported as read.
	constexpr int ChunkSize = 3;
	uint8 Chunk[ChunkSize];
	int BytesRead = 0;
	int32 NumReads = 0;
	TArray<uint8> Received;
	while (Resource->ReadResponse(Chunk, ChunkSize, BytesRead, nullptr))
	{
		TestTrue(TEXT("a read that succeeded handed over at least one byte"), BytesRead > 0);
		TestTrue(TEXT("a read never hands over more than it was asked for"), BytesRead <= ChunkSize);
		Received.Append(Chunk, BytesRead);

		if (++NumReads > Payload.Num())
		{
			AddError(TEXT("The resource kept handing over bytes past the end of the post data."));
			break;
		}
	}

	TestEqual(TEXT("the reads end once the post data has been handed over"), BytesRead, 0);
	TestTrue(TEXT("the reads hand over the post data unchanged"), Received == Payload);
	TestEqual(TEXT("the post data is handed over in as few reads as the chunk size allows"), NumReads, 3);

	return true;
}

/** A request with no body still answers CEF's headers and reports that there is nothing to read, rather than failing. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWebBrowserByteResourceHandlesEmptyPostDataTest, "System.Engine.WebBrowser.ByteResource.HandlesEmptyPostData",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWebBrowserByteResourceHandlesEmptyPostDataTest::RunTest(const FString&)
{
	using namespace UE::WebBrowser::Private::ByteResourceTest;

	if (!IsCEFInitialized(*this))
	{
		return true;
	}

	const CefRefPtr<FCEFBrowserByteResource> Resource = new FCEFBrowserByteResource(CefPostDataElement::Create(), TEXT("text/plain"));

	const CefRefPtr<CefResponse> Response = CefResponse::Create();
	int64_t ResponseLength = -1;
	CefString RedirectUrl;
	Resource->GetResponseHeaders(Response, ResponseLength, RedirectUrl);
	TestEqual(TEXT("an empty body gives a response of no length"), static_cast<int64>(ResponseLength), static_cast<int64>(0));
	TestEqual(TEXT("an empty body still carries its mime type"), ToUnrealString(Response->GetMimeType()), FString(TEXT("text/plain")));
	TestEqual(TEXT("an empty body is still an OK"), Response->GetStatus(), 200);

	constexpr int ChunkSize = 4;
	uint8 Chunk[ChunkSize] = {};
	int BytesRead = -1;
	TestFalse(TEXT("there is nothing to read from an empty body"), Resource->ReadResponse(Chunk, ChunkSize, BytesRead, nullptr));
	TestEqual(TEXT("a read of an empty body hands over no bytes"), BytesRead, 0);

	return true;
}

#endif
