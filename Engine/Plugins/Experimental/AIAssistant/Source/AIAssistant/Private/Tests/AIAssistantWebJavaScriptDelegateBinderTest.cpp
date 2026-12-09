// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/UnrealString.h"
#include "Misc/AutomationTest.h"
#include "UObject/Object.h"
#include "UObject/Package.h"

#include "AIAssistantTestFlags.h"
#include "AIAssistantFakeWebJavaScriptDelegateBinder.h"
#include "AIAssistantWebJavaScriptDelegateBinder.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace UE::AIAssistant;

const FString ObjectName(TEXT("ObjectToBind"));

BEGIN_DEFINE_SPEC(
	FAIAssistantWebJavaScriptDelegateBinderSpec,
	"AIAssistant.Assistant.WebJavaScriptDelegateBinder",
	AIAssistantTest::Flags)
END_DEFINE_SPEC(FAIAssistantWebJavaScriptDelegateBinderSpec)

void FAIAssistantWebJavaScriptDelegateBinderSpec::Define()
{
	It(TEXT("binds and unbinds an object"), [this]
	{
		UObject* Object = GetTransientPackage();
		FFakeWebJavaScriptDelegateBinder Binder;
		Binder.BindUObject(ObjectName, Object);
		TestEqual(TEXT("NumberOfBoundObjects"), 1, Binder.BoundObjects.Num());
		Binder.UnbindUObject(ObjectName, Object);
		TestEqual(TEXT("NumberOfBoundObjects"), 0, Binder.BoundObjects.Num());
	});
}

BEGIN_DEFINE_SPEC(
	FAIAssistantScopedWebJavaScriptDelegateBinderSpec,
	"AIAssistant.Assistant.ScopedWebJavaScriptDelegateBinder",
	AIAssistantTest::Flags)
END_DEFINE_SPEC(FAIAssistantScopedWebJavaScriptDelegateBinderSpec)

void FAIAssistantScopedWebJavaScriptDelegateBinderSpec::Define()
{
	It(TEXT("binds an object for its scope and unbinds it on destruction"), [this]
	{
		UObject* Object = GetTransientPackage();
		FFakeWebJavaScriptDelegateBinder Binder;
		{
			FScopedWebJavaScriptDelegateBinder ScopedBinder(Binder, ObjectName, Object);
			TestEqual(TEXT("NumberOfBoundObjects"), 1, Binder.BoundObjects.Num());
		}
		TestEqual(TEXT("NumberOfBoundObjects"), 0, Binder.BoundObjects.Num());
	});
}

#endif  // WITH_DEV_AUTOMATION_TESTS
