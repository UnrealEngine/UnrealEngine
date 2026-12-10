// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "Misc/LowLevelTestAdapter.h"
#include "VerseTagsTestUtil.h"
#include "Serialization/BufferArchive.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "TagSet.h"
#include "VerseVM/VVMExecutionContext.h"

#include "Simulation.Tags.has_tags.gen.h"
#include "Simulation.Tags.read_tags.gen.h"
#include "Simulation.Tags.write_tags.gen.h"
#include "VerseTags.Tags.gen.h"

#define LOCTEXT_NAMESPACE "VerseTagsTest"

#if WITH_AUTOMATION_WORKER

namespace FVerseTagsTest
{
	// ContainsTag on the generated read_tags wrapper is <decides>, so it needs a failure context.
	static TOptional<EVerseTrue> ReadTagsContainsTag(TInterfaceInstance<verse::read_tags> ReadTags, verse::castable_subtype<verse::tag> TagType)
	{
		return FDecidesContext::Transact([&](FDecidesContext DecidesContext)
			{
				TIfNoRuntimeError<TOptional<EVerseTrue>> Result = ReadTags->ContainsTag(verse::FExecutionContext::GetActiveContext(), DecidesContext, TagType);
				return Result ? *Result : TOptional<EVerseTrue>{};
			});
	}

	static TOptional<FVerseTagKey> WriteTagsAddTag(TInterfaceInstance<verse::write_tags> WriteTags, TNonNullPtr<verse::tag> Tag)
	{
		FVerseTagKey Key;
		if (WriteTags->AddTag(verse::FExecutionContext::GetActiveContext(), Tag, Key) == EVerseNativeCallResult::Valid)
		{
			return Key;
		}
		return {};
	}

	static TOptional<EVerseTrue> WriteTagsRemoveTag(TInterfaceInstance<verse::write_tags> WriteTags, const FVerseTagKey& Key)
	{
		return FDecidesContext::Transact([&](FDecidesContext DecidesContext)
			{
				TIfNoRuntimeError<TOptional<EVerseTrue>> Result = WriteTags->RemoveTag(verse::FExecutionContext::GetActiveContext(), DecidesContext, Key);
				return Result ? *Result : TOptional<EVerseTrue>{};
			});
	}

	// Retiring a class marks it CLASS_NewerVersionExists (see ModularTestDiscovery.cpp), and that flag alone is what
	// turns FVerseTagTypeInfo::IsValid() false while the class object is still alive. Setting it directly is the
	// only practical way to reach that state from a unit test - actually reinstancing needs an editor and a
	// recompile - and matches how RPCDiscoveryFilteringTests.cpp covers the same flag.
	struct FScopedNewerVersionExists
	{
		explicit FScopedNewerVersionExists(UClass* InClass)
			: Class(InClass)
			, OriginalClassFlags(InClass->ClassFlags)
		{
			Class->ClassFlags |= CLASS_NewerVersionExists;
		}

		~FScopedNewerVersionExists()
		{
			Class->ClassFlags = OriginalClassFlags;
		}

		UClass* Class;
		EClassFlags OriginalClassFlags;
	};

	BEGIN_DEFINE_SPEC(FVerseTagsTestFixture, "Verse.Tags", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
		DECLARE_VERSE_TAGS_TEST_VARIABLES();
	END_DEFINE_SPEC(FVerseTagsTestFixture)

	void FVerseTagsTestFixture::Define()
	{
		BeforeEach([this]()
		{
			INITIALIZE_VERSE_TAGS_TEST_VARIABLES();
		});

		AfterEach([this]()
		{
			UNINITIALIZE_VERSE_TAGS_TEST_VARIABLES();
		});

		// Note that these logical operators do not abide by Verse rules, verse tags are not comparable atm.
		// But we store tags in maps and sets etc so we must ensure these operators behave as they should.
		Describe("FVerseTagTypeInfo", [this]()
		{
			Describe("Equality operator", [this]()
			{
				It("Two valid tags.", [this]()
				{
					CHECK_MESSAGE(TEXT("Test that TagSaab is valid"), TagSaab->GetTagTypeInfo().IsValid());
					CHECK_MESSAGE(TEXT("Test that TagDucati is valid"), TagDucati->GetTagTypeInfo().IsValid());

					CHECK_MESSAGE(TEXT("Test that TagSaab equal to itself evaluates to true"), TagSaab->GetTagTypeInfo() == TagSaab->GetTagTypeInfo()); //-V501 
					CHECK_MESSAGE(TEXT("Test that TagDucati equal to itself evaluates to true"), TagDucati->GetTagTypeInfo() == TagDucati->GetTagTypeInfo()); //-V501 
					CHECK_FALSE_MESSAGE(TEXT("Test that TagSaab equal to TagDucati evaluates to false"), TagSaab->GetTagTypeInfo() == TagDucati->GetTagTypeInfo());
				});

				It("One valid and one invalid tag", [this]()
				{
					CHECK_MESSAGE(TEXT("Test that TagSaab is valid"), TagSaab->GetTagTypeInfo().IsValid());
					CHECK_FALSE_MESSAGE(TEXT("Test that InvalidTagTypeInfo is invalid"), InvalidTagTypeInfo.IsValid());

					CHECK_MESSAGE(TEXT("Test that TagSaab equal to itself evaluates to true"), TagSaab->GetTagTypeInfo() == TagSaab->GetTagTypeInfo()); //-V501 
					CHECK_MESSAGE(TEXT("Test that InvalidTagTypeInfo equal to itself evaluates to true"), InvalidTagTypeInfo == InvalidTagTypeInfo); //-V501 
					CHECK_FALSE_MESSAGE(TEXT("Test that TagSaab equal to InvalidTagTypeInfo evaluates to false"), TagSaab->GetTagTypeInfo() == InvalidTagTypeInfo);
				});

				It("Two invalid tags", [this]()
				{
					CHECK_FALSE_MESSAGE(TEXT("Test that InvalidTagTypeInfo is invalid"), InvalidTagTypeInfo.IsValid());
					CHECK_FALSE_MESSAGE(TEXT("Test that OtherInvalidTagTypeInfo is invalid"), OtherInvalidTagTypeInfo.IsValid());

					CHECK_MESSAGE(TEXT("Test that InvalidTagTypeInfo equal to itself evaluates to true"), InvalidTagTypeInfo == InvalidTagTypeInfo); //-V501 
					CHECK_MESSAGE(TEXT("Test that OtherInvalidTagTypeInfo equal to itself evaluates to true"), OtherInvalidTagTypeInfo == OtherInvalidTagTypeInfo); //-V501 
					CHECK_MESSAGE(TEXT("Test that InvalidTagTypeInfo equal to OtherInvalidTagTypeInfo evaluates to true"), InvalidTagTypeInfo == OtherInvalidTagTypeInfo);
				});
			});

			Describe("Inequality operator", [this]()
			{
				It("Two valid tags.", [this]()
				{
					CHECK_MESSAGE(TEXT("Test that TagSaab is valid"), TagSaab->GetTagTypeInfo().IsValid());
					CHECK_MESSAGE(TEXT("Test that TagDucati is valid"), TagDucati->GetTagTypeInfo().IsValid());

					CHECK_FALSE_MESSAGE(TEXT("Test that TagSaab not equal to itself evaluates to false"), TagSaab->GetTagTypeInfo() != TagSaab->GetTagTypeInfo()); //-V501 
					CHECK_FALSE_MESSAGE(TEXT("Test that TagDucati not equal to itself evaluates to false"), TagDucati->GetTagTypeInfo() != TagDucati->GetTagTypeInfo()); //-V501 
					CHECK_MESSAGE(TEXT("Test that TagSaab not equal to TagDucati evaluates to true"), TagSaab->GetTagTypeInfo() != TagDucati->GetTagTypeInfo());
				});

				It("One valid and one invalid tag", [this]()
				{
					CHECK_MESSAGE(TEXT("Test that TagSaab is valid"), TagSaab->GetTagTypeInfo().IsValid());
					CHECK_FALSE_MESSAGE(TEXT("Test that InvalidTagTypeInfo is invalid"), InvalidTagTypeInfo.IsValid());

					CHECK_FALSE_MESSAGE(TEXT("Test that TagSaab not equal to itself evaluates to false"), TagSaab->GetTagTypeInfo() != TagSaab->GetTagTypeInfo()); //-V501 
					CHECK_FALSE_MESSAGE(TEXT("Test that InvalidTagTypeInfo not equal to itself evaluates to false"), InvalidTagTypeInfo != InvalidTagTypeInfo); //-V501 
					CHECK_MESSAGE(TEXT("Test that TagSaab not equal to InvalidTagTypeInfo evaluates to true"), TagSaab->GetTagTypeInfo() != InvalidTagTypeInfo);
				});

				It("Two invalid tags", [this]()
				{
					CHECK_FALSE_MESSAGE(TEXT("Test that InvalidTagTypeInfo is invalid"), InvalidTagTypeInfo.IsValid());
					CHECK_FALSE_MESSAGE(TEXT("Test that OtherInvalidTagTypeInfo is invalid"), OtherInvalidTagTypeInfo.IsValid());

					CHECK_FALSE_MESSAGE(TEXT("Test that InvalidTagTypeInfo not equal to itself evaluates to false"), InvalidTagTypeInfo != InvalidTagTypeInfo); //-V501 
					CHECK_FALSE_MESSAGE(TEXT("Test that OtherInvalidTagTypeInfo not equal to itself evaluates to false"), OtherInvalidTagTypeInfo != OtherInvalidTagTypeInfo); //-V501 
					CHECK_FALSE_MESSAGE(TEXT("Test that InvalidTagTypeInfo not equal to OtherInvalidTagTypeInfo evaluates to false"), InvalidTagTypeInfo != OtherInvalidTagTypeInfo);
				});
			}); 

			Describe("GetTypeHash", [this]()
			{
				It("A valid tag", [this]()
				{
					CHECK_MESSAGE(TEXT("Test that TagSaab is valid"), TagSaab->GetTagTypeInfo().IsValid());
					CHECK_MESSAGE(TEXT("Test that GetTypeHash of TagSaab returns a non zero value"), GetTypeHash(TagSaab->GetTagTypeInfo()) != 0u);
				});

				It("An invalid tag", [this]()
				{
					CHECK_FALSE_MESSAGE(TEXT("Test that InvalidTagTypeInfo is invalid"), InvalidTagTypeInfo.IsValid());
					CHECK_MESSAGE(TEXT("Test that GetTypeHash of InvalidTagTypeInfo returns zero"), GetTypeHash(InvalidTagTypeInfo) == 0u);
				});
			});

			// A reinstanced tag class stops being valid but keeps its identity. If hashing or equality followed
			// validity instead, entries already stored in the tag query registries would become unreachable.
			Describe("A reinstanced tag class", [this]()
			{
				It("Stops being valid", [this]()
				{
					UClass* SaabClass = verse::verse_tags_test_tag_vehicle_car_saab::StaticClass();
					CHECK_MESSAGE(TEXT("Test that the saab tag is valid before reinstancing"), FVerseTagTypeInfo(SaabClass).IsValid());

					const FScopedNewerVersionExists Reinstanced(SaabClass);
					CHECK_FALSE_MESSAGE(TEXT("Test that the saab tag is invalid once CLASS_NewerVersionExists is set"), FVerseTagTypeInfo(SaabClass).IsValid());
				});

				It("Keeps its hash", [this]()
				{
					UClass* SaabClass = verse::verse_tags_test_tag_vehicle_car_saab::StaticClass();
					const uint32 HashBeforeReinstancing = GetTypeHash(FVerseTagTypeInfo(SaabClass));

					const FScopedNewerVersionExists Reinstanced(SaabClass);
					CHECK_MESSAGE(TEXT("Test that GetTypeHash of the saab tag is unchanged by reinstancing"), GetTypeHash(FVerseTagTypeInfo(SaabClass)) == HashBeforeReinstancing);
				});

				It("Keeps comparing as itself rather than as any other invalid tag", [this]()
				{
					UClass* SaabClass = verse::verse_tags_test_tag_vehicle_car_saab::StaticClass();
					UClass* DucatiClass = verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass();

					const FScopedNewerVersionExists ReinstancedSaab(SaabClass);
					const FScopedNewerVersionExists ReinstancedDucati(DucatiClass);

					CHECK_MESSAGE(TEXT("Test that a reinstanced tag equals itself"), FVerseTagTypeInfo(SaabClass) == FVerseTagTypeInfo(SaabClass));
					CHECK_FALSE_MESSAGE(TEXT("Test that two different reinstanced tags are not equal"), FVerseTagTypeInfo(SaabClass) == FVerseTagTypeInfo(DucatiClass));
					CHECK_FALSE_MESSAGE(TEXT("Test that a reinstanced tag is not equal to a null tag"), FVerseTagTypeInfo(SaabClass) == InvalidTagTypeInfo);
				});

				It("Can still be removed from a map it was registered in", [this]()
				{
					UClass* SaabClass = verse::verse_tags_test_tag_vehicle_car_saab::StaticClass();

					// Mirrors how the tag query registries key their entries: registered while the class is live,
					// unregistered after it has been reinstanced away.
					TMultiMap<FVerseTagTypeInfo, int32> RegisteredObjects;
					RegisteredObjects.AddUnique(FVerseTagTypeInfo(SaabClass), 1);
					CHECK_MESSAGE(TEXT("Test that the entry was registered"), RegisteredObjects.Num() == 1);

					const FScopedNewerVersionExists Reinstanced(SaabClass);
					RegisteredObjects.Remove(FVerseTagTypeInfo(SaabClass), 1);
					CHECK_MESSAGE(TEXT("Test that the entry can still be unregistered after reinstancing"), RegisteredObjects.Num() == 0);
				});

				It("Still prints its name", [this]()
				{
					UClass* SaabClass = verse::verse_tags_test_tag_vehicle_car_saab::StaticClass();
					const FString NameBeforeReinstancing = FVerseTagTypeInfo(SaabClass).ToString();
					CHECK_MESSAGE(TEXT("Test that ToString of the saab tag is its class name"), NameBeforeReinstancing == SaabClass->GetName());

					const FScopedNewerVersionExists Reinstanced(SaabClass);
					CHECK_MESSAGE(TEXT("Test that ToString of the saab tag is unchanged by reinstancing"), FVerseTagTypeInfo(SaabClass).ToString() == NameBeforeReinstancing);
				});
			});

			It("GetFName", [this]()
			{
				CHECK_MESSAGE(TEXT("Test that GetFName of a null tag type is NAME_None"), InvalidTagTypeInfo.GetFName().IsNone());
				CHECK_MESSAGE(TEXT("Test that GetFName of the saab tag is its class name"), TagSaab->GetTagTypeInfo().GetFName() == TagSaab->GetClass()->GetFName());
			});

			It("IsValid", [this]()
			{
				CHECK_FALSE_MESSAGE(TEXT("Test that InvalidTagTypeInfo is invalid"), InvalidTagTypeInfo.IsValid());
				CHECK_FALSE_MESSAGE(TEXT("Test that a default constructed  is invalid"), FVerseTagTypeInfo().IsValid());

				CHECK_MESSAGE(TEXT("Test that a FVerseTagTypeInfo constructed from the type verse_tags_test_tag_animal is valid"), FVerseTagTypeInfo(verse::verse_tags_test_tag_animal::StaticClass()).IsValid());
				CHECK_MESSAGE(TEXT("Test that a FVerseTagTypeInfo constructed from the type verse_tags_test_tag_animal_insect is valid"), FVerseTagTypeInfo(verse::verse_tags_test_tag_animal_insect::StaticClass()).IsValid());
				CHECK_MESSAGE(TEXT("Test that a FVerseTagTypeInfo constructed from the type verse_tags_test_tag_animal_insect_butterfly is valid"), FVerseTagTypeInfo(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()).IsValid());
			});

			It("IsInstantiable", [this]()
			{
				CHECK_FALSE_MESSAGE(TEXT("Test that InvalidTagTypeInfo is not instantiable since it is invalid"), InvalidTagTypeInfo.IsInstantiable());
				CHECK_FALSE_MESSAGE(TEXT("Test that a default constructed FVerseTagTypeInfo is not instantiable since it is invalid"), FVerseTagTypeInfo().IsInstantiable());

				CHECK_FALSE_MESSAGE(TEXT("Test that a FVerseTagTypeInfo constructed from the type verse_tags_test_tag_animal is not instantiable since it is abstract"), FVerseTagTypeInfo(verse::verse_tags_test_tag_animal::StaticClass()).IsInstantiable());
				CHECK_FALSE_MESSAGE(TEXT("Test that a FVerseTagTypeInfo constructed from the type verse_tags_test_tag_animal_insect is not instantiable since it is abstract"), FVerseTagTypeInfo(verse::verse_tags_test_tag_animal_insect::StaticClass()).IsInstantiable());
				CHECK_MESSAGE(TEXT("Test that a FVerseTagTypeInfo constructed from the type verse_tags_test_tag_animal_insect_butterfly is instantiable"), FVerseTagTypeInfo(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()).IsInstantiable());
			});
			
		}); // FVerseTagTypeInfo

		Describe("FVerseTagTypeInfoContainer", [this]()
		{
			Describe("Default constructed FVerseTagTypeInfoContainer", [this]()
			{
				It("Num", [this]()
				{
					CHECK_MESSAGE(TEXT("Test that Num() returns zero for a default constructed FVerseTagTypeInfoContainer"), FVerseTagTypeInfoContainer().Num() == 0);
				});

				It("Has", [this]()
				{
					CHECK_FALSE_MESSAGE(TEXT("Test that Has() returns false for InvalidTagTypeInfo"), FVerseTagTypeInfoContainer().Has(InvalidTagTypeInfo));
					CHECK_FALSE_MESSAGE(TEXT("Test that Has() returns false for default constructed FVerseTagTypeInfo"), FVerseTagTypeInfoContainer().Has(FVerseTagTypeInfo()));
					CHECK_FALSE_MESSAGE(TEXT("Test that Has() returns false for any tag type"), FVerseTagTypeInfoContainer().Has(FVerseTagTypeInfo(verse::tag::StaticClass())));
				});
			});

			Describe("A FVerseTagTypeInfoContainer with tags", [this]()
			{
				It("Num", [this]()
				{
					FVerseTagTypeInfoContainer C;
					CHECK_MESSAGE(TEXT("Test that Num() returns zero for an empty FVerseTagTypeInfoContainer"), C.Num() == 0);

					C.AddTag(TagDucati->GetTagTypeInfo());
					CHECK_MESSAGE(TEXT("Test that Num() returns one for a FVerseTagTypeInfoContainer with a tag added"), C.Num() == 1);

					C.RemoveTag(TagDucati->GetTagTypeInfo());
					CHECK_MESSAGE(TEXT("Test that Num() returns sero for a FVerseTagTypeInfoContainer with a tag removed"), C.Num() == 0);
				});

				It("Has", [this]()
				{
					FVerseTagTypeInfoContainer C;
					CHECK_FALSE_MESSAGE(TEXT("Test that Has() returns false for the correct tag when no tags are added"), C.Has(TagDucati->GetTagTypeInfo()));
					CHECK_FALSE_MESSAGE(TEXT("Test that Has() returns false for the incorrect tag when no tags are added"), C.Has(TagSaab->GetTagTypeInfo()));

					C.AddTag(TagDucati->GetTagTypeInfo());
					CHECK_MESSAGE(TEXT("Test that Has() returns true for the correct tag"), C.Has(TagDucati->GetTagTypeInfo()));
					CHECK_FALSE_MESSAGE(TEXT("Test that Has() returns false for the incorrect tag"), C.Has(TagSaab->GetTagTypeInfo()));

					CHECK_MESSAGE(TEXT("Test that Has() returns true for a parent tag"), C.Has(FVerseTagTypeInfo(verse::verse_tags_test_tag_vehicle_bike::StaticClass())));
					CHECK_MESSAGE(TEXT("Test that Has() returns true for the base tag"), C.Has(FVerseTagTypeInfo(verse::tag::StaticClass())));

					C.RemoveTag(TagDucati->GetTagTypeInfo());
					CHECK_FALSE_MESSAGE(TEXT("Test that Has() returns false for the correct tag when it has been removed"), C.Has(TagDucati->GetTagTypeInfo()));
					CHECK_FALSE_MESSAGE(TEXT("Test that Has() returns false for the incorrect tag when the correct tag has been removed"), C.Has(TagSaab->GetTagTypeInfo()));
				});

				It("Reset", [this]()
				{
					FVerseTagTypeInfoContainer C;
					CHECK_FALSE_MESSAGE(TEXT("Test that Has() returns false for the correct tag when no tags are added"), C.Has(TagDucati->GetTagTypeInfo()));
					CHECK_FALSE_MESSAGE(TEXT("Test that Has() returns false for the incorrect tag when no tags are added"), C.Has(TagSaab->GetTagTypeInfo()));

					C.AddTag(TagDucati->GetTagTypeInfo());
					CHECK_MESSAGE(TEXT("Test that Has() returns true for the correct tag"), C.Has(TagDucati->GetTagTypeInfo()));
					CHECK_FALSE_MESSAGE(TEXT("Test that Has() returns false for the incorrect tag"), C.Has(TagSaab->GetTagTypeInfo()));

					C.Reset();
					CHECK_FALSE_MESSAGE(TEXT("Test that Has() returns false for the correct tag when the container has been reset"), C.Has(TagDucati->GetTagTypeInfo()));
					CHECK_FALSE_MESSAGE(TEXT("Test that Has() returns false for the incorrect tag when the container has been reset"), C.Has(TagSaab->GetTagTypeInfo()));
				});

				It("Add/RemoveTag", [this]()
				{
					FVerseTagTypeInfoContainer C;
					CHECK_MESSAGE(TEXT("Test that Num() returns zero for an empty FVerseTagTypeInfoContainer"), C.Num() == 0);

					C.AddTag(TagDucati->GetTagTypeInfo());
					CHECK_MESSAGE(TEXT("Test that Num() returns one for a FVerseTagTypeInfoContainer with a tag added"), C.Num() == 1);

					C.AddTag(TagDucati->GetTagTypeInfo());
					CHECK_MESSAGE(TEXT("Test that Num() returns two for a FVerseTagTypeInfoContainer with a the same tag tag added twice"), C.Num() == 2);

					// This remove behaviour of FVerseTagTypeInfoContainer is perhaps a bit strange since tags are hierarchical, but until
					// we change it intentionally we should verify that it does not change without our knowledge.
					// Note that FVerseTagTypeInfoContainer behaves like this but FVerseTagInstanceContainer does NOT behave like this. 
					{
						C.RemoveTag(FVerseTagTypeInfo(verse::verse_tags_test_tag_vehicle_bike::StaticClass()));
						CHECK_MESSAGE(TEXT("Test that Num() still returns two for a FVerseTagTypeInfoContainer with a the same tag tag added twice, but a call to RemoveTag invoked for a parent tag type"), C.Num() == 2);

						C.RemoveTag(FVerseTagTypeInfo(verse::tag::StaticClass()));
						CHECK_MESSAGE(TEXT("Test that Num() still returns two for a FVerseTagTypeInfoContainer with a the same tag tag added twice, but a call to RemoveTag invoked for the base tag type"), C.Num() == 2);
					}

					C.RemoveTag(TagDucati->GetTagTypeInfo());
					CHECK_MESSAGE(TEXT("Test that Num() returns zero for a FVerseTagTypeInfoContainer with correct tag removed"), C.Num() == 0);
				});
			}); 
		}); // FVerseTagTypeInfoContainer

		Describe("FVerseTagInstanceContainer", [this]()
		{
			Describe("Default constructed FVerseTagInstanceContainer", [this]()
			{
				It("ContainsTag", [this]()
				{
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for any tag type"), FVerseTagInstanceContainer().ContainsTag(verse::tag::StaticClass()));
				});

				It("ContainsAllTags", [this]()
				{
					CHECK_MESSAGE(TEXT("Test that ContainsAllTags() returns true for an empty input array"), FVerseTagInstanceContainer().ContainsAllTags({}));
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsAllTags() returns false for any tag type when called on an empty container"), FVerseTagInstanceContainer().ContainsAllTags({ verse::tag::StaticClass() }));
				});

				It("ContainsAnyTag", [this]()
				{
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsAnyTag() returns false for an empty input array"), FVerseTagInstanceContainer().ContainsAnyTag({}));
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsAnyTag() returns false for any tag type when called on an empty container"), FVerseTagInstanceContainer().ContainsAnyTag({ verse::tag::StaticClass() }));
				});
			});

			Describe("A FVerseTagInstanceContainer with tags", [this]()
			{
				It("Add/RemoveTag via type", [this]()
				{
					FVerseTagInstanceContainer C;
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the correct tag when no tags are added"), C.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));

					C.AddTag(TagDucati);
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag"), C.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));

					const bool bSuccess = C.RemoveAllTags(verse::verse_tags_test_tag_vehicle_bike::StaticClass());
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the correct tag when RemoveAllTags is invoked with a parent tag type"), C.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));
					CHECK_MESSAGE(TEXT("Test that the return value from RemoveAllTags is correct."), bSuccess);

					const bool bSuccess2 = C.RemoveAllTags(verse::verse_tags_test_tag_vehicle_bike::StaticClass());
					CHECK_FALSE_MESSAGE(TEXT("Test that the return value from RemoveAllTags is correct when nothing was removed."), bSuccess2);

					C.AddTag(TagDucati);
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag when added back again"), C.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));

					C.RemoveAllTags(verse::tag::StaticClass());
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the correct tag when RemoveAllTags is invoked with the base tag type"), C.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));

					C.AddTag(TagDucati);
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag when added back again"), C.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));

					C.RemoveAllTags(TagDucati->GetTagTypeInfo().GetInternalType().Get());
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the correct tag when RemoveAllTags is invoked with the same tag type as the tag that was added had"), C.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));
				});

				It("Add/RemoveTag via tag_key", [this]()
				{
					FVerseTagInstanceContainer C;
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the correct tag when no tags are added"), C.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));

					auto K = C.AddTag(TagDucati);
					C.AddTag(TagSaab);
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag"), C.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag"), C.ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()));

					const bool bSuccess = C.RemoveTag(K);
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the correct tag when RemoveTag is invoked with a tag_key"), C.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag"), C.ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()));
					CHECK_MESSAGE(TEXT("Test that the return value from RemoveTag is correct."), bSuccess);

					const bool bSuccess2 = C.RemoveTag(K);
					CHECK_FALSE_MESSAGE(TEXT("Test that the return value from RemoveTag is correct when nothing was removed."), bSuccess2);
				});

				It("Add/RemoveTag via tag_key against copy of containers", [this]()
				{
					FVerseTagInstanceContainer C1;
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the correct tag when no tags are added"), C1.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));

					auto K = C1.AddTag(TagDucati);
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag"), C1.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));

					FVerseTagInstanceContainer C2 = C1;
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag"), C2.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));

					const bool bSuccess = C1.RemoveTag(K);
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the correct tag when RemoveTag is invoked with a tag_key"), C1.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag"), C2.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));
					CHECK_MESSAGE(TEXT("Test that the return value from RemoveTag is correct."), bSuccess);

					const bool bSuccess2 = C2.RemoveTag(K);
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the correct tag when RemoveTag is invoked with a tag_key"), C2.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));
					CHECK_MESSAGE(TEXT("Test that the return value from RemoveTag is correct."), bSuccess2);
				});

				It("Add/RemoveTag via tag_key against different containers", [this]()
				{
					FVerseTagInstanceContainer C1;
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the correct tag when no tags are added"), C1.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));

					auto K1 = C1.AddTag(TagDucati);
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag"), C1.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));

					FVerseTagInstanceContainer C2;
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the correct tag when no tags are added"), C2.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));

					auto K2 = C2.AddTag(TagDucati);
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag"), C2.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));

					const bool bSuccess = C1.RemoveTag(K1);
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the correct tag when RemoveTag is invoked with a tag_key"), C1.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag"), C2.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));
					CHECK_MESSAGE(TEXT("Test that the return value from RemoveTag is correct."), bSuccess);

					const bool bSuccess2 = C2.RemoveTag(K1);
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag when RemoveTag is invoked with a tag_key from a different container"), C2.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));
					CHECK_FALSE_MESSAGE(TEXT("Test that the return value from RemoveTag is correct."), bSuccess2);

					const bool bSuccess3 = C2.RemoveTag(K2);
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the correct tag when RemoveTag is invoked with a tag_key from the correct container"), C2.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));
					CHECK_MESSAGE(TEXT("Test that the return value from RemoveTag is correct."), bSuccess3);
				});

				It("Add/RemoveTag multiple tags", [this]()
				{
					FVerseTagInstanceContainer C;
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the correct tag when no tags are added"), C.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));

					C.AddTag(TagDucati);
					C.AddTag(TagSaab);
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag"), C.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag"), C.ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()));

					C.RemoveAllTags(verse::verse_tags_test_tag_vehicle_bike::StaticClass());
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the correct tag when RemoveAllTags is invoked with a parent tag type"), C.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag when RemoveAllTags is invoked with an unrelated parent tag type"), C.ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()));

					C.AddTag(TagDucati);
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag when added back again"), C.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));

					C.RemoveAllTags(verse::tag::StaticClass());
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the correct tag when RemoveAllTags is invoked with the base tag type"), C.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the correct tag when RemoveAllTags is invoked with the base tag type"), C.ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()));
				});

				It("Add/RemoveAllTagsExcept", [this]()
				{
					FVerseTagInstanceContainer C;
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the correct tag when no tags are added"), C.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));

					C.AddTag(TagDucati);
					C.AddTag(TagSaab);
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag"), C.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag"), C.ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()));

					const bool bSuccess = C.RemoveAllTagsExcept(verse::verse_tags_test_tag_vehicle_bike::StaticClass());
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag when RemoveAllTagsExcept is invoked with a parent tag type"), C.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the correct tag when RemoveAllTagsExcept is invoked with an unrelated parent tag type"), C.ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()));
					CHECK_MESSAGE(TEXT("Test that the return value from RemoveAllTagsExcept is correct."), bSuccess);

					const bool bSuccess2 = C.RemoveAllTagsExcept(verse::verse_tags_test_tag_vehicle_bike::StaticClass());
					CHECK_FALSE_MESSAGE(TEXT("Test that the return value from RemoveAllTagsExcept is correct when nothing was removed."), bSuccess2);
				});

				It("Add/RemoveAllTagsExcept (array)", [this]()
				{
					FVerseTagInstanceContainer C;
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the correct tag when no tags are added"), C.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));

					C.AddTag(TagDucati);
					C.AddTag(TagSaab);
					C.AddTag(TagButterfly);
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag"), C.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag"), C.ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()));
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag"), C.ContainsTag(TagButterfly->GetTagTypeInfo().GetInternalType().Get()));

					const bool bSuccess = C.RemoveAllTagsExcept({ verse::verse_tags_test_tag_vehicle_bike::StaticClass(), verse::verse_tags_test_tag_animal::StaticClass() });
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag when RemoveAllTagsExcept is invoked with a parent tag type"), C.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the correct tag when RemoveAllTagsExcept is invoked with an unrelated parent tag type"), C.ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()));
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag when RemoveAllTagsExcept is invoked with a parent tag type"), C.ContainsTag(TagButterfly->GetTagTypeInfo().GetInternalType().Get()));
					CHECK_MESSAGE(TEXT("Test that the return value from RemoveAllTagsExcept is correct."), bSuccess);

					const bool bSuccess2 = C.RemoveAllTagsExcept({ verse::verse_tags_test_tag_vehicle_bike::StaticClass(), verse::verse_tags_test_tag_animal::StaticClass() });
					CHECK_FALSE_MESSAGE(TEXT("Test that the return value from RemoveAllTagsExcept is correct when nothing was removed."), bSuccess2);
				});

				It("ContainsTag", [this]()
				{
					FVerseTagInstanceContainer C;
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the correct tag when no tags are added"), C.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the incorrect tag when no tags are added"), C.ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()));

					C.AddTag(TagDucati);
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag"), C.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the incorrect tag"), C.ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()));

					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for a parent tag"), C.ContainsTag(verse::verse_tags_test_tag_vehicle_bike::StaticClass()));
					CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the base tag"), C.ContainsTag(verse::tag::StaticClass()));

					C.RemoveAllTags(TagDucati->GetTagTypeInfo().GetInternalType().Get());
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the correct tag when it has been removed"), C.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsTag() returns false for the incorrect tag when the correct tag has been removed"), C.ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()));
				});

				It("ContainsAllTags", [this]()
				{
					FVerseTagInstanceContainer C;

					C.AddTag(TagDucati);
					C.AddTag(TagSaab);
					C.AddTag(TagButterfly);
					CHECK_MESSAGE(TEXT("Test that ContainsAllTags() returns true for the correct tag"), C.ContainsAllTags({ TagDucati->GetTagTypeInfo().GetInternalType().Get(), TagSaab->GetTagTypeInfo().GetInternalType().Get(), TagButterfly->GetTagTypeInfo().GetInternalType().Get() }));
				});

				It("ContainsAllTags fail", [this]()
				{
					FVerseTagInstanceContainer C;

					C.AddTag(TagDucati);
					C.AddTag(TagSaab);
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsAllTags() returns false for the correct tags"), C.ContainsAllTags({ TagDucati->GetTagTypeInfo().GetInternalType().Get(), TagSaab->GetTagTypeInfo().GetInternalType().Get(), TagButterfly->GetTagTypeInfo().GetInternalType().Get() }));
				});

				It("ContainsAnyTag", [this]()
				{
					FVerseTagInstanceContainer C;

					C.AddTag(TagDucati);
					C.AddTag(TagSaab);
					C.AddTag(TagButterfly);
					CHECK_MESSAGE(TEXT("Test that ContainsAnyTag() returns true for the correct tags"), C.ContainsAnyTag({ TagDucati->GetTagTypeInfo().GetInternalType().Get(), TagSaab->GetTagTypeInfo().GetInternalType().Get(), TagButterfly->GetTagTypeInfo().GetInternalType().Get() }));
				});

				It("ContainsAnyTag 2", [this]()
				{
					FVerseTagInstanceContainer C;

					C.AddTag(TagDucati);
					CHECK_MESSAGE(TEXT("Test that ContainsAnyTag() returns true for the correct tags"), C.ContainsAnyTag({ TagDucati->GetTagTypeInfo().GetInternalType().Get(), TagSaab->GetTagTypeInfo().GetInternalType().Get(), TagButterfly->GetTagTypeInfo().GetInternalType().Get() }));
				});

				It("ContainsAnyTag fail", [this]()
				{
					FVerseTagInstanceContainer C;

					C.AddTag(TagDucati);
					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsAnyTag() returns false for the correct tags"), C.ContainsAnyTag({ TagButterfly->GetTagTypeInfo().GetInternalType().Get() }));
				});

				It("ContainsAnyTag fail 2", [this]()
				{
					FVerseTagInstanceContainer C;

					CHECK_FALSE_MESSAGE(TEXT("Test that ContainsAnyTag() returns false for the correct tags"), C.ContainsAnyTag({ TagDucati->GetTagTypeInfo().GetInternalType().Get(), TagSaab->GetTagTypeInfo().GetInternalType().Get(), TagButterfly->GetTagTypeInfo().GetInternalType().Get() }));
				});
			});
		}); // FVerseTagInstanceContainer

		Describe("SerializeFromMismatchedTag", [this]()
		{
			It("Allow serialization from a FVerseTagTypeInfoContainer to FVerseTagInstanceContainer", [this]()
			{
				UVerseTagsTestObject1* U1 = NewObject<UVerseTagsTestObject1>();
				U1->TagContainer.AddTag(TagDucati->GetTagTypeInfo());
				U1->TagContainer.AddTag(TagSaab->GetTagTypeInfo());
				CHECK_MESSAGE(TEXT("Test that Has() returns true for the correct tag in the source container"), U1->TagContainer.Has(TagDucati->GetTagTypeInfo()));
				CHECK_MESSAGE(TEXT("Test that Has() returns true for the correct tag in the source container"), U1->TagContainer.Has(TagSaab->GetTagTypeInfo()));
				
				FBufferArchive Mem;
				FObjectAndNameAsStringProxyArchive OutAr(Mem, /*bPersistent=*/true);
				U1->Serialize(OutAr);

				UVerseTagsTestObject2* U2 = NewObject<UVerseTagsTestObject2>();

				FMemoryReader MemIn(Mem);
				FObjectAndNameAsStringProxyArchive InAr(MemIn, /*bPersistent=*/true);
				U2->Serialize(InAr);
				CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag in the target container"), U2->TagContainer.ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()));
				CHECK_MESSAGE(TEXT("Test that ContainsTag() returns true for the correct tag in the target container"), U2->TagContainer.ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()));
			});
		}); // SerializeFromMismatchedTag

		Describe("AsReadOnly and AsWriteOnly", [this]()
		{
			It("Wrap the owner in a new object and return an existing wrapper unchanged", [this]()
			{
				TNonNullPtr<verse::tag_set> Owner(NewObject<verse::tag_set>());
				TInterfaceInstance<verse::has_tags> OwnerTags(TNonNullPtr<UObject>(Owner.Get()));

				TInterfaceInstance<verse::read_tags> ReadOnly = verse::Tags::AsReadOnly(OwnerTags);
				CHECK_MESSAGE(TEXT("AsReadOnly returns an object other than the owner"), ReadOnly.GetObject().Get() != Owner.Get());
				CHECK_MESSAGE(TEXT("AsReadOnly wraps the owner afresh on every call"), verse::Tags::AsReadOnly(OwnerTags).GetObject().Get() != ReadOnly.GetObject().Get());
				CHECK_MESSAGE(TEXT("AsReadOnly returns an existing read-only object unchanged"), verse::Tags::AsReadOnly(ReadOnly).GetObject().Get() == ReadOnly.GetObject().Get());

				TInterfaceInstance<verse::write_tags> WriteOnly = verse::Tags::AsWriteOnly(OwnerTags);
				CHECK_MESSAGE(TEXT("AsWriteOnly returns an object other than the owner"), WriteOnly.GetObject().Get() != Owner.Get());
				CHECK_MESSAGE(TEXT("AsWriteOnly wraps the owner afresh on every call"), verse::Tags::AsWriteOnly(OwnerTags).GetObject().Get() != WriteOnly.GetObject().Get());
				CHECK_MESSAGE(TEXT("AsWriteOnly returns an existing write-only object unchanged"), verse::Tags::AsWriteOnly(WriteOnly).GetObject().Get() == WriteOnly.GetObject().Get());
				CHECK_MESSAGE(TEXT("The read-only and write-only objects are distinct"), ReadOnly.GetObject().Get() != WriteOnly.GetObject().Get());
			});

			It("Hide the owner from casts", [this]()
			{
				TNonNullPtr<verse::tag_set> Owner(NewObject<verse::tag_set>());
				TInterfaceInstance<verse::has_tags> OwnerTags(TNonNullPtr<UObject>(Owner.Get()));
				UObject* ReadOnly = verse::Tags::AsReadOnly(OwnerTags).GetObject().Get();
				UObject* WriteOnly = verse::Tags::AsWriteOnly(OwnerTags).GetObject().Get();

				CHECK_MESSAGE(TEXT("The read-only object is not the owner's class"), Cast<verse::tag_set>(ReadOnly) == nullptr);
				CHECK_MESSAGE(TEXT("The read-only object implements read_tags"), ReadOnly->GetClass()->ImplementsInterface(verse::read_tags::StaticClassType::StaticClass()));
				CHECK_FALSE_MESSAGE(TEXT("The read-only object does not implement write_tags"), ReadOnly->GetClass()->ImplementsInterface(verse::write_tags::StaticClassType::StaticClass()));
				CHECK_FALSE_MESSAGE(TEXT("The read-only object does not implement has_tags"), ReadOnly->GetClass()->ImplementsInterface(verse::has_tags::StaticClassType::StaticClass()));

				CHECK_MESSAGE(TEXT("The write-only object is not the owner's class"), Cast<verse::tag_set>(WriteOnly) == nullptr);
				CHECK_MESSAGE(TEXT("The write-only object implements write_tags"), WriteOnly->GetClass()->ImplementsInterface(verse::write_tags::StaticClassType::StaticClass()));
				CHECK_FALSE_MESSAGE(TEXT("The write-only object does not implement read_tags"), WriteOnly->GetClass()->ImplementsInterface(verse::read_tags::StaticClassType::StaticClass()));
				CHECK_FALSE_MESSAGE(TEXT("The write-only object does not implement has_tags"), WriteOnly->GetClass()->ImplementsInterface(verse::has_tags::StaticClassType::StaticClass()));
			});

			It("Forward queries and mutations to the owner", [this]()
			{
				TNonNullPtr<verse::tag_set> Owner(NewObject<verse::tag_set>());
				TInterfaceInstance<verse::has_tags> OwnerTags(TNonNullPtr<UObject>(Owner.Get()));
				TInterfaceInstance<verse::read_tags> ReadOnly = verse::Tags::AsReadOnly(OwnerTags);
				TInterfaceInstance<verse::write_tags> WriteOnly = verse::Tags::AsWriteOnly(OwnerTags);

				CHECK_FALSE_MESSAGE(TEXT("The read-only object reports no tag before one is added"), ReadTagsContainsTag(ReadOnly, TagDucati->GetTagTypeInfo().GetInternalType().Get()).IsSet());

				TOptional<FVerseTagKey> Key = WriteTagsAddTag(WriteOnly, TagDucati);
				CHECK_MESSAGE(TEXT("AddTag through the write-only object completes"), Key.IsSet());
				CHECK_MESSAGE(TEXT("AddTag through the write-only object lands on the owner"), Owner->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()).IsSet());
				CHECK_MESSAGE(TEXT("The read-only object sees the tag added to the owner"), ReadTagsContainsTag(ReadOnly, TagDucati->GetTagTypeInfo().GetInternalType().Get()).IsSet());
				CHECK_FALSE_MESSAGE(TEXT("The read-only object does not report an unrelated tag"), ReadTagsContainsTag(ReadOnly, TagSaab->GetTagTypeInfo().GetInternalType().Get()).IsSet());

				if (Key.IsSet())
				{
					CHECK_MESSAGE(TEXT("RemoveTag through the write-only object succeeds"), WriteTagsRemoveTag(WriteOnly, *Key).IsSet());
					CHECK_FALSE_MESSAGE(TEXT("RemoveTag through the write-only object removes the owner's tag"), Owner->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()).IsSet());
					CHECK_FALSE_MESSAGE(TEXT("The read-only object no longer sees the removed tag"), ReadTagsContainsTag(ReadOnly, TagDucati->GetTagTypeInfo().GetInternalType().Get()).IsSet());
				}
			});
		}); // AsReadOnly and AsWriteOnly

	} // FVerseTagsTestFixture
} // FVerseTagsTest

#endif // WITH_AUTOMATION_WORKER

#undef LOCTEXT_NAMESPACE
