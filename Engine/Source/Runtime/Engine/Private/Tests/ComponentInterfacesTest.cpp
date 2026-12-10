// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/ComponentInterfaces.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Misc/TextBuffer.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FComponentInterfacesRemoveImplementerByHandleTest, "System.Engine.Components.ComponentInterfaces.RemoveImplementerByHandle", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FComponentInterfacesRemoveImplementerByHandleTest::RunTest(const FString& Parameters)
{
	// Two registrations on one class, as when several modules resolve the interfaces of one component class.
	// UTextBuffer has no implementer of its own, so only these two answer for it.
	UClass* ImplementerClass = UTextBuffer::StaticClass();
	int32 NumFirstCalls = 0;
	int32 NumSecondCalls = 0;
	const FComponentInterfaceImplementerHandle FirstHandle = IPrimitiveComponent::AddImplementer({ ImplementerClass, [&NumFirstCalls](UObject*) -> TArray<IPrimitiveComponent*>
	{
		++NumFirstCalls;
		return {};
	}});
	const FComponentInterfaceImplementerHandle SecondHandle = IPrimitiveComponent::AddImplementer({ ImplementerClass, [&NumSecondCalls](UObject*) -> TArray<IPrimitiveComponent*>
	{
		++NumSecondCalls;
		return {};
	}});
	ON_SCOPE_EXIT
	{
		IPrimitiveComponent::RemoveImplementer(FirstHandle);
		IPrimitiveComponent::RemoveImplementer(SecondHandle);
	};

	TestTrue(TEXT("Each registration gets a valid handle"), FirstHandle.IsValid() && SecondHandle.IsValid());
	TestNotEqual(TEXT("Each registration gets its own handle"), FirstHandle.Id, SecondHandle.Id);

	UTextBuffer* Object = NewObject<UTextBuffer>(GetTransientPackage());
	TArray<IPrimitiveComponent*> Interfaces;
	TComponentInterfaceProvider<IPrimitiveComponent>::Provides(Object, Interfaces);
	TestEqual(TEXT("The first registration resolves the object"), NumFirstCalls, 1);
	TestEqual(TEXT("The second registration resolves the object"), NumSecondCalls, 1);

	IPrimitiveComponent::RemoveImplementer(FirstHandle);
	TComponentInterfaceProvider<IPrimitiveComponent>::Provides(Object, Interfaces);
	TestEqual(TEXT("The removed registration no longer resolves"), NumFirstCalls, 1);
	TestEqual(TEXT("The other registration of the same class still resolves"), NumSecondCalls, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FComponentInterfacesRemoveImplementerByHandleOfOtherInterfaceTest, "System.Engine.Components.ComponentInterfaces.RemoveImplementerByHandleOfOtherInterface", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FComponentInterfacesRemoveImplementerByHandleOfOtherInterfaceTest::RunTest(const FString& Parameters)
{
	UClass* ImplementerClass = UTextBuffer::StaticClass();
	int32 NumSkinnedCalls = 0;
	const FComponentInterfaceImplementerHandle PrimitiveHandle = IPrimitiveComponent::AddImplementer({ ImplementerClass, [](UObject*) -> TArray<IPrimitiveComponent*>
	{
		return {};
	}});
	const FComponentInterfaceImplementerHandle SkinnedHandle = ISkinnedMeshComponent::AddImplementer({ ImplementerClass, [&NumSkinnedCalls](UObject*) -> TArray<ISkinnedMeshComponent*>
	{
		++NumSkinnedCalls;
		return {};
	}});
	ON_SCOPE_EXIT
	{
		IPrimitiveComponent::RemoveImplementer(PrimitiveHandle);
		ISkinnedMeshComponent::RemoveImplementer(SkinnedHandle);
	};

	TestNotEqual(TEXT("Registrations of different interfaces get different handles"), PrimitiveHandle.Id, SkinnedHandle.Id);

	ISkinnedMeshComponent::RemoveImplementer(PrimitiveHandle);
	UTextBuffer* Object = NewObject<UTextBuffer>(GetTransientPackage());
	TArray<ISkinnedMeshComponent*> Interfaces;
	TComponentInterfaceProvider<ISkinnedMeshComponent>::Provides(Object, Interfaces);
	TestEqual(TEXT("A handle of another interface removes no registration"), NumSkinnedCalls, 1);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
