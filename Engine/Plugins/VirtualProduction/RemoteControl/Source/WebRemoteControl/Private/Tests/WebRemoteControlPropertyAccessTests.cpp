// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/PlatformProcess.h"
#include "HttpServerRequest.h"
#include "IPAddress.h"
#include "IRemoteControlModule.h"
#include "Misc/AutomationTest.h"
#include "RCAllowedRemoteFunctionCall.h"
#include "RemoteControlDefaultPreprocessors.h"
#include "RemoteControlRequest.h"
#include "RemoteControlSettings.h"
#include "SocketSubsystem.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "WebRemoteControlInternalUtils.h"
#include "WebRemoteControlUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::WebRemoteControl::Tests
{
	/** Builds a /remote/object/property request like a remote client would send it. */
	FHttpServerRequest MakeObjectPropertyRequest(const FString& InObjectPath, const FString& InPropertyName, bool bInWrite)
	{
		FString Body = FString::Printf(TEXT("{\"ObjectPath\":\"%s\",\"PropertyName\":\"%s\""), *InObjectPath, *InPropertyName);
		if (bInWrite)
		{
			Body += FString::Printf(TEXT(",\"PropertyValue\":{\"%s\":true}"), *InPropertyName);
		}
		Body += TEXT("}");

		FHttpServerRequest Request;
		Request.Verb = EHttpServerRequestVerbs::VERB_PUT;
		Request.Headers.Add(TEXT("Content-Type"), { TEXT("application/json") });
		WebRemoteControlUtils::ConvertToUTF8(Body, Request.Body);
		return Request;
	}

	/** Runs the same resolution as the /remote/object/property family of routes (also used by /remote/batch and the WebSocket 'http' route). */
	bool ResolveObjectPropertyRequest(const FHttpServerRequest& InRequest, FRCObjectReference& OutObjectRef, bool& bOutCallbackInvoked)
	{
		bOutCallbackInvoked = false;
		FRCObjectRequest DeserializedRequest;
		const FHttpResultCallback OnComplete = [&bOutCallbackInvoked](TUniquePtr<FHttpServerResponse>)
		{
			bOutCallbackInvoked = true;
		};
		return RemotePayloadSerializer::DeserializeObjectRef(InRequest, OutObjectRef, DeserializedRequest, OnComplete) && OutObjectRef.IsValid();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRemoteControlPropertyAccessPolicyTest, "Plugins.RemoteControl.WebRemoteControl.PropertyAccessPolicy", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRemoteControlPropertyAccessPolicyTest::RunTest(const FString& Parameters)
{
	using namespace UE::WebRemoteControl::Tests;

	URemoteControlSettings* DefaultSettings = GetMutableDefault<URemoteControlSettings>();
	TGuardValue<bool> AllowAnyGuard(DefaultSettings->bAllowRemotePropertyAccessOnDefaultAndSettingsObjects, false);
	TGuardValue<TArray<FRCAllowedRemotePropertyAccess>> AllowListGuard(DefaultSettings->CustomAllowedRemotePropertyAccess, TArray<FRCAllowedRemotePropertyAccess>{});

	// A developer settings object (stand-in for eg. UMovieRenderGraphEditorSettings). URemoteControlSettings' own CDO is already blocked
	// by IRemoteControlModule, so use a separate instance to exercise the new policy through the full request path.
	TStrongObjectPtr<URemoteControlSettings> SettingsObject(NewObject<URemoteControlSettings>(GetTransientPackage(), NAME_None, RF_Transient));
	const FString SettingsPath = SettingsObject->GetPathName();
	const FString PropertyName = GET_MEMBER_NAME_STRING_CHECKED(URemoteControlSettings, bAllowAnyRemoteFunctionCall);

	AddExpectedErrorPlain(TEXT("is not allowed by remote control settings"), EAutomationExpectedErrorFlags::Contains, 2);

	// Exploit shape: remote write to a settings object property through /remote/object/property.
	{
		FRCObjectReference ObjectRef;
		bool bCallbackInvoked = false;
		TestFalse(TEXT("Write to developer settings object is rejected"), ResolveObjectPropertyRequest(MakeObjectPropertyRequest(SettingsPath, PropertyName, /*bInWrite*/true), ObjectRef, bCallbackInvoked));
		TestTrue(TEXT("Rejected write responds to the client"), bCallbackInvoked);
		TestFalse(TEXT("Rejected write does not produce a usable object reference"), ObjectRef.IsValid());
	}

	// Reads follow the same policy.
	{
		FRCObjectReference ObjectRef;
		bool bCallbackInvoked = false;
		TestFalse(TEXT("Read of developer settings object is rejected"), ResolveObjectPropertyRequest(MakeObjectPropertyRequest(SettingsPath, PropertyName, /*bInWrite*/false), ObjectRef, bCallbackInvoked));
	}

	// Class default objects are rejected by the policy itself.
	{
		const FRCObjectReference CDORef(ERCAccess::WRITE_ACCESS, DefaultSettings, FRCFieldPathInfo(PropertyName));
		TestFalse(TEXT("Write to a class default object is rejected"), WebRemoteControlInternalUtils::ValidateObjectPropertyAccess(CDORef, nullptr));
	}

	// Regular objects are unaffected.
	{
		const FRCObjectReference InstanceRef(ERCAccess::WRITE_ACCESS, GetTransientPackage());
		TestTrue(TEXT("Regular objects are allowed"), WebRemoteControlInternalUtils::ValidateObjectPropertyAccess(InstanceRef, nullptr));
	}

	// Explicit allowlist entry restores access to that property only.
	{
		FRCAllowedRemotePropertyAccess Rule;
		Rule.ClassPath = URemoteControlSettings::StaticClass();
		Rule.PropertyName = PropertyName;
		DefaultSettings->CustomAllowedRemotePropertyAccess.Add(Rule);

		FRCObjectReference ObjectRef;
		bool bCallbackInvoked = false;
		TestTrue(TEXT("Allow-listed property can be written"), ResolveObjectPropertyRequest(MakeObjectPropertyRequest(SettingsPath, PropertyName, /*bInWrite*/true), ObjectRef, bCallbackInvoked));

		const FRCObjectReference OtherPropertyRef(ERCAccess::WRITE_ACCESS, SettingsObject.Get(), FRCFieldPathInfo(GET_MEMBER_NAME_STRING_CHECKED(URemoteControlSettings, bRestrictServerAccess)));
		TestFalse(TEXT("Other properties stay rejected"), WebRemoteControlInternalUtils::ValidateObjectPropertyAccess(OtherPropertyRef, nullptr));
		DefaultSettings->CustomAllowedRemotePropertyAccess.Reset();
	}

	// Exposing a property with its edit condition enabled also writes the edit condition property ('bRestrictServerAccess' gates 'bEnableRemotePythonExecution').
	{
		const FString GatedPropertyName = GET_MEMBER_NAME_STRING_CHECKED(URemoteControlSettings, bEnableRemotePythonExecution);
		const FString EditConditionPropertyName = GET_MEMBER_NAME_STRING_CHECKED(URemoteControlSettings, bRestrictServerAccess);

		FRCAllowedRemotePropertyAccess GatedRule;
		GatedRule.ClassPath = URemoteControlSettings::StaticClass();
		GatedRule.PropertyName = GatedPropertyName;
		DefaultSettings->CustomAllowedRemotePropertyAccess.Add(GatedRule);

		const FRCObjectReference GatedRef(ERCAccess::WRITE_ACCESS, SettingsObject.Get(), FRCFieldPathInfo(GatedPropertyName));
		TestTrue(TEXT("Allow-listed gated property can be written"), WebRemoteControlInternalUtils::ValidateObjectPropertyAccess(GatedRef, nullptr));

		FString EditConditionError;
		TestFalse(TEXT("Enabling the edit condition is rejected while the edit condition property isn't allowed"), WebRemoteControlInternalUtils::ValidateEditConditionPropertyAccess(GatedRef, &EditConditionError));
		TestTrue(TEXT("Edit condition refusal names the edit condition property"), EditConditionError.Contains(FString::Printf(TEXT("also writes '%s'"), *EditConditionPropertyName)));

		FRCAllowedRemotePropertyAccess EditConditionRule;
		EditConditionRule.ClassPath = URemoteControlSettings::StaticClass();
		EditConditionRule.PropertyName = EditConditionPropertyName;
		DefaultSettings->CustomAllowedRemotePropertyAccess.Add(EditConditionRule);
		TestTrue(TEXT("Enabling the edit condition is allowed once the edit condition property is allowed"), WebRemoteControlInternalUtils::ValidateEditConditionPropertyAccess(GatedRef, nullptr));

		const FRCObjectReference UngatedRef(ERCAccess::WRITE_ACCESS, SettingsObject.Get(), FRCFieldPathInfo(PropertyName));
		DefaultSettings->CustomAllowedRemotePropertyAccess.Reset();
		TestTrue(TEXT("A property without an edit condition has nothing extra to check"), WebRemoteControlInternalUtils::ValidateEditConditionPropertyAccess(UngatedRef, nullptr));
	}

	// Global opt-in restores the legacy behavior.
	{
		DefaultSettings->bAllowRemotePropertyAccessOnDefaultAndSettingsObjects = true;
		const FRCObjectReference CDORef(ERCAccess::WRITE_ACCESS, DefaultSettings, FRCFieldPathInfo(PropertyName));
		TestTrue(TEXT("Opt-in allows class default objects"), WebRemoteControlInternalUtils::ValidateObjectPropertyAccess(CDORef, nullptr));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRemoteControlDefaultOriginPolicyTest, "Plugins.RemoteControl.WebRemoteControl.DefaultOriginPolicy", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRemoteControlDefaultOriginPolicyTest::RunTest(const FString& Parameters)
{
	URemoteControlSettings* Settings = GetMutableDefault<URemoteControlSettings>();
	TGuardValue<bool> RestrictAccessGuard(Settings->bRestrictServerAccess, false);
	TGuardValue<FString> AllowedOriginGuard(Settings->AllowedOrigin, TEXT("*"));
	TGuardValue<bool> AnyOriginGuard(Settings->bAllowBrowserRequestsFromAnyOrigin, false);

	struct FOriginCase
	{
		const TCHAR* Origin;
		bool bExpectedAllowed;
	};
	const FOriginCase Cases[] = {
		{ TEXT(""), true },                                // Native clients don't send an Origin
		{ TEXT("http://localhost:3000"), true },
		{ TEXT("http://LOCALHOST"), true },
		{ TEXT("http://127.0.0.1:30000"), true },
		{ TEXT("http://127.10.0.1"), true },
		{ TEXT("http://localhost.:3000"), true },          // Fully qualified form of localhost
		{ TEXT("http://127.0.0.1.:30000"), true },
		{ TEXT("http://.:30000"), false },
		{ TEXT("http://localhost..:3000"), false },
		{ TEXT("http://[::1]:8080"), true },
		{ TEXT("http://[::ffff:7f00:1]:30000"), true },     // Browser serialization of [::ffff:127.0.0.1]
		{ TEXT("http://[::ffff:127.0.0.1]"), true },
		{ TEXT("http://[::ffff:808:808]"), false },         // IPv4-mapped 8.8.8.8
		{ TEXT("http://203.0.113.7"), false },              // Documentation range, never assigned to this machine
		{ TEXT("http://0.0.0.0:30000"), false },
		{ TEXT("http://[::]:30000"), false },
		{ TEXT("https://attacker.example"), false },        // Arbitrary web page
		{ TEXT("null"), false },                           // Sandboxed iframe / file://
		{ TEXT("http://localhost.attacker.example"), false },
		{ TEXT("http://127.0.0.1.attacker.example"), false },
		{ TEXT("http://127.0.0.attacker"), false },
		{ TEXT("http://127.0.0.1evil"), false },
		{ TEXT("http://localhost@attacker.example"), false },
		{ TEXT("localhost"), false },                      // Not an origin
	};

	for (const FOriginCase& TestCase : Cases)
	{
		TestEqual(FString::Printf(TEXT("Default origin decision for '%s'"), TestCase.Origin), WebRemoteControlInternalUtils::IsOriginAllowed(TestCase.Origin, nullptr), TestCase.bExpectedAllowed);
	}

	// The RC Web Interface opened from another device through this machine's LAN address (e.g. a tablet loading http://<host IP>:30000).
	if (ISocketSubsystem* const SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM))
	{
		TArray<TSharedPtr<FInternetAddr>> LocalAddresses;
		if (SocketSubsystem->GetLocalAdapterAddresses(LocalAddresses))
		{
			for (const TSharedPtr<FInternetAddr>& LocalAddress : LocalAddresses)
			{
				if (LocalAddress.IsValid() && LocalAddress->GetProtocolType() == FNetworkProtocolTypes::IPv4)
				{
					const FString AdapterOrigin = FString::Printf(TEXT("http://%s:30000"), *LocalAddress->ToString(/*bAppendPort*/false));
					TestTrue(FString::Printf(TEXT("Local adapter origin '%s' is allowed"), *AdapterOrigin), WebRemoteControlInternalUtils::IsOriginAllowed(AdapterOrigin, nullptr));
					break;
				}
			}
		}
	}

	// The RC Web Interface opened through this machine's name (e.g. http://stage-pc:30000). Only the exact name is trusted.
	{
		// Skip placeholder names (eg. "Unix Computer" when uname fails) that a browser could never send and "localhost", which passes regardless.
		const FString ComputerName = FPlatformProcess::ComputerName();
		if (!ComputerName.IsEmpty() && !ComputerName.Contains(TEXT(" ")) && !ComputerName.Equals(TEXT("localhost"), ESearchCase::IgnoreCase))
		{
			const FString LowerName = ComputerName.ToLower();
			TestTrue(TEXT("Computer name origin is allowed"), WebRemoteControlInternalUtils::IsOriginAllowed(FString::Printf(TEXT("http://%s:30000"), *LowerName), nullptr));
			TestTrue(TEXT("Computer name origin is case-insensitive"), WebRemoteControlInternalUtils::IsOriginAllowed(FString::Printf(TEXT("http://%s:30000"), *ComputerName.ToUpper()), nullptr));
			TestTrue(TEXT("Computer name origin with a trailing dot is allowed"), WebRemoteControlInternalUtils::IsOriginAllowed(FString::Printf(TEXT("http://%s.:30000"), *LowerName), nullptr));
			TestFalse(TEXT("Attacker domain prefixed with the computer name is refused"), WebRemoteControlInternalUtils::IsOriginAllowed(FString::Printf(TEXT("http://%s.attacker.example"), *LowerName), nullptr));
			TestFalse(TEXT("Computer name used as a subdomain is refused"), WebRemoteControlInternalUtils::IsOriginAllowed(FString::Printf(TEXT("http://attacker.%s"), *LowerName), nullptr));
			TestFalse(TEXT("Computer name with a suffix is refused"), WebRemoteControlInternalUtils::IsOriginAllowed(FString::Printf(TEXT("http://%s-evil"), *LowerName), nullptr));
			TestFalse(TEXT("Computer name with two trailing dots is refused"), WebRemoteControlInternalUtils::IsOriginAllowed(FString::Printf(TEXT("http://%s..:30000"), *LowerName), nullptr));
		}
		else
		{
			AddInfo(FString::Printf(TEXT("Skipped computer name origin cases, unusable computer name '%s'."), *ComputerName));
		}

		FString HostName;
		ISocketSubsystem* const SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
		if (SocketSubsystem && SocketSubsystem->GetHostName(HostName) && !HostName.IsEmpty())
		{
			TestTrue(FString::Printf(TEXT("Socket host name origin '%s' is allowed"), *HostName), WebRemoteControlInternalUtils::IsOriginAllowed(FString::Printf(TEXT("http://%s:30000"), *HostName), nullptr));
		}
	}

	// Refusals name the settings that allow the origin, so users can find them.
	{
		FString HostNameError;
		TestFalse(TEXT("Unknown host name is refused"), WebRemoteControlInternalUtils::IsOriginAllowed(TEXT("http://stage-alias.studio.example:30000"), &HostNameError));
		TestTrue(TEXT("Host name refusal names the host"), HostNameError.Contains(TEXT("'stage-alias.studio.example' is not this machine's IP address or exact computer name")));
		TestTrue(TEXT("Host name refusal names 'Allowed Origin' with the origin to set"), HostNameError.Contains(TEXT("set 'Allowed Origin' to http://stage-alias.studio.example:30000")));
		TestTrue(TEXT("Host name refusal warns about the 'Restrict Server Access' side effects"), HostNameError.Contains(TEXT("requires 'Restrict Server Access', which also enforces passphrases and the IP allowlist")));
		TestTrue(TEXT("Host name refusal names the opt-in"), HostNameError.Contains(TEXT("'Allow Browser Requests From Any Origin'")));

		FString IPError;
		TestFalse(TEXT("Foreign IP origin is refused"), WebRemoteControlInternalUtils::IsOriginAllowed(TEXT("http://203.0.113.7"), &IPError));
		TestFalse(TEXT("IP refusal has no host name hint"), IPError.Contains(TEXT("computer name")));
		TestTrue(TEXT("IP refusal names 'Allowed Origin'"), IPError.Contains(TEXT("'Allowed Origin'")));
	}

	// HTTP preprocessor rejects a cross-origin request from a web page by default (closes browser -> /remote/object/property).
	{
		AddExpectedErrorPlain(TEXT("is not allowed. Browser requests are only accepted from this machine by default"), EAutomationExpectedErrorFlags::Contains, 1);
		FHttpServerRequest Request;
		Request.Headers.Add(WebRemoteControlInternalUtils::OriginHeader, { TEXT("https://attacker.example") });
		const UE::WebRemoteControl::FPreprocessorResult Result = UE::WebRemoteControl::IPValidationPreprocessor(Request);
		TestTrue(TEXT("Cross-origin request is denied by default"), Result.Result == UE::WebRemoteControl::EPreprocessorResult::RequestHandled);

		FHttpServerRequest NativeRequest;
		const UE::WebRemoteControl::FPreprocessorResult NativeResult = UE::WebRemoteControl::IPValidationPreprocessor(NativeRequest);
		TestTrue(TEXT("Request without origin passes"), NativeResult.Result == UE::WebRemoteControl::EPreprocessorResult::RequestPassthrough);
	}

	// Explicit opt-in restores the legacy behavior.
	Settings->bAllowBrowserRequestsFromAnyOrigin = true;
	TestTrue(TEXT("Opt-in allows any origin"), WebRemoteControlInternalUtils::IsOriginAllowed(TEXT("https://attacker.example"), nullptr));

	// An explicit allowed origin takes precedence over the default policy.
	Settings->bAllowBrowserRequestsFromAnyOrigin = false;
	Settings->bRestrictServerAccess = true;
	Settings->AllowedOrigin = TEXT("*.studio.example");
	TestTrue(TEXT("Explicitly allowed origin"), WebRemoteControlInternalUtils::IsOriginAllowed(TEXT("https://stage.studio.example"), nullptr));
	FString AllowListError;
	TestFalse(TEXT("Origin outside the explicit allowlist"), WebRemoteControlInternalUtils::IsOriginAllowed(TEXT("https://attacker.example"), &AllowListError));
	TestTrue(TEXT("Allowlist refusal shows the configured 'Allowed Origin'"), AllowListError.Contains(TEXT("'Allowed Origin': '*.studio.example'")));
	TestTrue(TEXT("Local origin stays allowed with an explicit allowed origin"), WebRemoteControlInternalUtils::IsOriginAllowed(TEXT("http://localhost:30000"), nullptr));
	TestTrue(TEXT("Loopback origin stays allowed with an explicit allowed origin"), WebRemoteControlInternalUtils::IsOriginAllowed(TEXT("http://127.0.0.1:30000"), nullptr));

	// The port is part of the matched origin.
	TestFalse(TEXT("Wildcard without a port doesn't match an origin with a port"), WebRemoteControlInternalUtils::IsOriginAllowed(TEXT("http://stage.studio.example:30000"), nullptr));
	Settings->AllowedOrigin = TEXT("*.studio.example:30000");
	TestTrue(TEXT("Wildcard with a port matches the Web App origin"), WebRemoteControlInternalUtils::IsOriginAllowed(TEXT("http://stage.studio.example:30000"), nullptr));
	TestFalse(TEXT("Wildcard with a port doesn't match another port"), WebRemoteControlInternalUtils::IsOriginAllowed(TEXT("http://stage.studio.example:8080"), nullptr));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
