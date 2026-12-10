// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/RichTextBlock.h"
#include "Engine/DataTable.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "RichTextBlockTestDecorator.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::UMG::Private::RichTextBlockTests
{
	/** Gives the tests access to the protected decorator instances of URichTextBlock. */
	struct FRichTextBlockAccess : public URichTextBlock
	{
		static const TArray<TObjectPtr<URichTextBlockDecorator>>& GetInstanceDecorators(const URichTextBlock& RichText)
		{
			return RichText.*(&FRichTextBlockAccess::InstanceDecorators);
		}
	};
}

// A text style set whose data table has no row struct is accepted.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRichTextBlockStyleSetWithoutRowStructTest,
		"System.Engine.UMG.Components.RichTextBlock.StyleSetWithoutRowStruct",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRichTextBlockStyleSetWithoutRowStructTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<URichTextBlock> RichText(NewObject<URichTextBlock>(GetTransientPackage()));
	TStrongObjectPtr<UDataTable> TableWithoutRowStruct(NewObject<UDataTable>(GetTransientPackage()));
	UTEST_NULL(TEXT("The data table has no row struct"), TableWithoutRowStruct->GetRowStruct());

	RichText->SetTextStyleSet(TableWithoutRowStruct.Get());
	TestTrue(TEXT("The style set is assigned"), RichText->GetTextStyleSet() == TableWithoutRowStruct.Get());
	return true;
}

// SetDecorators replaces the decorator instances instead of adding to them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRichTextBlockSetDecoratorsReplacesInstancesTest,
		"System.Engine.UMG.Components.RichTextBlock.SetDecoratorsReplacesInstances",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRichTextBlockSetDecoratorsReplacesInstancesTest::RunTest(const FString& Parameters)
{
	using UE::UMG::Private::RichTextBlockTests::FRichTextBlockAccess;

	TStrongObjectPtr<URichTextBlock> RichText(NewObject<URichTextBlock>(GetTransientPackage()));
	const TArray<TSubclassOf<URichTextBlockDecorator>> DecoratorClasses = { URichTextBlockTestDecorator::StaticClass() };

	RichText->SetDecorators(DecoratorClasses);
	UTEST_EQUAL(TEXT("One decorator instance after the first call"), FRichTextBlockAccess::GetInstanceDecorators(*RichText).Num(), 1);

	RichText->SetDecorators(DecoratorClasses);
	TestEqual(TEXT("Still one decorator instance after the second call"), FRichTextBlockAccess::GetInstanceDecorators(*RichText).Num(), 1);
	return true;
}

// With a live Slate widget, every decorator instance replaced by SetDecorators stays alive, as the text layout can still use it,
// until the Slate widget is released.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRichTextBlockSetDecoratorsKeepsReplacedInstancesTest,
		"System.Engine.UMG.Components.RichTextBlock.SetDecoratorsKeepsReplacedInstancesWithSlateWidget",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRichTextBlockSetDecoratorsKeepsReplacedInstancesTest::RunTest(const FString& Parameters)
{
	using UE::UMG::Private::RichTextBlockTests::FRichTextBlockAccess;

	TStrongObjectPtr<URichTextBlock> RichText(NewObject<URichTextBlock>(GetTransientPackage()));
	const TSharedRef<SWidget> SlateWidget = RichText->TakeWidget();
	const TArray<TSubclassOf<URichTextBlockDecorator>> DecoratorClasses = { URichTextBlockTestDecorator::StaticClass() };

	RichText->SetDecorators(DecoratorClasses);
	const TWeakObjectPtr<URichTextBlockDecorator> FirstDecorator = RichText->GetDecoratorByClass(URichTextBlockTestDecorator::StaticClass());
	UTEST_TRUE(TEXT("The first decorator instance exists"), FirstDecorator.IsValid());

	RichText->SetDecorators(DecoratorClasses);
	TestEqual(TEXT("One active decorator instance after the second call"), FRichTextBlockAccess::GetInstanceDecorators(*RichText).Num(), 1);
	TestTrue(TEXT("The active decorator instance is a new one"), RichText->GetDecoratorByClass(URichTextBlockTestDecorator::StaticClass()) != FirstDecorator.Get());

	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestTrue(TEXT("The replaced decorator instance survives garbage collection while the Slate widget exists"), FirstDecorator.IsValid());

	RichText->SetDecorators(DecoratorClasses);
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestTrue(TEXT("A decorator instance replaced two calls ago is still kept alive while the Slate widget exists"), FirstDecorator.IsValid());

	RichText->ReleaseSlateResources(true);
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestFalse(TEXT("The replaced decorator instances are released with the Slate widget"), FirstDecorator.IsValid());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
