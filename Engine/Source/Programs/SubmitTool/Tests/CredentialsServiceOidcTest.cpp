// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Logic/CredentialsService.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace
{
	FString MakeJwt(const int64 InExpirationUnixSeconds)
	{
		const FString Payload = FString::Printf(TEXT("{\"exp\":%lld}"), InExpirationUnixSeconds);
		return TEXT("e30.") + FBase64::Encode(Payload, EBase64Mode::UrlSafe).Replace(TEXT("="), TEXT("")) + TEXT(".sig");
	}

	FString TokenFrom(const FSubmitToolParameters& InParameters)
	{
		// The ticker registered by the constructor keeps a raw pointer, so the service is leaked on purpose.
		FCredentialsService* Service = new FCredentialsService(InParameters);
		FString Token;
		Service->QueueWorkForToken([&Token](const FString& InToken) { Token = InToken; }).Wait();
		return Token;
	}
}

GROUP_TEST_CASE("CredentialsServiceOidcTest", "SubmitTool::Logic::FCredentialsService::TokenFromEnvironmentVariable", "[SubmitTool][Logic][FCredentialsService]")
{
	const FString Jwt = MakeJwt(FDateTime::UtcNow().ToUnixTimestamp() + 3600);
	FPlatformMisc::SetEnvironmentVar(TEXT("SUBMITTOOL_TEST_OIDC_TOKEN"), *Jwt);

	FSubmitToolParameters Parameters;
	Parameters.OAuthParameters.OAuthTokenTool = TEXT("not-run-when-the-environment-has-a-token");
	Parameters.OAuthParameters.OAuthTokenEnvVar = TEXT("SUBMITTOOL_TEST_OIDC_TOKEN");

	CHECK_EQUALS(TEXT("Token taken from the environment variable"), TokenFrom(Parameters), Jwt);

	FPlatformMisc::SetEnvironmentVar(TEXT("SUBMITTOOL_TEST_OIDC_TOKEN"), TEXT(""));
}

GROUP_TEST_CASE("CredentialsServiceOidcTest", "SubmitTool::Logic::FCredentialsService::TokenFromFileWinsAndIsTrimmed", "[SubmitTool][Logic][FCredentialsService]")
{
	const FString Jwt = MakeJwt(FDateTime::UtcNow().ToUnixTimestamp() + 3600);
	const FString TokenFile = FPaths::Combine(FPlatformProcess::UserTempDir(), TEXT("SubmitToolOidcTest.token"));
	FFileHelper::SaveStringToFile(TEXT("Bearer ") + Jwt + TEXT("\r\n"), *TokenFile);
	FPlatformMisc::SetEnvironmentVar(TEXT("SUBMITTOOL_TEST_OIDC_TOKEN_FILE"), *TokenFile);
	FPlatformMisc::SetEnvironmentVar(TEXT("SUBMITTOOL_TEST_OIDC_TOKEN"), TEXT("from-the-variable"));

	FSubmitToolParameters Parameters;
	Parameters.OAuthParameters.OAuthTokenTool = TEXT("not-run-when-the-environment-has-a-token");
	Parameters.OAuthParameters.OAuthTokenEnvVar = TEXT("SUBMITTOOL_TEST_OIDC_TOKEN");
	Parameters.OAuthParameters.OAuthTokenFileEnvVar = TEXT("SUBMITTOOL_TEST_OIDC_TOKEN_FILE");

	CHECK_EQUALS(TEXT("File token wins, without the Bearer prefix or line ending"), TokenFrom(Parameters), Jwt);

	FPlatformMisc::SetEnvironmentVar(TEXT("SUBMITTOOL_TEST_OIDC_TOKEN"), TEXT(""));
	FPlatformMisc::SetEnvironmentVar(TEXT("SUBMITTOOL_TEST_OIDC_TOKEN_FILE"), TEXT(""));
	IFileManager::Get().Delete(*TokenFile);
}

GROUP_TEST_CASE("CredentialsServiceOidcTest", "SubmitTool::Logic::FCredentialsService::ExpiredEnvironmentTokenFallsBackToTokenTool", "[SubmitTool][Logic][FCredentialsService]")
{
	const FString Jwt = MakeJwt(FDateTime::UtcNow().ToUnixTimestamp() - 3600);
	FPlatformMisc::SetEnvironmentVar(TEXT("SUBMITTOOL_TEST_OIDC_TOKEN"), *Jwt);

	FSubmitToolParameters Parameters;
	Parameters.OAuthParameters.OAuthTokenTool = TEXT("missing-token-tool-that-cannot-start");
	Parameters.OAuthParameters.OAuthTokenEnvVar = TEXT("SUBMITTOOL_TEST_OIDC_TOKEN");

	CHECK_EQUALS(TEXT("Expired token is not used, the token tool path yields no token"), TokenFrom(Parameters).IsEmpty(), true);

	FPlatformMisc::SetEnvironmentVar(TEXT("SUBMITTOOL_TEST_OIDC_TOKEN"), TEXT(""));
}

#endif // WITH_LOW_LEVEL_TESTS
