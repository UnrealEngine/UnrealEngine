// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/UnrealString.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Entity.h"
#include "HAL/IConsoleManager.h"
#include "IVerseTagsModule.h"
#include "Math/Transform.h"
#include "Misc/AutomationTest.h"
#include "Misc/Optional.h"
#include "SceneGraph/SceneGraphEditorSubsystem.h"
#include "Tag.h"
#include "TagComponent.h"
#include "TagRegistrationHandler.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Tests/SceneGraphEditorSubsystemTestUtils.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "VerseTagTypeInfo.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::SceneGraphEditorSubsystem::TagTests
{
	static const TCHAR* const ShowEpicInternalTagsCVarName = TEXT("Verse.TagWidget.ShowEpicInternalTags");
	static const TCHAR* const UnknownTag = TEXT("/NotADomain/not_a_tag");

	// The fixture tags come from the VerseTagsTestSuite module, whose tag tree is
	// animal (abstract) > mammal (abstract) > human | horse, and animal > insect (abstract) > butterfly | wasp.
	FString FindTestTagVersePath(const TArray<TSharedRef<FVerseTagNode>>& TagNodes, const FString& ClassName)
	{
		for (const TSharedRef<FVerseTagNode>& TagNode : TagNodes)
		{
			const UClass* TagClass = TagNode->GetCompleteTag().GetInternalType();
			if (TagClass && TagClass->GetName() == ClassName)
			{
				return TagNode->GetTagVersePath().ToString();
			}
			const FString Found = FindTestTagVersePath(TagNode->GetChildTagNodes(), ClassName);
			if (!Found.IsEmpty())
			{
				return Found;
			}
		}
		return FString();
	}

	// Empty when the fixture is not registered, so tests skip rather than fail where it is unavailable.
	FString FindTestTagVersePath(const FString& ClassName)
	{
		UTagRegistrationHandler* TagRegistrationHandler = IVerseTagsModule::Get().GetTagRegistrationHandler();
		return TagRegistrationHandler ? FindTestTagVersePath(TagRegistrationHandler->GetRootTags(), ClassName) : FString();
	}
}

BEGIN_DEFINE_SPEC(
	FSceneGraphEditorSubsystemTagSpec,
	TEXT("AIAssistant.Toolsets.SceneGraph.Tags"),
	UE::SceneGraphEditorSubsystem::Tests::TestFlags)

	TUniquePtr<UE::SceneGraphEditorSubsystem::Tests::FRaisedErrors> RaisedErrors;
	TUniquePtr<UE::SceneGraphEditorSubsystem::Tests::FScopedLevelDirtyFlag> LevelDirtyFlag;
	USceneGraphEditorSubsystem* Subsystem = nullptr;
	TArray<TWeakObjectPtr<UBaseEntity>> ScratchEntities;
	TOptional<bool> PreviousShowEpicInternalTags;

	FString MammalTag;
	FString HumanTag;
	FString ButterflyTag;

	bool HasFixtureTags()
	{
		if (MammalTag.IsEmpty() || HumanTag.IsEmpty() || ButterflyTag.IsEmpty())
		{
			AddWarning(TEXT("Skipped: the VerseTagsTestSuite fixture tags are not registered."));
			return false;
		}
		return true;
	}

	void ExpectNoException()
	{
		TestEqual(TEXT("Error"), *RaisedErrors->GetErrors(), TEXT(""));
		RaisedErrors = MakeUnique<UE::SceneGraphEditorSubsystem::Tests::FRaisedErrors>();
	}

	void ExpectRaise(const FString& ErrorMessage, TFunctionRef<void()> Call)
	{
		AddExpectedMessagePlain(ErrorMessage, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		RaisedErrors->CaptureErrorsIn(Call);
		const FString Raised = RaisedErrors->GetErrors();
		TestTrue(*FString::Printf(TEXT("Error '%s' contains '%s'"), *Raised, *ErrorMessage), Raised.Contains(ErrorMessage));
		RaisedErrors = MakeUnique<UE::SceneGraphEditorSubsystem::Tests::FRaisedErrors>();
	}

	UBaseEntity* CreateScratchEntity()
	{
		FSceneGraphEntityInfo Created;
		RaisedErrors->CaptureErrorsIn([this, &Created]()
		{
			Created = Subsystem->CreateEntity(verse::entity::StaticClass(), FTransform::Identity, TEXT("ToolsetTagTest"));
		});
		ExpectNoException();
		if (Created.Entity)
		{
			ScratchEntities.Add(Created.Entity);
		}
		return Created.Entity;
	}

	TArray<FString> CallTool(TFunctionRef<TArray<FString>()> Tool)
	{
		TArray<FString> Result;
		RaisedErrors->CaptureErrorsIn([&Result, &Tool]() { Result = Tool(); });
		return Result;
	}

	TArray<FString> GetTags(UBaseEntity* Entity)
	{
		return CallTool([this, Entity]() { return Subsystem->GetEntityTags(Entity); });
	}

	bool HasTagData(UBaseEntity* Entity)
	{
		TArray<FSceneGraphEntityComponentInfo> Components;
		RaisedErrors->CaptureErrorsIn([this, Entity, &Components]() { Components = Subsystem->GetComponents(Entity); });
		return Components.ContainsByPredicate([](const FSceneGraphEntityComponentInfo& Component)
		{
			return Component.ComponentClass.Get() == verse::tag_component::StaticClass();
		});
	}

	TArray<UBaseEntity*> ListWithTag(const FString& TagFilter)
	{
		FSceneGraphEntityList Listed;
		RaisedErrors->CaptureErrorsIn([this, &Listed, &TagFilter]()
		{
			Listed = Subsystem->ListEntities(/*RootEntity=*/ nullptr, TEXT("ToolsetTagTest"), /*InstanceOfPrefabFilter=*/ nullptr,
				/*bRecursive=*/ true, /*MaxResults=*/ -1, TagFilter);
		});
		TArray<UBaseEntity*> Entities;
		for (const FSceneGraphEntityInfo& Info : Listed.Entities)
		{
			Entities.Add(Info.Entity);
		}
		return Entities;
	}

	int32 GetUndoQueueLength() const
	{
		return GEditor && GEditor->Trans ? GEditor->Trans->GetQueueLength() : 0;
	}

END_DEFINE_SPEC(FSceneGraphEditorSubsystemTagSpec)

void FSceneGraphEditorSubsystemTagSpec::Define()
{
	using namespace UE::SceneGraphEditorSubsystem::TagTests;

	BeforeAll([this]()
	{
		// The fixture tags may be Epic-internal, which the tag picker hides unless this is set.
		if (IConsoleVariable* ShowEpicInternalTags = IConsoleManager::Get().FindConsoleVariable(ShowEpicInternalTagsCVarName))
		{
			PreviousShowEpicInternalTags = ShowEpicInternalTags->GetBool();
			ShowEpicInternalTags->Set(true, ECVF_SetByCode);
		}

		MammalTag = FindTestTagVersePath(TEXT("verse_tags_test_tag_animal_mammal"));
		HumanTag = FindTestTagVersePath(TEXT("verse_tags_test_tag_animal_mammal_human"));
		ButterflyTag = FindTestTagVersePath(TEXT("verse_tags_test_tag_animal_insect_butterfly"));
	});

	AfterAll([this]()
	{
		IConsoleVariable* ShowEpicInternalTags = IConsoleManager::Get().FindConsoleVariable(ShowEpicInternalTagsCVarName);
		if (ShowEpicInternalTags && PreviousShowEpicInternalTags.IsSet())
		{
			ShowEpicInternalTags->Set(PreviousShowEpicInternalTags.GetValue(), ECVF_SetByCode);
		}
	});

	BeforeEach([this]()
	{
		Subsystem = UE::SceneGraphEditorSubsystem::Tests::GetSubsystem();
		check(Subsystem);
		RaisedErrors = MakeUnique<UE::SceneGraphEditorSubsystem::Tests::FRaisedErrors>();
		LevelDirtyFlag = MakeUnique<UE::SceneGraphEditorSubsystem::Tests::FScopedLevelDirtyFlag>();
	});

	AfterEach([this]()
	{
		for (const TWeakObjectPtr<UBaseEntity>& ScratchEntity : ScratchEntities)
		{
			if (UBaseEntity* Entity = ScratchEntity.Get())
			{
				RaisedErrors->CaptureErrorsIn([this, Entity]() { Subsystem->DeleteEntity(Entity); });
			}
		}
		ScratchEntities.Reset();
		LevelDirtyFlag.Reset();
		ExpectNoException();
	});

	Describe(TEXT("GetEntityTags"), [this]()
	{
		It(TEXT("returns no tags for an entity without tag data"), [this]()
		{
			UBaseEntity* Entity = CreateScratchEntity();
			if (!Entity)
			{
				return;
			}
			TestTrue(TEXT("No tags"), GetTags(Entity).IsEmpty());
			ExpectNoException();
		});

		It(TEXT("raises for a null entity"), [this]()
		{
			ExpectRaise(TEXT("No entity was provided"), [this]() { Subsystem->GetEntityTags(nullptr); });
		});
	});

	Describe(TEXT("AddEntityTags"), [this]()
	{
		It(TEXT("adds the tag data and the tags"), [this]()
		{
			UBaseEntity* Entity = CreateScratchEntity();
			if (!Entity || !HasFixtureTags())
			{
				return;
			}

			const TArray<FString> Tags = CallTool([this, Entity]() { return Subsystem->AddEntityTags(Entity, { HumanTag, ButterflyTag }); });
			ExpectNoException();
			TestEqual(TEXT("Returns both tags"), Tags.Num(), 2);
			TestTrue(TEXT("Has the human tag"), Tags.Contains(HumanTag));
			TestTrue(TEXT("Has the butterfly tag"), Tags.Contains(ButterflyTag));
			TestEqual(TEXT("GetEntityTags agrees"), GetTags(Entity), Tags);
			TestTrue(TEXT("Has tag data"), HasTagData(Entity));
		});

		It(TEXT("skips a tag already held, without a transaction"), [this]()
		{
			UBaseEntity* Entity = CreateScratchEntity();
			if (!Entity || !HasFixtureTags())
			{
				return;
			}

			CallTool([this, Entity]() { return Subsystem->AddEntityTags(Entity, { HumanTag }); });
			const int32 QueueLength = GetUndoQueueLength();
			const TArray<FString> Tags = CallTool([this, Entity]() { return Subsystem->AddEntityTags(Entity, { HumanTag, HumanTag }); });
			ExpectNoException();
			TestEqual(TEXT("Stored once"), Tags, TArray<FString>{ HumanTag });
			TestEqual(TEXT("No transaction"), GetUndoQueueLength(), QueueLength);
		});

		It(TEXT("is undone in one step"), [this]()
		{
			UBaseEntity* Entity = CreateScratchEntity();
			if (!Entity || !HasFixtureTags())
			{
				return;
			}

			const int32 QueueLength = GetUndoQueueLength();
			CallTool([this, Entity]() { return Subsystem->AddEntityTags(Entity, { HumanTag, ButterflyTag }); });
			ExpectNoException();
			TestEqual(TEXT("One transaction"), GetUndoQueueLength(), QueueLength + 1);

			GEditor->UndoTransaction();
			TestTrue(TEXT("No tags after undo"), GetTags(Entity).IsEmpty());
			TestFalse(TEXT("No tag data after undo"), HasTagData(Entity));
			ExpectNoException();
		});

		It(TEXT("raises for an abstract tag"), [this]()
		{
			UBaseEntity* Entity = CreateScratchEntity();
			if (!Entity || !HasFixtureTags())
			{
				return;
			}
			ExpectRaise(TEXT("is abstract"), [this, Entity]() { Subsystem->AddEntityTags(Entity, { MammalTag }); });
		});

		It(TEXT("raises for an unknown tag and leaves the entity untouched"), [this]()
		{
			UBaseEntity* Entity = CreateScratchEntity();
			if (!Entity || !HasFixtureTags())
			{
				return;
			}
			ExpectRaise(TEXT("is not a Verse tag available"), [this, Entity]()
			{
				Subsystem->AddEntityTags(Entity, { HumanTag, UnknownTag });
			});
			TestTrue(TEXT("No tags"), GetTags(Entity).IsEmpty());
			TestFalse(TEXT("No tag data"), HasTagData(Entity));
			ExpectNoException();
		});

		It(TEXT("raises for an empty tag list"), [this]()
		{
			UBaseEntity* Entity = CreateScratchEntity();
			if (!Entity)
			{
				return;
			}
			ExpectRaise(TEXT("Tags must not be empty"), [this, Entity]() { Subsystem->AddEntityTags(Entity, {}); });
		});

		It(TEXT("raises for a null entity"), [this]()
		{
			ExpectRaise(TEXT("No entity was provided"), [this]() { Subsystem->AddEntityTags(nullptr, { HumanTag }); });
		});
	});

	Describe(TEXT("RemoveEntityTags"), [this]()
	{
		It(TEXT("removes tags and keeps the tag data"), [this]()
		{
			UBaseEntity* Entity = CreateScratchEntity();
			if (!Entity || !HasFixtureTags())
			{
				return;
			}

			CallTool([this, Entity]() { return Subsystem->AddEntityTags(Entity, { HumanTag, ButterflyTag }); });
			const TArray<FString> AfterFirst = CallTool([this, Entity]() { return Subsystem->RemoveEntityTags(Entity, { HumanTag }); });
			const TArray<FString> AfterLast = CallTool([this, Entity]() { return Subsystem->RemoveEntityTags(Entity, { ButterflyTag }); });
			ExpectNoException();
			TestEqual(TEXT("Leaves the other tag"), AfterFirst, TArray<FString>{ ButterflyTag });
			TestTrue(TEXT("Removes the last tag"), AfterLast.IsEmpty());
			TestTrue(TEXT("Keeps the tag data"), HasTagData(Entity));
		});

		It(TEXT("raises for a tag the entity does not have and leaves its tags untouched"), [this]()
		{
			UBaseEntity* Entity = CreateScratchEntity();
			if (!Entity || !HasFixtureTags())
			{
				return;
			}

			CallTool([this, Entity]() { return Subsystem->AddEntityTags(Entity, { HumanTag }); });
			ExpectRaise(TEXT("does not have the Verse tag"), [this, Entity]()
			{
				Subsystem->RemoveEntityTags(Entity, { HumanTag, ButterflyTag });
			});
			TestEqual(TEXT("Tags untouched"), GetTags(Entity), TArray<FString>{ HumanTag });
			ExpectNoException();
		});

		It(TEXT("raises for an abstract tag held only through a descendant"), [this]()
		{
			UBaseEntity* Entity = CreateScratchEntity();
			if (!Entity || !HasFixtureTags())
			{
				return;
			}

			CallTool([this, Entity]() { return Subsystem->AddEntityTags(Entity, { HumanTag }); });
			ExpectRaise(TEXT("only has it through its descendant tags"), [this, Entity]() { Subsystem->RemoveEntityTags(Entity, { MammalTag }); });
		});

		It(TEXT("raises for an empty tag list"), [this]()
		{
			UBaseEntity* Entity = CreateScratchEntity();
			if (!Entity)
			{
				return;
			}
			ExpectRaise(TEXT("Tags must not be empty"), [this, Entity]() { Subsystem->RemoveEntityTags(Entity, {}); });
		});

		It(TEXT("raises for a null entity"), [this]()
		{
			ExpectRaise(TEXT("No entity was provided"), [this]() { Subsystem->RemoveEntityTags(nullptr, { HumanTag }); });
		});
	});

	Describe(TEXT("ListEntities TagFilter"), [this]()
	{
		It(TEXT("lists entities with the tag or one of its descendants"), [this]()
		{
			UBaseEntity* Tagged = CreateScratchEntity();
			UBaseEntity* Untagged = CreateScratchEntity();
			if (!Tagged || !Untagged || !HasFixtureTags())
			{
				return;
			}

			CallTool([this, Tagged]() { return Subsystem->AddEntityTags(Tagged, { HumanTag }); });
			const TArray<UBaseEntity*> ByTag = ListWithTag(HumanTag);
			const TArray<UBaseEntity*> ByAncestor = ListWithTag(MammalTag);
			const TArray<UBaseEntity*> ByOther = ListWithTag(ButterflyTag);
			ExpectNoException();
			TestTrue(TEXT("Tag matches"), ByTag.Contains(Tagged) && !ByTag.Contains(Untagged));
			TestTrue(TEXT("Ancestor tag matches"), ByAncestor.Contains(Tagged) && !ByAncestor.Contains(Untagged));
			TestFalse(TEXT("Other tag does not match"), ByOther.Contains(Tagged));
		});

		It(TEXT("raises for an unknown tag"), [this]()
		{
			if (!HasFixtureTags())
			{
				return;
			}
			ExpectRaise(TEXT("is not a Verse tag available"), [this]()
			{
				Subsystem->ListEntities(/*RootEntity=*/ nullptr, TEXT(""), /*InstanceOfPrefabFilter=*/ nullptr,
					/*bRecursive=*/ true, /*MaxResults=*/ -1, UnknownTag);
			});
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
