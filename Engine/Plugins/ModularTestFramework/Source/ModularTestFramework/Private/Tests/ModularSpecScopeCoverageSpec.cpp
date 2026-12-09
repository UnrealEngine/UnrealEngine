// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ModularSpecScopeCoverageSpec.h"

#include "ModularSpecInternal.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ModularSpecScopeCoverageSpec)

#if WITH_TESTS

void UModularSpecScopeCoverage_Spec::Define()
{
	Describe(TEXT("HasRemainingMember"), [this]()
	{
		It(TEXT("waits for nothing when the scope has no members or nothing remains"), [this]()
		{
			TEST_ASSERT_FALSE(TEXT("No members"), UE::MTF::Private::HasRemainingMember({}, { TEXT("Group.First") }));
			TEST_ASSERT_FALSE(TEXT("Nothing remains"), UE::MTF::Private::HasRemainingMember({ TEXT("Group.First") }, {}));
		});

		It(TEXT("waits while any member remains, wherever it sits in either list"), [this]()
		{
			TEST_ASSERT_TRUE(TEXT("Member is not the first remaining path"), UE::MTF::Private::HasRemainingMember({ TEXT("Group.First") }, { TEXT("Other.First"), TEXT("Group.First") }));
			TEST_ASSERT_TRUE(TEXT("Remaining path is not the first member"), UE::MTF::Private::HasRemainingMember({ TEXT("Group.First"), TEXT("Group.Inner.Second") }, { TEXT("Group.Inner.Second") }));
		});

		It(TEXT("judges membership, not the shape of the path"), [this]()
		{
			TEST_ASSERT_FALSE(TEXT("A sibling whose label extends this scope's past a dot is not a member"), UE::MTF::Private::HasRemainingMember({ TEXT("Group.First") }, { TEXT("Group.Extra.Second") }));
			TEST_ASSERT_FALSE(TEXT("A same-label sibling's It is not a member"), UE::MTF::Private::HasRemainingMember({ TEXT("A.X") }, { TEXT("A.Y") }));
			TEST_ASSERT_TRUE(TEXT("A member matches regardless of case, as dispatch does"), UE::MTF::Private::HasRemainingMember({ TEXT("Group.First") }, { TEXT("group.first") }));
		});
	});
}

#endif
