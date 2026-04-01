// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Containers/Array.h"
#include "GameplayTagsManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Templates/UniquePtr.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"

#include "GameplayTagsToolset/GameplayTagsToolset.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	const auto TestFlags =
		EAutomationTestFlags::EditorContext |
		EAutomationTestFlags::ProductFilter |
		EAutomationTestFlags::CriticalPriority;
}

BEGIN_DEFINE_SPEC(FGameplayTagsToolsetSpec, "AI.Toolsets.GameplayTagsToolset.GameplayTagsToolsetSpec",
	TestFlags)

	// Ensure no blueprint script exceptions were caught and clear the handler.
	void ExpectNoException()
	{
		check(ExceptionHandler.IsValid());
		TestEqual(TEXT("Error"), *ExceptionHandler->GetException(), TEXT(""));
		ExceptionHandler.Reset();
	}

	// Ensure blueprint script exception was caught and contains the error message, then clear the
	// handler.
	void ExpectExceptionContains(const FString& ErrorMessage)
	{
		check(ExceptionHandler.IsValid());
		TestTrue(
			*FString::Printf(TEXT("Error contains '%s'"), *ErrorMessage),
			ExceptionHandler->GetException().Contains(ErrorMessage));
		ExceptionHandler.Reset();
	}

	// Ensure blueprint script exception was caught and clear the handler.
	void ExpectException()
	{
		check(ExceptionHandler.IsValid());
		TestNotEqual(TEXT("Has Error"), *ExceptionHandler->GetException(), TEXT(""));
		ExceptionHandler.Reset();
	}

	// Add a test tag that is cleaned up after the test case.
	// Returns the name of the new tag.
	FString AddTestTag(
		const FString& TagNamePostfix,
		const FString& Comment = DefaultTagComment)
	{
		check(ExceptionHandler);
		FString TagName = TestTagName + TagNamePostfix;
		ExceptionHandler->CaptureErrorsIn(
			[this, &TagName, &Comment]()
			{
				UGameplayTagsToolset::AddTag(TagName, Comment, FString() /* Default source */);
			});
		AddedTagNames.Add(TagName);
		return TagName;
	}

private:
	FString TestTagName;
	FString RenamedTagName;
	TArray<FString> AddedTagNames;
	TUniquePtr<UE::ToolsetRegistry::FToolCallExceptionHandler> ExceptionHandler;

private:
	static const FString NonExistentTag;
	static const FString DefaultTagComment;
END_DEFINE_SPEC(FGameplayTagsToolsetSpec)

const FString FGameplayTagsToolsetSpec::NonExistentTag = TEXT("ZZZ.NonExistent.XYZABC123456");
const FString FGameplayTagsToolsetSpec::DefaultTagComment = TEXT("Automated test tag");

void FGameplayTagsToolsetSpec::Define()
{
	using namespace UE::ToolsetRegistry;

	BeforeEach([this]()
	{
		ExceptionHandler = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
		TestTagName = FString::Printf(
			TEXT("ToolsetTest.AutoTest%s"),
			*FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8));
		RenamedTagName = TestTagName + TEXT("Renamed");
		AddedTagNames.Add(RenamedTagName);  // Clean up the renamed tag if it exists.
	});

	AfterEach([this]()
	{
		if (ExceptionHandler.IsValid()) ExpectNoException();
		// Clean up test tags.
		UGameplayTagsManager& Manager = UGameplayTagsManager::Get();
		for (const FString& TagName : AddedTagNames)
		{
			if (Manager.FindTagNode(FName(*TagName)).IsValid())
			{
				UGameplayTagsToolset::RemoveTag(TagName);
			}
		}
		TestTagName.Empty();
		RenamedTagName.Empty();
		AddedTagNames.Empty();
	});

	Describe(TEXT("ListTags"), [this]()
	{
		It(TEXT("Returns a sorted list"), [this]()
		{
			AddTestTag(TEXT("foo"));
			AddTestTag(TEXT("foo.bar"));
			ExceptionHandler->CaptureErrorsIn([this]()
				{
					TArray<FString> Tags = UGameplayTagsToolset::ListTags(FString());
					TArray<FString> Sorted = Tags;
					Sorted.Sort();
					TestEqual("Sorted", Tags, Sorted);
				});
		});

		It(TEXT("Returns empty array for a non-existent parent tag"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
				{
					TArray<FString> Tags = UGameplayTagsToolset::ListTags(NonExistentTag);
					TestEqual("Empty", Tags.Num(), 0);
				});
		});
	});

	Describe(TEXT("GetTagInfo"), [this]()
	{
		It(TEXT("Fails for a non-existent tag"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
				{
					FGameplayTagInfo Info = UGameplayTagsToolset::GetTagInfo(NonExistentTag);
#if WITH_EDITORONLY_DATA
					TestTrue("Comment empty", Info.Comment.IsEmpty());
					TestTrue("Source empty", Info.Source.IsEmpty());
#endif  // WITH_EDITORONLY_DATA
					TestEqual("No children", Info.Children.Num(), 0);
				});
			ExpectException();
		});

		It(TEXT("Returns info for an existing tag"), [this]()
		{
			FString TagName = AddTestTag(TEXT(".foo"));
			TArray<FString> Children =
			{
				AddTestTag(TEXT(".foo.bish")),
				AddTestTag(TEXT(".foo.bosh")),
			};
			ExceptionHandler->CaptureErrorsIn([this, &TagName, &Children]()
				{
					FGameplayTagInfo Info = UGameplayTagsToolset::GetTagInfo(TagName);
#if WITH_EDITORONLY_DATA
					TestEqual(TEXT("Comment"), Info.Comment, DefaultTagComment);
					TestEqual(
						TEXT("Source"), Info.Source,
						FGameplayTagSource::GetDefaultName().ToString());
#endif  // WITH_EDITORONLY_DATA
					if (TestEqual(TEXT("NumChildren"), Info.Children.Num(), Children.Num()))
					{
						for (int i = 0; i < Children.Num(); ++i)
						{
							TestEqual(
								*FString::Printf(TEXT("Children[%d]"), i),
								Info.Children[i], Children[i]);
						}
					}
				});
			ExpectNoException();
		});
	});

	Describe(TEXT("AddTag and RemoveTag"), [this]()
	{
		It(TEXT("Can add a new tag"), [this]()
		{
			FString TagName;
			ExceptionHandler->CaptureErrorsIn(
				[this, &TagName]()
				{
					TagName = AddTestTag(TEXT("test"));
				});
			ExpectNoException();
			TestTrue(TEXT("Exists in manager"),
				UGameplayTagsManager::Get().FindTagNode(FName(*TagName)).IsValid());
		});

		It(TEXT("Fails to add empty tag"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn(
				[this]()
				{
					UGameplayTagsToolset::AddTag(FString(), FString(), FString());
				});
			ExpectException();
		});

		It(TEXT("Can remove an existing tag"), [this]()
		{
			FString TagName = AddTestTag(TEXT(""));
			ExceptionHandler->CaptureErrorsIn(
				[this, &TagName]()
				{
					UGameplayTagsToolset::RemoveTag(TagName);
				});
			ExpectNoException();
			TestFalse(TEXT("No longer in manager"),
				UGameplayTagsManager::Get().FindTagNode(FName(*TagName)).IsValid());
		});

		It(TEXT("Fails to remove a non-existent tag"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn(
				[this]()
				{
					UGameplayTagsToolset::RemoveTag(NonExistentTag);
				});
			ExpectExceptionContains(NonExistentTag);
		});
	});

	Describe(TEXT("RenameTag"), [this]()
	{
		It(TEXT("Can rename an existing tag"), [this]()
		{
			FString TagName = AddTestTag(TEXT(""));
			ExceptionHandler->CaptureErrorsIn(
				[this, &TagName]()
				{
					UGameplayTagsToolset::RenameTag(TagName, RenamedTagName);
				});
			ExpectNoException();
			TestTrue(TEXT("New name exists"),
				UGameplayTagsManager::Get().FindTagNode(FName(*RenamedTagName)).IsValid());
		});

		It(TEXT("Fails when source tag name does not exist"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn(
				[this]()
				{
					UGameplayTagsToolset::RenameTag(NonExistentTag, RenamedTagName);
				});
			ExpectExceptionContains(NonExistentTag);
		});

		It(TEXT("Fails with an empty source tag name"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn(
				[this]()
				{
					UGameplayTagsToolset::RenameTag(FString(), RenamedTagName);
				});
			ExpectException();
		});

		It(TEXT("Fails with an empty target tag name"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn(
				[this]()
				{
					UGameplayTagsToolset::RenameTag(TestTagName, FString());
				});
			ExpectException();
		});
	});
}

#endif  // WITH_DEV_AUTOMATION_TESTS
