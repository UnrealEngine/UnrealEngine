// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModelContextProtocolUtils.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FModelContextProtocolUtilsTests, "AIAssistant.ModelContextProtocol.Utils", EAutomationTestFlags::ProductFilter | EAutomationTestFlags_ApplicationContextMask)
END_DEFINE_SPEC(FModelContextProtocolUtilsTests)

void FModelContextProtocolUtilsTests::Define()
{
	using namespace UE::ModelContextProtocol;

	Describe("TrimOriginForConfiguration", [this]()
	{
		It("should remove surrounding whitespace and trailing slashes", [this]()
		{
			TestEqual("Should trim configuration syntax", TrimOriginForConfiguration(TEXT("  https://tools.example.com:8080///  ")), TEXT("https://tools.example.com:8080"));
		});

		It("should turn a slash-only entry into an empty entry", [this]()
		{
			TestTrue("Should produce an empty entry", TrimOriginForConfiguration(TEXT("///")).IsEmpty());
		});
	});

	Describe("TryParseBareOrigin", [this]()
	{
		It("should normalize the scheme, host, and default port", [this]()
		{
			FString Host;
			FString NormalizedOrigin;
			TestTrue("Should parse the origin", TryParseBareOrigin(TEXT("HTTP://Example.COM:80"), Host, NormalizedOrigin));
			TestEqual("Should normalize the host", Host, TEXT("example.com"));
			TestEqual("Should remove the default port", NormalizedOrigin, TEXT("http://example.com"));
		});

		It("should keep a bracketed IPv6 host and a non-default port", [this]()
		{
			FString Host;
			FString NormalizedOrigin;
			TestTrue("Should parse the IPv6 origin", TryParseBareOrigin(TEXT("http://[::1]:8080"), Host, NormalizedOrigin));
			TestEqual("Should return the bracketed host", Host, TEXT("[::1]"));
			TestEqual("Should keep the non-default port", NormalizedOrigin, TEXT("http://[::1]:8080"));
		});

		It("should accept the largest valid port", [this]()
		{
			FString Host;
			FString NormalizedOrigin;
			TestTrue("Should parse port 65535", TryParseBareOrigin(TEXT("https://tools.example.com:65535"), Host, NormalizedOrigin));
			TestEqual("Should keep port 65535", NormalizedOrigin, TEXT("https://tools.example.com:65535"));
		});

		It("should reject malformed origins", [this]()
		{
			const TArray<FString> InvalidOrigins = {
				TEXT(""),
				TEXT("tools.example.com"),
				TEXT("http://:8080"),
				TEXT("https://tools.example.com:80abc"),
				TEXT("https://tools.example.com:65536"),
				TEXT("http://user@tools.example.com"),
				TEXT("https://tools.example.com/path"),
				TEXT("https://tools.example.com?q=1"),
				TEXT("https://tools.example.com#fragment"),
				TEXT("http://[::1]trailer"),
				TEXT("\r\nX-Evil:1://tools.example.com"),
				TEXT("1http://tools.example.com")
			};

			for (const FString& InvalidOrigin : InvalidOrigins)
			{
				FString Host;
				FString NormalizedOrigin;
				TestFalse(*FString::Printf(TEXT("Should reject '%s'"), *InvalidOrigin), TryParseBareOrigin(InvalidOrigin, Host, NormalizedOrigin));
			}
		});
	});

	Describe("SafeConvertRelativePathToFull", [this]()
	{
		It("should join base path and filename correctly", [this]()
		{
			FString OutFilePath;
			const bool bResult = SafeConvertRelativePathToFull(TEXT("C:/Base"), TEXT("File.txt"), OutFilePath);
			TestTrue("Should succeed", bResult);
			TestTrue("Path should contain filename", OutFilePath.Contains(TEXT("File.txt")));
			TestTrue("Path should be under base", OutFilePath.Contains(TEXT("Base")));
		});

		It("should succeed for paths under the base directory", [this]()
		{
			FString OutFilePath;
			const bool bResult = SafeConvertRelativePathToFull(TEXT("C:/Base"), TEXT("Sub/File.txt"), OutFilePath);
			TestTrue("Should succeed for subdirectory path", bResult);
			TestFalse("OutFilePath should not be empty", OutFilePath.IsEmpty());
		});

		It("should fail for directory traversal attacks", [this]()
		{
			FString OutFilePath;
			const bool bResult = SafeConvertRelativePathToFull(TEXT("C:/Base"), TEXT("../../Escape/File.txt"), OutFilePath);
			TestFalse("Should fail for traversal", bResult);
		});

		It("should clear OutFilePath on failure", [this]()
		{
			FString OutFilePath = TEXT("should be cleared");
			SafeConvertRelativePathToFull(TEXT("C:/Base"), TEXT("../../Escape/File.txt"), OutFilePath);
			TestTrue("OutFilePath should be empty after failure", OutFilePath.IsEmpty());
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
