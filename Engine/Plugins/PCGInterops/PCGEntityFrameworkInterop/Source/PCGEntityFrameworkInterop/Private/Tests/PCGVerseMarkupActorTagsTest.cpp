// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Helpers/PCGTagHelpers.h"

#include "Tag.h"
#include "VerseTagMarkupComponent.h"
#include "VerseTagTypeInfo.h"
#include "VerseTagTypeInfoContainer.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGVerseMarkupActorTagsTest, "Plugins.PCG.SceneGraph.VerseMarkupActorTags", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPCGVerseMarkupActorTagsTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<AActor> Actor(NewObject<AActor>());
	const FName NativeTag("NativeTag");
	Actor->Tags.Add(NativeTag);

	UVerseTagMarkupComponent* Markup = NewObject<UVerseTagMarkupComponent>(Actor.Get());
	Actor->AddOwnedComponent(Markup);

	// Authored tags are an editor property with no public setter.
	const FStructProperty* TagsProperty = FindFProperty<FStructProperty>(UVerseTagMarkupComponent::StaticClass(), FName("InternalTags"));
	UTEST_NOT_NULL("Markup tags property", TagsProperty);
	FVerseTagTypeInfoContainer* AuthoredTags = TagsProperty->ContainerPtrToValuePtr<FVerseTagTypeInfoContainer>(Markup);
	UTEST_NOT_NULL("Markup tags", AuthoredTags);

	UTEST_TRUE("Empty markup adds no tag", PCG::GetActorTags(Actor.Get()) == Actor->Tags);
	AuthoredTags->AddTag(FVerseTagTypeInfo());
	UTEST_TRUE("Invalid markup tags are skipped", PCG::GetActorTags(Actor.Get()) == Actor->Tags);

	const FVerseTagTypeInfo TagType(UVerseTagBase::StaticClass());
	UTEST_TRUE("Valid tag type", TagType.IsValid());
	const FName VerseTag = UVerseTagBase::StaticClass()->GetFName();
	AuthoredTags->AddTag(TagType);

	const TArray<FName> Tags = PCG::GetActorTags(Actor.Get());
	UTEST_TRUE("Native tags are kept", Tags.Contains(NativeTag));
	UTEST_TRUE("Markup tags are added", Tags.Contains(VerseTag));
	UTEST_FALSE("Markup tags are not written to the actor", Actor->Tags.Contains(VerseTag));

	Actor->Tags.Add(VerseTag);
	UTEST_EQUAL("Tags on both the actor and its markup are not duplicated", PCG::GetActorTags(Actor.Get()).Num(), 2);
	Actor->Tags.Remove(VerseTag);

	AuthoredTags->Reset();
	UTEST_FALSE("Removed markup tags are dropped", PCG::GetActorTags(Actor.Get()).Contains(VerseTag));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
