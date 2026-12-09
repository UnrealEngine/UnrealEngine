// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CQTest.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicParameterStore.h"
#include "UObject/Package.h"


namespace UE::Subsonic::Test
{
	namespace TestPrivate
	{
		// Creates a transient USubsonicEventCollection with a single no-op event registered
		// under the provided EventName. Returns null if creation or event registration fails.
		USubsonicEventCollection* CreateCollectionWithEvent(const FName EventName)
		{
			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage());
			if (!Collection)
			{
				return nullptr;
			}

			if (!Collection->GetMutableDefinition().AddEvent(EventName))
			{
				return nullptr;
			}

			return Collection;
		}
	} // namespace TestPrivate

	TEST_CLASS_WITH_FLAGS(SubsonicEventCollectionObjectsTest, "Audio.Subsonic.Engine",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(CreateCollectionWithNoOpEvent)
		{
			USubsonicEventCollection* Collection = TestPrivate::CreateCollectionWithEvent(Core::PlayEventName);
			ASSERT_THAT(IsNotNull(Collection));

			if (Collection)
			{
				ASSERT_THAT(IsTrue(Collection->GetDefinition().ContainsEvent(Core::PlayEventName)));
			}
		}

		TEST_METHOD(CreateExecutorAndFireNoOpEvent)
		{
			USubsonicEventCollection* Collection = TestPrivate::CreateCollectionWithEvent(Core::PlayEventName);
			ASSERT_THAT(IsNotNull(Collection));

			if (Collection)
			{
				USubsonicEventCollectionExecutor* Executor = USubsonicEventCollectionExecutor::Create(
					*GetTransientPackage(), FName("TestExecutor"), *Collection, INDEX_NONE);
				ASSERT_THAT(IsNotNull(Executor));

				if (Executor)
				{
					ASSERT_THAT(IsTrue(Executor->IsValid()));

					if (Executor->IsValid())
					{
						const bool bExecuted = Executor->GetExecutor().ExecuteEvent(Core::PlayEventName, { });
						ASSERT_THAT(IsTrue(bExecuted));
					}
				}
			}
		}
	};
} // namespace UE::Subsonic::Test
