// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTagsEditorSubsystem.h"

#include "AsyncFunctionResultEditor/TransactionBufferOverride.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "Containers/VersePath.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Editor/Transactor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "IVerseTagsModule.h"
#include "Misc/AutomationTest.h"
#include "Tag.h"
#include "TagRegistrationHandler.h"
#include "Templates/SharedPointer.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "VerseTagMarkupComponent.h"
#include "VerseTagPickerUtils.h"
#include "VerseTagTypeInfo.h"
#include "VerseTagTypeInfoContainer.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace VerseTagsEditorSubsystemTests
{
	constexpr EAutomationTestFlags TestFlags =
		EAutomationTestFlags::EditorContext |
		EAutomationTestFlags::ProductFilter;

	static const TCHAR* const ShowEpicInternalTagsCVarName = TEXT("Verse.TagWidget.ShowEpicInternalTags");

	UVerseTagsEditorSubsystem& Subsystem()
	{
		return *GEditor->GetEditorSubsystem<UVerseTagsEditorSubsystem>();
	}

	// Adds a component whose tags are written directly, which can produce what the tools never do: a second
	// component, an abstract tag, or a tag next to its ancestor.
	UVerseTagMarkupComponent* AddAuthoredMarkupComponent(AActor& Actor, const TArray<FString>& VersePaths)
	{
		UTagRegistrationHandler* TagRegistrationHandler = IVerseTagsModule::Get().GetTagRegistrationHandler();
		FStructProperty* TagsProperty =
			FindFProperty<FStructProperty>(UVerseTagMarkupComponent::StaticClass(), TEXT("InternalTags"));
		if (!TagRegistrationHandler || !TagsProperty)
		{
			return nullptr;
		}
		FVerseTagTypeInfoContainer Tags;
		for (const FString& VersePath : VersePaths)
		{
			const TSharedPtr<FVerseTagNode> TagNode =
				UE::VerseTagsEditor::FindTagNodeByVersePath(TagRegistrationHandler->GetRootTags(), VersePath);
			if (!TagNode)
			{
				return nullptr;
			}
			Tags.AddTag(TagNode->GetCompleteTag());
		}

		UVerseTagMarkupComponent* MarkupComponent = NewObject<UVerseTagMarkupComponent>(&Actor, NAME_None, RF_Transactional);
		MarkupComponent->CreationMethod = EComponentCreationMethod::Instance;
		Actor.AddInstanceComponent(MarkupComponent);
		MarkupComponent->RegisterComponent();
		*TagsProperty->ContainerPtrToValuePtr<FVerseTagTypeInfoContainer>(MarkupComponent) = Tags;
		return MarkupComponent;
	}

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

	// Empty when the fixture tag is not registered or the tag picker's filter hides it here, so tests skip rather
	// than fail where the fixture is unavailable.
	FString FindTestTagVersePath(const FString& ClassName)
	{
		UTagRegistrationHandler* TagRegistrationHandler = IVerseTagsModule::Get().GetTagRegistrationHandler();
		if (!TagRegistrationHandler)
		{
			return FString();
		}
		const FString VersePath = FindTestTagVersePath(TagRegistrationHandler->GetRootTags(), ClassName);
		const bool bIsListed = VerseTagsEditorSubsystemTests::Subsystem().ListTags(FString()).ContainsByPredicate(
			[&VersePath](const FVerseTagInfo& TagInfo)
			{
				return TagInfo.VersePath == VersePath;
			});
		return bIsListed ? VersePath : FString();
	}
}

BEGIN_DEFINE_SPEC(FVerseTagsEditorSubsystemSpec, "VerseTags.EditorSubsystem", VerseTagsEditorSubsystemTests::TestFlags)

	UWorld* TestWorld = nullptr;
	TArray<TStrongObjectPtr<AActor>> SpawnedActors;
	TWeakObjectPtr<UPackage> EditorLevelPackage;
	bool bEditorLevelPackageWasDirty = false;
	TUniquePtr<FScopedScriptExceptionCapture> ExceptionHandler;
	// Keeps the tools' undo entries, which reference actors of the destroyed test world, out of the editor's history.
	// The override holds a transaction open on the buffer until it is destroyed.
	TStrongObjectPtr<UTransBuffer> UndoBuffer;
	TUniquePtr<UE::AsyncFunctionResult::FTransactionBufferOverride> UndoBufferOverride;
	TOptional<bool> PreviousShowEpicInternalTags;

	FString MammalTag;
	FString HumanTag;
	FString HorseTag;
	FString ButterflyTag;

	AActor* SpawnTestActor()
	{
		AActor* Actor = TestWorld->SpawnActor<AActor>();
		SpawnedActors.Emplace(Actor);
		return Actor;
	}

	// FindActorsWithTags searches the editor level, so its fixtures are transient actors there; the level's dirty flag is
	// restored after each test.
	AActor* SpawnEditorLevelActor()
	{
		UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (!EditorWorld)
		{
			return nullptr;
		}
		if (!EditorLevelPackage.IsValid())
		{
			EditorLevelPackage = EditorWorld->PersistentLevel->GetOutermost();
			bEditorLevelPackageWasDirty = EditorLevelPackage->IsDirty();
		}
		FActorSpawnParameters SpawnParameters;
		SpawnParameters.ObjectFlags |= RF_Transient;
		AActor* Actor = EditorWorld->SpawnActor<AActor>(SpawnParameters);
		SpawnedActors.Emplace(Actor);
		return Actor;
	}

	void RestartUndoCapture()
	{
		UndoBufferOverride.Reset();
		UndoBufferOverride = MakeUnique<UE::AsyncFunctionResult::FTransactionBufferOverride>(UndoBuffer.Get());
	}

	bool HasFixtureTags() const
	{
		return !MammalTag.IsEmpty() && !HumanTag.IsEmpty() && !HorseTag.IsEmpty() && !ButterflyTag.IsEmpty();
	}

	void TestNoException()
	{
		TestEqual(TEXT("No exception was raised"), ExceptionHandler->GetCapturedMessage(), FString());
	}

	void TestExceptionContains(const TCHAR* Expected)
	{
		const FString Exception = ExceptionHandler->GetCapturedMessage();
		TestTrue(FString::Printf(TEXT("Exception '%s' contains '%s'"), *Exception, Expected),
			Exception.Contains(Expected));
	}

END_DEFINE_SPEC(FVerseTagsEditorSubsystemSpec)

void FVerseTagsEditorSubsystemSpec::Define()
{
	BeforeAll([this]()
	{
		TestWorld = UWorld::CreateWorld(EWorldType::Inactive, /*bInformEngineOfWorld=*/ false);

		// The fixture tags may be Epic-internal, which the tag picker hides unless this is set.
		if (IConsoleVariable* ShowEpicInternalTags =
			IConsoleManager::Get().FindConsoleVariable(VerseTagsEditorSubsystemTests::ShowEpicInternalTagsCVarName))
		{
			PreviousShowEpicInternalTags = ShowEpicInternalTags->GetBool();
			ShowEpicInternalTags->Set(true, ECVF_SetByCode);
		}

		MammalTag = VerseTagsEditorSubsystemTests::FindTestTagVersePath(TEXT("verse_tags_test_tag_animal_mammal"));
		HumanTag = VerseTagsEditorSubsystemTests::FindTestTagVersePath(TEXT("verse_tags_test_tag_animal_mammal_human"));
		HorseTag = VerseTagsEditorSubsystemTests::FindTestTagVersePath(TEXT("verse_tags_test_tag_animal_mammal_horse"));
		ButterflyTag = VerseTagsEditorSubsystemTests::FindTestTagVersePath(TEXT("verse_tags_test_tag_animal_insect_butterfly"));
	});

	AfterAll([this]()
	{
		if (PreviousShowEpicInternalTags.IsSet())
		{
			if (IConsoleVariable* ShowEpicInternalTags =
				IConsoleManager::Get().FindConsoleVariable(VerseTagsEditorSubsystemTests::ShowEpicInternalTagsCVarName))
			{
				ShowEpicInternalTags->Set(PreviousShowEpicInternalTags.GetValue(), ECVF_SetByCode);
			}
		}
		if (TestWorld)
		{
			TestWorld->DestroyWorld(/*bInformEngineOfWorld=*/ false);
			TestWorld = nullptr;
		}
	});

	BeforeEach([this]()
	{
		ExceptionHandler = MakeUnique<FScopedScriptExceptionCapture>();
		UndoBuffer.Reset(NewObject<UTransBuffer>(GetTransientPackage()));
		UndoBuffer->Initialize(1 * 1024 * 1024);
		RestartUndoCapture();
		if (!HasFixtureTags())
		{
			AddWarning(TEXT("The VerseTagsTestSuite tags are not available here; the tests that need them are skipped."));
		}
	});

	AfterEach([this]()
	{
		for (const TStrongObjectPtr<AActor>& Actor : SpawnedActors)
		{
			if (Actor.IsValid())
			{
				Actor->Destroy();
			}
		}
		SpawnedActors.Reset();
		if (UPackage* LevelPackage = EditorLevelPackage.Get(); LevelPackage && !bEditorLevelPackageWasDirty)
		{
			LevelPackage->ClearDirtyFlag();
		}
		EditorLevelPackage.Reset();
		UndoBufferOverride.Reset();
		UndoBuffer.Reset();
		ExceptionHandler.Reset();
	});

	Describe(TEXT("ListTags"), [this]()
	{
		It(TEXT("reports each tag's parent and whether it can be added, parents first"), [this]()
		{
			if (!HasFixtureTags())
			{
				return;
			}
			TArray<FVerseTagInfo> TagInfos;
			FScopedScriptExceptionCapture::CallWithinScriptContext([&TagInfos]()
			{
				TagInfos = VerseTagsEditorSubsystemTests::Subsystem().ListTags(FString());
			});
			TestNoException();

			const int32 MammalIndex = TagInfos.IndexOfByPredicate([this](const FVerseTagInfo& TagInfo)
			{
				return TagInfo.VersePath == MammalTag;
			});
			const int32 HumanIndex = TagInfos.IndexOfByPredicate([this](const FVerseTagInfo& TagInfo)
			{
				return TagInfo.VersePath == HumanTag;
			});
			if (!TestTrue(TEXT("Mammal and human are listed"), MammalIndex != INDEX_NONE && HumanIndex != INDEX_NONE))
			{
				return;
			}
			TestTrue(TEXT("Mammal is listed before human"), MammalIndex < HumanIndex);
			TestFalse(TEXT("Abstract mammal cannot be added"), TagInfos[MammalIndex].bCanBeAdded);
			TestTrue(TEXT("Human can be added"), TagInfos[HumanIndex].bCanBeAdded);
			TestEqual(TEXT("Human's parent is mammal"), TagInfos[HumanIndex].ParentVersePath, MammalTag);
			TestFalse(TEXT("Human has a display name"), TagInfos[HumanIndex].DisplayName.IsEmpty());
		});

		It(TEXT("filters by Verse path, ignoring case"), [this]()
		{
			if (!HasFixtureTags())
			{
				return;
			}
			TArray<FVerseTagInfo> TagInfos;
			FScopedScriptExceptionCapture::CallWithinScriptContext([&TagInfos]()
			{
				TagInfos = VerseTagsEditorSubsystemTests::Subsystem().ListTags(TEXT("ANIMAL_MAMMAL_HUMAN"));
			});
			TestNoException();
			TestTrue(TEXT("Human is listed"), TagInfos.ContainsByPredicate([this](const FVerseTagInfo& TagInfo)
			{
				return TagInfo.VersePath == HumanTag;
			}));
			TestFalse(TEXT("Horse is filtered out"), TagInfos.ContainsByPredicate([this](const FVerseTagInfo& TagInfo)
			{
				return TagInfo.VersePath == HorseTag;
			}));
		});
	});

	Describe(TEXT("GetActorTags"), [this]()
	{
		It(TEXT("returns no tags for an actor without a Verse Tag Markup component"), [this]()
		{
			AActor* Actor = SpawnTestActor();
			TArray<FString> Tags;
			FScopedScriptExceptionCapture::CallWithinScriptContext([Actor, &Tags]()
			{
				Tags = VerseTagsEditorSubsystemTests::Subsystem().GetActorTags(Actor);
			});
			TestNoException();
			TestTrue(TEXT("No tags"), Tags.IsEmpty());
		});

		It(TEXT("raises for a null actor"), [this]()
		{
			FScopedScriptExceptionCapture::CallWithinScriptContext([]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().GetActorTags(nullptr);
			});
			TestExceptionContains(TEXT("Actor must not be null"));
		});
	});

	Describe(TEXT("FindActorsWithTags"), [this]()
	{
		It(TEXT("matches a tag through its descendants"), [this]()
		{
			if (!HasFixtureTags())
			{
				return;
			}
			AActor* Human = SpawnEditorLevelActor();
			AActor* Butterfly = SpawnEditorLevelActor();
			if (!TestTrue(TEXT("The editor level is open"), Human && Butterfly))
			{
				return;
			}
			TArray<AActor*> Found;
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, Human, Butterfly, &Found]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(Human, { HumanTag });
				VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(Butterfly, { ButterflyTag });
				Found = VerseTagsEditorSubsystemTests::Subsystem().FindActorsWithTags({ MammalTag }, /*bMatchAll=*/ false);
			});
			TestNoException();
			TestTrue(TEXT("The human matches mammal"), Found.Contains(Human));
			TestFalse(TEXT("The butterfly does not"), Found.Contains(Butterfly));
		});

		It(TEXT("matches any or all of the tags"), [this]()
		{
			if (!HasFixtureTags())
			{
				return;
			}
			AActor* HumanOnly = SpawnEditorLevelActor();
			AActor* Both = SpawnEditorLevelActor();
			if (!TestTrue(TEXT("The editor level is open"), HumanOnly && Both))
			{
				return;
			}
			TArray<AActor*> FoundAny;
			TArray<AActor*> FoundAll;
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, HumanOnly, Both, &FoundAny, &FoundAll]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(HumanOnly, { HumanTag });
				VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(Both, { HumanTag, ButterflyTag });
				FoundAny = VerseTagsEditorSubsystemTests::Subsystem().FindActorsWithTags({ HumanTag, ButterflyTag }, /*bMatchAll=*/ false);
				FoundAll = VerseTagsEditorSubsystemTests::Subsystem().FindActorsWithTags({ HumanTag, ButterflyTag }, /*bMatchAll=*/ true);
			});
			TestNoException();
			TestTrue(TEXT("Any: both actors match"), FoundAny.Contains(HumanOnly) && FoundAny.Contains(Both));
			TestTrue(TEXT("All: only the actor with both tags matches"), FoundAll.Contains(Both) && !FoundAll.Contains(HumanOnly));
		});

		It(TEXT("ignores actors outside the editor level and sorts by label"), [this]()
		{
			if (!HasFixtureTags())
			{
				return;
			}
			AActor* OtherWorldActor = SpawnTestActor();
			AActor* Second = SpawnEditorLevelActor();
			AActor* First = SpawnEditorLevelActor();
			if (!TestTrue(TEXT("The editor level is open"), First && Second))
			{
				return;
			}
			First->SetActorLabel(TEXT("VerseTagsEditorSubsystemTest_A"));
			Second->SetActorLabel(TEXT("VerseTagsEditorSubsystemTest_B"));
			TArray<AActor*> Found;
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, OtherWorldActor, First, Second, &Found]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(OtherWorldActor, { HumanTag });
				VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(Second, { HumanTag });
				VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(First, { HumanTag });
				Found = VerseTagsEditorSubsystemTests::Subsystem().FindActorsWithTags({ HumanTag }, /*bMatchAll=*/ false);
			});
			TestNoException();
			TestFalse(TEXT("The test world's actor is not found"), Found.Contains(OtherWorldActor));
			const int32 FirstIndex = Found.IndexOfByKey(First);
			const int32 SecondIndex = Found.IndexOfByKey(Second);
			TestTrue(TEXT("Both editor-level actors are found, sorted by label"),
				FirstIndex != INDEX_NONE && SecondIndex != INDEX_NONE && FirstIndex < SecondIndex);
		});

		It(TEXT("raises for an unknown tag"), [this]()
		{
			if (!HasFixtureTags())
			{
				return;
			}
			FScopedScriptExceptionCapture::CallWithinScriptContext([]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().FindActorsWithTags({ TEXT("/NotADomain/not_a_tag") }, /*bMatchAll=*/ false);
			});
			TestExceptionContains(TEXT("is not a Verse tag available in the current level"));
		});

		It(TEXT("raises for an empty tag list"), [this]()
		{
			FScopedScriptExceptionCapture::CallWithinScriptContext([]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().FindActorsWithTags({}, /*bMatchAll=*/ false);
			});
			TestExceptionContains(TEXT("Tags must not be empty"));
		});
	});

	Describe(TEXT("AddActorTags"), [this]()
	{
		It(TEXT("adds the component and the tags, keeping siblings"), [this]()
		{
			if (!HasFixtureTags())
			{
				return;
			}
			AActor* Actor = SpawnTestActor();
			TArray<FString> Tags;
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, Actor, &Tags]()
			{
				Tags = VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(Actor, { HumanTag, HorseTag });
			});
			TestNoException();
			TestNotNull(TEXT("The actor has a Verse Tag Markup component"),
				Actor->FindComponentByClass<UVerseTagMarkupComponent>());
			TestEqual(TEXT("Returned tags"), Tags, TArray<FString>{ HumanTag, HorseTag });
			TestEqual(TEXT("GetActorTags agrees"), VerseTagsEditorSubsystemTests::Subsystem().GetActorTags(Actor), Tags);
		});

		It(TEXT("skips a tag the actor already has"), [this]()
		{
			if (!HasFixtureTags())
			{
				return;
			}
			AActor* Actor = SpawnTestActor();
			TArray<FString> Tags;
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, Actor, &Tags]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(Actor, { HumanTag });
				Tags = VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(Actor, { HumanTag, HumanTag });
			});
			TestNoException();
			TestEqual(TEXT("Human is stored once"), Tags, TArray<FString>{ HumanTag });
		});

		It(TEXT("raises for an unknown tag and leaves the actor untouched"), [this]()
		{
			if (!HasFixtureTags())
			{
				return;
			}
			AActor* Actor = SpawnTestActor();
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, Actor]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(Actor, { HumanTag, TEXT("/NotADomain/not_a_tag") });
			});
			TestExceptionContains(TEXT("is not a Verse tag available"));
			TestNull(TEXT("No component was added"), Actor->FindComponentByClass<UVerseTagMarkupComponent>());
		});

		It(TEXT("raises for an abstract tag"), [this]()
		{
			if (!HasFixtureTags())
			{
				return;
			}
			AActor* Actor = SpawnTestActor();
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, Actor]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(Actor, { MammalTag });
			});
			TestExceptionContains(TEXT("is abstract"));
		});

		It(TEXT("raises for an empty tag list"), [this]()
		{
			AActor* Actor = SpawnTestActor();
			FScopedScriptExceptionCapture::CallWithinScriptContext([Actor]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(Actor, {});
			});
			TestExceptionContains(TEXT("Tags must not be empty"));
		});

		It(TEXT("raises for a null actor"), [this]()
		{
			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(nullptr, { HumanTag });
			});
			TestExceptionContains(TEXT("Actor must not be null"));
		});

		It(TEXT("leaves the actor and the undo history untouched when there is nothing to add"), [this]()
		{
			if (!HasFixtureTags())
			{
				return;
			}
			AActor* Actor = SpawnTestActor();
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, Actor]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(Actor, { HumanTag });
			});
			RestartUndoCapture();
			TArray<FString> Tags;
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, Actor, &Tags]()
			{
				Tags = VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(Actor, { HumanTag });
			});
			TestNoException();
			TestEqual(TEXT("Returned tags"), Tags, TArray<FString>{ HumanTag });
			const FTransaction* CaptureTransaction = UndoBuffer->GetTransaction(UndoBuffer->GetQueueLength() - 1);
			if (TestNotNull(TEXT("The capture transaction is open"), CaptureTransaction))
			{
				TestEqual(TEXT("Nothing was modified"), CaptureTransaction->GetRecordCount(), 0);
			}
		});

		It(TEXT("raises for a class default actor"), [this]()
		{
			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(GetMutableDefault<AActor>(), { HumanTag });
			});
			TestExceptionContains(TEXT("is not an actor placed in an editor level"));
		});

		It(TEXT("raises for an actor in a game world"), [this]()
		{
			UWorld* GameWorld = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/ false);
			AActor* Actor = GameWorld->SpawnActor<AActor>();
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, Actor]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(Actor, { HumanTag });
			});
			TestExceptionContains(TEXT("is not an actor placed in an editor level"));
			GameWorld->DestroyWorld(/*bInformEngineOfWorld=*/ false);
		});

		It(TEXT("replaces the ancestors of an added tag"), [this]()
		{
			if (!HasFixtureTags())
			{
				return;
			}
			AActor* Actor = SpawnTestActor();
			TArray<FString> Tags;
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, Actor, &Tags]()
			{
				if (VerseTagsEditorSubsystemTests::AddAuthoredMarkupComponent(*Actor, { MammalTag }))
				{
					Tags = VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(Actor, { HumanTag });
				}
			});
			TestNoException();
			TestEqual(TEXT("Human replaced mammal"), Tags, TArray<FString>{ HumanTag });
		});

		It(TEXT("reuses the actor's component"), [this]()
		{
			if (!HasFixtureTags())
			{
				return;
			}
			AActor* Actor = SpawnTestActor();
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, Actor]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(Actor, { HumanTag });
				VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(Actor, { HorseTag });
			});
			TestNoException();
			TArray<UVerseTagMarkupComponent*> MarkupComponents;
			Actor->GetComponents(MarkupComponents);
			TestEqual(TEXT("One Verse Tag Markup component"), MarkupComponents.Num(), 1);
		});

		It(TEXT("can be undone"), [this]()
		{
			if (!HasFixtureTags())
			{
				return;
			}
			AActor* Actor = SpawnTestActor();
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, Actor]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(Actor, { HumanTag });
			});
			TestNoException();
			UndoBufferOverride.Reset();
			TestTrue(TEXT("The edit was recorded"), UndoBuffer->Undo());
			TestTrue(TEXT("The tag is gone after undo"), VerseTagsEditorSubsystemTests::Subsystem().GetActorTags(Actor).IsEmpty());
		});
	});

	Describe(TEXT("RemoveActorTags"), [this]()
	{
		It(TEXT("reads and edits every Verse Tag Markup component"), [this]()
		{
			if (!HasFixtureTags())
			{
				return;
			}
			AActor* Actor = SpawnTestActor();
			TArray<FString> Tags;
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, Actor, &Tags]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(Actor, { HumanTag });
				if (VerseTagsEditorSubsystemTests::AddAuthoredMarkupComponent(*Actor, { ButterflyTag }))
				{
					Tags = VerseTagsEditorSubsystemTests::Subsystem().GetActorTags(Actor);
				}
			});
			TestNoException();
			TestTrue(TEXT("GetActorTags combines both components"),
				Tags.Num() == 2 && Tags.Contains(HumanTag) && Tags.Contains(ButterflyTag));

			FScopedScriptExceptionCapture::CallWithinScriptContext([this, Actor, &Tags]()
			{
				Tags = VerseTagsEditorSubsystemTests::Subsystem().RemoveActorTags(Actor, { ButterflyTag });
			});
			TestNoException();
			TestEqual(TEXT("The second component's tag is removed"), Tags, TArray<FString>{ HumanTag });
		});

		It(TEXT("removes an abstract tag the actor holds itself"), [this]()
		{
			if (!HasFixtureTags())
			{
				return;
			}
			AActor* Actor = SpawnTestActor();
			TArray<FString> Tags = { MammalTag };
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, Actor, &Tags]()
			{
				if (VerseTagsEditorSubsystemTests::AddAuthoredMarkupComponent(*Actor, { MammalTag }))
				{
					Tags = VerseTagsEditorSubsystemTests::Subsystem().RemoveActorTags(Actor, { MammalTag });
				}
			});
			TestNoException();
			TestTrue(TEXT("Mammal is gone"), Tags.IsEmpty());
		});

		It(TEXT("removes the descendants of a removed tag"), [this]()
		{
			if (!HasFixtureTags())
			{
				return;
			}
			AActor* Actor = SpawnTestActor();
			TArray<FString> Tags = { MammalTag };
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, Actor, &Tags]()
			{
				if (VerseTagsEditorSubsystemTests::AddAuthoredMarkupComponent(*Actor, { MammalTag, HumanTag }))
				{
					Tags = VerseTagsEditorSubsystemTests::Subsystem().RemoveActorTags(Actor, { MammalTag });
				}
			});
			TestNoException();
			TestTrue(TEXT("Mammal and human are gone"), Tags.IsEmpty());
		});

		It(TEXT("removes a tag from every component"), [this]()
		{
			if (!HasFixtureTags())
			{
				return;
			}
			AActor* Actor = SpawnTestActor();
			TArray<FString> Tags = { HumanTag };
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, Actor, &Tags]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(Actor, { HumanTag });
				if (VerseTagsEditorSubsystemTests::AddAuthoredMarkupComponent(*Actor, { HumanTag }))
				{
					Tags = VerseTagsEditorSubsystemTests::Subsystem().RemoveActorTags(Actor, { HumanTag });
				}
			});
			TestNoException();
			TestTrue(TEXT("Human is gone from both components"), Tags.IsEmpty());
		});

		It(TEXT("can be undone"), [this]()
		{
			if (!HasFixtureTags())
			{
				return;
			}
			AActor* Actor = SpawnTestActor();
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, Actor]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(Actor, { HumanTag });
			});
			RestartUndoCapture();
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, Actor]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().RemoveActorTags(Actor, { HumanTag });
			});
			TestNoException();
			UndoBufferOverride.Reset();
			TestTrue(TEXT("The edit was recorded"), UndoBuffer->Undo());
			TestEqual(TEXT("The tag is back after undo"), VerseTagsEditorSubsystemTests::Subsystem().GetActorTags(Actor), TArray<FString>{ HumanTag });
		});

		It(TEXT("raises for an empty tag list"), [this]()
		{
			AActor* Actor = SpawnTestActor();
			FScopedScriptExceptionCapture::CallWithinScriptContext([Actor]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().RemoveActorTags(Actor, {});
			});
			TestExceptionContains(TEXT("Tags must not be empty"));
		});

		It(TEXT("raises for a null actor"), [this]()
		{
			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().RemoveActorTags(nullptr, { HumanTag });
			});
			TestExceptionContains(TEXT("Actor must not be null"));
		});

		It(TEXT("raises for a class default actor"), [this]()
		{
			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().RemoveActorTags(GetMutableDefault<AActor>(), { HumanTag });
			});
			TestExceptionContains(TEXT("is not an actor placed in an editor level"));
		});

		It(TEXT("removes a tag, leaving the others"), [this]()
		{
			if (!HasFixtureTags())
			{
				return;
			}
			AActor* Actor = SpawnTestActor();
			TArray<FString> Tags;
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, Actor, &Tags]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(Actor, { HumanTag, ButterflyTag });
				Tags = VerseTagsEditorSubsystemTests::Subsystem().RemoveActorTags(Actor, { HumanTag });
			});
			TestNoException();
			// Mammal is abstract, so removing human does not add it back.
			TestEqual(TEXT("Only butterfly remains"), Tags, TArray<FString>{ ButterflyTag });
		});

		It(TEXT("raises for a tag the actor does not have and leaves its tags untouched"), [this]()
		{
			if (!HasFixtureTags())
			{
				return;
			}
			AActor* Actor = SpawnTestActor();
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, Actor]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(Actor, { HumanTag });
				VerseTagsEditorSubsystemTests::Subsystem().RemoveActorTags(Actor, { HumanTag, HorseTag });
			});
			TestExceptionContains(TEXT("does not have the Verse tag"));
			TestEqual(TEXT("Human is still there"), VerseTagsEditorSubsystemTests::Subsystem().GetActorTags(Actor), TArray<FString>{ HumanTag });
		});

		It(TEXT("raises for an actor without a Verse Tag Markup component"), [this]()
		{
			if (!HasFixtureTags())
			{
				return;
			}
			AActor* Actor = SpawnTestActor();
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, Actor]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().RemoveActorTags(Actor, { HumanTag });
			});
			TestExceptionContains(TEXT("does not have the Verse tag"));
		});

		It(TEXT("raises for an abstract tag"), [this]()
		{
			if (!HasFixtureTags())
			{
				return;
			}
			AActor* Actor = SpawnTestActor();
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, Actor]()
			{
				VerseTagsEditorSubsystemTests::Subsystem().AddActorTags(Actor, { HumanTag });
				VerseTagsEditorSubsystemTests::Subsystem().RemoveActorTags(Actor, { MammalTag });
			});
			TestExceptionContains(TEXT("only has it through its descendant tags"));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
