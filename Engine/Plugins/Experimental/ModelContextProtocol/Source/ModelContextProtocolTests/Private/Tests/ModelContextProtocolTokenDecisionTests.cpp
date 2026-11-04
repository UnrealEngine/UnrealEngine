// Copyright Epic Games, Inc. All Rights Reserved.
// UE 5.9 additions to the MCP server (not in UE6): when requests need the bearer token.

#include "ModelContextProtocolUE59.h"

#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FModelContextProtocolTokenDecisionTests, "AIAssistant.ModelContextProtocol.UE59.TokenDecision", EAutomationTestFlags::ProductFilter | EAutomationTestFlags_ApplicationContextMask)
END_DEFINE_SPEC(FModelContextProtocolTokenDecisionTests)

void FModelContextProtocolTokenDecisionTests::Define()
{
	using namespace UE::ModelContextProtocol::UE59;

	static const TCHAR* const LoopbackAddresses[] = { TEXT("localhost"), TEXT("LOCALHOST"), TEXT("127.0.0.1"), TEXT("127.1.2.3"), TEXT("::1"), TEXT("[::1]"), TEXT(" 127.0.0.1 ") };
	static const TCHAR* const NonLoopbackAddresses[] = { TEXT("any"), TEXT("0.0.0.0"), TEXT("192.168.1.10"), TEXT("10.0.0.5"), TEXT("::"), TEXT("example.com"), TEXT("") };

	Describe("Auto", [this]()
	{
		It("needs no token on a loopback-only server (the editor's default auto-start included)", [this]()
		{
			for (const TCHAR* Address : LoopbackAddresses)
			{
				TestFalse(FString::Printf(TEXT("Auto on '%s'"), Address), DecideTokenRequired(ETokenMode::Auto, Address, 0));
			}
		});

		It("needs the token when the server listens beyond loopback", [this]()
		{
			for (const TCHAR* Address : NonLoopbackAddresses)
			{
				TestTrue(FString::Printf(TEXT("Auto on '%s'"), Address), DecideTokenRequired(ETokenMode::Auto, Address, 0));
			}
		});

		It("needs the token on loopback when extra allowed origins are configured", [this]()
		{
			TestTrue(TEXT("Auto on 127.0.0.1 with one extra origin"), DecideTokenRequired(ETokenMode::Auto, TEXT("127.0.0.1"), 1));
			TestTrue(TEXT("Auto on any with two extra origins"), DecideTokenRequired(ETokenMode::Auto, TEXT("any"), 2));
		});
	});

	Describe("Required", [this]()
	{
		It("needs the token on every bind address", [this]()
		{
			for (const TCHAR* Address : LoopbackAddresses)
			{
				TestTrue(FString::Printf(TEXT("Required on '%s'"), Address), DecideTokenRequired(ETokenMode::Required, Address, 0));
			}
			for (const TCHAR* Address : NonLoopbackAddresses)
			{
				TestTrue(FString::Printf(TEXT("Required on '%s'"), Address), DecideTokenRequired(ETokenMode::Required, Address, 0));
			}
		});
	});

	Describe("Off", [this]()
	{
		It("never needs the token", [this]()
		{
			TestFalse(TEXT("Off on 127.0.0.1"), DecideTokenRequired(ETokenMode::Off, TEXT("127.0.0.1"), 0));
			TestFalse(TEXT("Off on any with an extra origin"), DecideTokenRequired(ETokenMode::Off, TEXT("any"), 1));
		});
	});

	Describe("Token mode", [this]()
	{
		It("parses off, auto and required in any case; empty is Auto", [this]()
		{
			TestTrue(TEXT("empty"), ParseTokenMode(FString()) == ETokenMode::Auto);
			TestTrue(TEXT("auto"), ParseTokenMode(TEXT("auto")) == ETokenMode::Auto);
			TestTrue(TEXT(" Auto "), ParseTokenMode(TEXT(" Auto ")) == ETokenMode::Auto);
			TestTrue(TEXT("off"), ParseTokenMode(TEXT("off")) == ETokenMode::Off);
			TestTrue(TEXT("OFF"), ParseTokenMode(TEXT("OFF")) == ETokenMode::Off);
			TestTrue(TEXT("required"), ParseTokenMode(TEXT("required")) == ETokenMode::Required);
			TestTrue(TEXT("Required"), ParseTokenMode(TEXT("Required")) == ETokenMode::Required);
		});

		It("reads [ModelContextProtocol.UE59] TokenMode from Engine ini", [this]()
		{
			FString CommandLineValue;
			if (FParse::Value(FCommandLine::Get(), TEXT("ModelContextProtocolToken="), CommandLineValue))
			{
				AddInfo(TEXT("-ModelContextProtocolToken= is on the command line and wins over the ini; the ini read is not checked in this run."));
				return;
			}
			static const TCHAR* const Section = TEXT("ModelContextProtocol.UE59");
			FString Previous;
			const bool bHadPrevious = GConfig->GetString(Section, TEXT("TokenMode"), Previous, GEngineIni);
			GConfig->SetString(Section, TEXT("TokenMode"), TEXT("required"), GEngineIni);
			const ETokenMode Required = GetTokenMode();
			GConfig->SetString(Section, TEXT("TokenMode"), TEXT("auto"), GEngineIni);
			const ETokenMode Auto = GetTokenMode();
			if (bHadPrevious)
			{
				GConfig->SetString(Section, TEXT("TokenMode"), *Previous, GEngineIni);
			}
			else
			{
				GConfig->RemoveKey(Section, TEXT("TokenMode"), GEngineIni);
			}
			TestTrue(TEXT("TokenMode=required"), Required == ETokenMode::Required);
			TestTrue(TEXT("TokenMode=auto"), Auto == ETokenMode::Auto);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
