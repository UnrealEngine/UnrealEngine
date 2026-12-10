// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_WORKER

#include "SlateCoreTestHelpers.h"

// Tests for Slate attributes (Types/Attributes): managed and member attribute references.

// TSlateAttributeBase::IdenticalTo looked up the getter handle of 'this' twice.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateCoreManagedAttributeIdenticalToTest, "Slate.Core.Attribute.ManagedAttribute.IdenticalTo", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FSlateCoreManagedAttributeIdenticalToTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::CoreHelpers;
	using FManagedAttribute = STestLeafWidget::FTestManagedAttribute;

	TSharedRef<STestLeafWidget> Widget1 = SNew(STestLeafWidget);

	// IdenticalTo.
	{
		FManagedAttribute Bound(Widget1, TAttribute<int32>::FGetter::CreateLambda([]() { return 5; }), 5);
		FManagedAttribute Unbound(Widget1, 5);
		FManagedAttribute Unbound2(Widget1, 5);
		TestFalse(TEXT("A bound attribute is not identical to an unbound attribute"), Bound.IdenticalTo(Unbound));
		TestFalse(TEXT("An unbound attribute is not identical to a bound attribute"), Unbound.IdenticalTo(Bound));
		TestTrue(TEXT("Two unbound attributes with the same value are identical"), Unbound.IdenticalTo(Unbound2));
		TestTrue(TEXT("A bound attribute is identical to itself"), Bound.IdenticalTo(Bound));
	}
	return true;
}

// TSlateMemberAttributeRef::UpdateAndGet used '->' on a reference (did not compile once instantiated) and had no return after checkf.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateCoreMemberAttributeRefUpdateAndGetTest, "Slate.Core.Attribute.MemberAttributeRef.UpdateAndGet", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FSlateCoreMemberAttributeRefUpdateAndGetTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::CoreHelpers;

	int32 GetterValue = 1;
	TSharedPtr<STestMemberAttributeWidget> Widget = SNew(STestMemberAttributeWidget);
	Widget->BindValue([&GetterValue]() { return GetterValue; });

	STestMemberAttributeWidget::FTestAttributeRef ValueRef = Widget->GetValueRef();
	TestTrue(TEXT("The reference is valid while the widget is alive"), ValueRef.IsValid());

	// Change the getter result without updating the attribute: UpdateAndGet must pull the new value.
	GetterValue = 2;
	TestEqual(TEXT("UpdateAndGet() returns the updated getter value"), ValueRef.UpdateAndGet(), 2);
	GetterValue = 3;
	TestEqual(TEXT("UpdateAndGet(Default) returns the updated getter value"), ValueRef.UpdateAndGet(-1), 3);
	TestEqual(TEXT("Get() returns the value cached by UpdateAndGet"), ValueRef.Get(), 3);

	// Once the widget is destroyed, UpdateAndGet(Default) returns the default value.
	Widget.Reset();
	TestFalse(TEXT("The reference is invalid once the widget is destroyed"), ValueRef.IsValid());
	TestEqual(TEXT("UpdateAndGet(Default) returns the default value once the widget is destroyed"), ValueRef.UpdateAndGet(-1), -1);
	return true;
}

#endif // WITH_AUTOMATION_WORKER
