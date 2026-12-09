// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/Set.h"
#include "CQTest.h"
#include "Shared/WFTestScope.h"
#include "UObject/Class.h"
#include "WFExtensions.h"
#include "WFQueryTermTypes.h"
#include "WFSubsystem.h"

namespace UE::WidgetFinderTests::QuerySyntax
{
	TEST_CLASS_WITH_FLAGS(WidgetFinderQuerySyntax, "Editor.WidgetFinder.QuerySyntax", WidgetFinderTestFlags)
	{
		FTestScope Scope;

		BEFORE_EACH() { Scope.Setup(); }
		AFTER_EACH() { Scope.TearDown(); }

		TEST_METHOD(ReturnsLegendAndCategories)
		{
			const FWidgetFinderQuerySyntaxResponse Response = Finder().GetQuerySyntax();
			ASSERT_THAT(IsTrue(!Response.Description.IsEmpty(), TEXT("Description carries the token legend")));
			ASSERT_THAT(IsTrue(!Response.Categories.IsEmpty(), TEXT("Grammar has categories")));
		}

		TEST_METHOD(CoversEveryCategoryExactlyOnce)
		{
			const FWidgetFinderQuerySyntaxResponse Response = Finder().GetQuerySyntax();

			// NumEnums counts the generated _MAX entry, which is not a category.
			const int32 ExpectedCategories = StaticEnum<EWidgetFinderQueryTermCategory>()->NumEnums() - 1;
			ASSERT_THAT(AreEqual(ExpectedCategories, Response.Categories.Num(),
				TEXT("One catalog category per enum value")));

			TSet<EWidgetFinderQueryTermCategory> Seen;
			for (const FWidgetFinderQuerySyntaxCategoryInfo& Category : Response.Categories)
			{
				bool bAlreadySeen = false;
				Seen.Add(Category.Category, &bAlreadySeen);
				ASSERT_THAT(IsTrue(!bAlreadySeen, TEXT("No category is reported twice")));
				ASSERT_THAT(IsTrue(!Category.Description.IsEmpty(), TEXT("Category is described")));
			}
		}

		TEST_METHOD(EveryTermIsNamedSignedAndDescribed)
		{
			const FWidgetFinderQuerySyntaxResponse Response = Finder().GetQuerySyntax();
			for (const FWidgetFinderQuerySyntaxCategoryInfo& Category : Response.Categories)
			{
				ASSERT_THAT(IsTrue(!Category.Terms.IsEmpty(), TEXT("Category has terms")));
				for (const FWidgetFinderQuerySyntaxTermInfo& Term : Category.Terms)
				{
					ASSERT_THAT(IsTrue(!Term.Name.IsEmpty(), TEXT("Term is named")));
					ASSERT_THAT(IsTrue(!Term.Signature.IsEmpty(), TEXT("Term has a usage signature")));
					ASSERT_THAT(IsTrue(!Term.Description.IsEmpty(), TEXT("Term is described")));
				}
			}
		}

		TEST_METHOD(DescribesTheTypeTerm)
		{
			const FWidgetFinderQuerySyntaxResponse Response = Finder().GetQuerySyntax();

			const FWidgetFinderQuerySyntaxTermInfo* TypeTerm = nullptr;
			for (const FWidgetFinderQuerySyntaxCategoryInfo& Category : Response.Categories)
			{
				TypeTerm = Category.Terms.FindByPredicate(
					[](const FWidgetFinderQuerySyntaxTermInfo& Term) { return Term.Name == TEXT("type"); });
				if (TypeTerm != nullptr)
				{
					break;
				}
			}

			ASSERT_THAT(IsTrue(TypeTerm != nullptr, TEXT("The type term is in the catalog")));
			CA_ASSUME(TypeTerm != nullptr);
			ASSERT_THAT(IsTrue(!TypeTerm->Params.IsEmpty(), TEXT("The type term takes a parameter")));
		}

		/** The term named Name in any category, or null. */
		static const FWidgetFinderQuerySyntaxTermInfo* FindTerm(const FWidgetFinderQuerySyntaxResponse& Response, const TCHAR* Name)
		{
			for (const FWidgetFinderQuerySyntaxCategoryInfo& Category : Response.Categories)
			{
				if (const FWidgetFinderQuerySyntaxTermInfo* Term = Category.Terms.FindByPredicate(
					[Name](const FWidgetFinderQuerySyntaxTermInfo& Candidate) { return Candidate.Name == Name; }))
				{
					return Term;
				}
			}
			return nullptr;
		}

		TEST_METHOD(ListsEveryFieldOnceIncludingTheDefaults)
		{
			const FWidgetFinderQuerySyntaxResponse Response = Finder().GetQuerySyntax();
			ASSERT_THAT(IsTrue(!Response.Fields.IsEmpty(), TEXT("Fields are listed")));

			TSet<FString> Names;
			for (const FWidgetFinderQuerySyntaxFieldInfo& Field : Response.Fields)
			{
				bool bAlreadySeen = false;
				Names.Add(Field.Name, &bAlreadySeen);
				ASSERT_THAT(IsTrue(!bAlreadySeen, TEXT("No field is listed twice")));
				ASSERT_THAT(IsTrue(!Field.Description.IsEmpty(), TEXT("Field is described")));
				ASSERT_THAT(IsTrue(Field.Name.Equals(Field.Name.ToLower(), ESearchCase::CaseSensitive), TEXT("Field name is lowercase")));
			}

			for (const FName& Default : FWidgetFinderQueryRequest().Fields)
			{
				ASSERT_THAT(IsTrue(Names.Contains(Default.ToString()), *FString::Printf(TEXT("Default field '%s' is listed"), *Default.ToString())));
			}
		}

		TEST_METHOD(EveryTermReferencesListedFields)
		{
			const FWidgetFinderQuerySyntaxResponse Response = Finder().GetQuerySyntax();

			TSet<FString> Names;
			for (const FWidgetFinderQuerySyntaxFieldInfo& Field : Response.Fields)
			{
				Names.Add(Field.Name);
			}

			for (const FWidgetFinderQuerySyntaxCategoryInfo& Category : Response.Categories)
			{
				for (const FWidgetFinderQuerySyntaxTermInfo& Term : Category.Terms)
				{
					for (const FString& Field : Term.Fields)
					{
						ASSERT_THAT(IsTrue(Names.Contains(Field),
							*FString::Printf(TEXT("Term '%s' references listed field '%s'"), *Term.Name, *Field)));
					}
				}
			}
		}

		TEST_METHOD(TermsReferenceTheFieldsTheyRead)
		{
			const FWidgetFinderQuerySyntaxResponse Response = Finder().GetQuerySyntax();

			const FWidgetFinderQuerySyntaxTermInfo* Position = FindTerm(Response, TEXT("position"));
			ASSERT_THAT(IsTrue(Position != nullptr, TEXT("The position term is in the catalog")));
			CA_ASSUME(Position != nullptr);
			ASSERT_THAT(IsTrue(Position->Fields == TArray<FString>({ TEXT("x"), TEXT("y"), TEXT("abswidth"), TEXT("absheight") }),
				TEXT("position reads the absolute rect")));

			const FWidgetFinderQuerySyntaxTermInfo* DisplayText = FindTerm(Response, TEXT("displaytext"));
			ASSERT_THAT(IsTrue(DisplayText != nullptr && DisplayText->Fields == TArray<FString>({ TEXT("displaytext") }),
				TEXT("A meta term reads the field of the same name")));

			const FWidgetFinderQuerySyntaxTermInfo* And = FindTerm(Response, TEXT("and"));
			ASSERT_THAT(IsTrue(And != nullptr && And->Fields.IsEmpty(), TEXT("A combinator reads no field")));
		}

		TEST_METHOD(ReadsWhileTheServiceIsStopped)
		{
			Finder().StopService();

			// A pure catalog read: it walks the static term registry, never the store.
			const FWidgetFinderQuerySyntaxResponse Response = Finder().GetQuerySyntax();
			ASSERT_THAT(IsTrue(!Response.Categories.IsEmpty(), TEXT("Catalog reads while stopped")));
		}

		/** The catalog's aggregate term of that name, or null. */
		static const FWidgetFinderQuerySyntaxTermInfo* FindAggregate(const FWidgetFinderQuerySyntaxResponse& Response, const TCHAR* Name)
		{
			for (const FWidgetFinderQuerySyntaxCategoryInfo& Category : Response.Categories)
			{
				const FWidgetFinderQuerySyntaxTermInfo* Term = Category.Terms.FindByPredicate(
					[Name](const FWidgetFinderQuerySyntaxTermInfo& Candidate) { return Candidate.Name == Name && !Candidate.Members.IsEmpty(); });
				if (Term != nullptr)
				{
					return Term;
				}
			}
			return nullptr;
		}

		TEST_METHOD(Any_HasTheTermsThatNameIt)
		{
			const FWidgetFinderQuerySyntaxResponse Response = Finder().GetQuerySyntax();
			const FWidgetFinderQuerySyntaxTermInfo* Any = FindAggregate(Response, TEXT("any"));
			ASSERT_THAT(IsTrue(Any != nullptr, TEXT("The catalog lists any with its members")));
			CA_ASSUME(Any != nullptr);

			for (const TCHAR* Member : { TEXT("type"), TEXT("name"), TEXT("displaytext"), TEXT("tag"), TEXT("brushname"),
				TEXT("umgname"), TEXT("umgclassname") })
			{
				ASSERT_THAT(IsTrue(Any->Members.Contains(Member), *FString::Printf(TEXT("any searches %s"), Member)));
			}

			// Values that many widgets share: a bare word would match whole subtrees through them.
			for (const TCHAR* Member : { TEXT("umgclasspath"), TEXT("umgsrcobjpath"), TEXT("umgisa"), TEXT("umgisin"),
				TEXT("umgassetname"), TEXT("umgassetpath") })
			{
				ASSERT_THAT(IsTrue(!Any->Members.Contains(Member), *FString::Printf(TEXT("any does not search %s"), Member)));
			}

			// Value terms that never named it.
			for (const TCHAR* Member : { TEXT("path"), TEXT("windowtitle"), TEXT("stableid"), TEXT("ref") })
			{
				ASSERT_THAT(IsTrue(!Any->Members.Contains(Member), *FString::Printf(TEXT("any does not search %s"), Member)));
			}
		}

		TEST_METHOD(Text_HasTheTwoTextTerms)
		{
			const FWidgetFinderQuerySyntaxResponse Response = Finder().GetQuerySyntax();
			const FWidgetFinderQuerySyntaxTermInfo* Text = FindAggregate(Response, TEXT("text"));
			ASSERT_THAT(IsTrue(Text != nullptr, TEXT("The catalog lists text with its members")));
			CA_ASSUME(Text != nullptr);

			ASSERT_THAT(AreEqual(2, Text->Members.Num(), TEXT("Only the terms that name text are members")));
			ASSERT_THAT(IsTrue(Text->Members.Contains(TEXT("displaytext")) && Text->Members.Contains(TEXT("sourcetext")),
				TEXT("text searches the displayed and the source text")));
		}

		TEST_METHOD(MetaKeyTakenByAFieldIsRejected)
		{
			// The registry is process-wide, but a rejected key leaves it untouched, so this is safe in a shared editor.
			TestRunner->AddExpectedMessagePlain(TEXT("Meta query term 'x' uses a name a term, alias or field already has"), ELogVerbosity::Warning);

			UE::WidgetFinder::FMetaQueryTermDesc Desc;
			Desc.Key = "x";
			Desc.Description = INVTEXT("Meta key colliding with the built-in x field.");
			UE::WidgetFinder::RegisterMetaQueryTerm(MoveTemp(Desc));
			ASSERT_THAT(IsTrue(!UE::WidgetFinder::IsMetaQueryTermRegistered("x"), TEXT("The meta term is rejected")));

			const FWidgetFinderQuerySyntaxResponse Response = Finder().GetQuerySyntax();
			const FWidgetFinderQuerySyntaxFieldInfo* X = Response.Fields.FindByPredicate([](const FWidgetFinderQuerySyntaxFieldInfo& Field)
			{
				return Field.Name == TEXT("x");
			});
			ASSERT_THAT(IsTrue(X != nullptr && X->Type == EWidgetFinderQueryFieldType::Float, TEXT("x is still the built-in coordinate")));
		}

		TEST_METHOD(MetaKeyWithALayerNumberIsRejected)
		{
			TestRunner->AddExpectedMessagePlain(TEXT("Meta query term 'wftestkey_1' ends in a number, which is reserved for arrays/layers"),
				ELogVerbosity::Warning);

			UE::WidgetFinder::FMetaQueryTermDesc Desc;
			Desc.Key = "wftestkey_1";
			Desc.Description = INVTEXT("Meta key read as layer 1 of wftestkey.");
			UE::WidgetFinder::RegisterMetaQueryTerm(MoveTemp(Desc));
			ASSERT_THAT(IsTrue(!UE::WidgetFinder::IsMetaQueryTermRegistered("wftestkey_1"), TEXT("The meta term is rejected")));

			const FWidgetFinderQuerySyntaxResponse Response = Finder().GetQuerySyntax();
			const bool bListed = Response.Fields.ContainsByPredicate([](const FWidgetFinderQuerySyntaxFieldInfo& Field)
			{
				return Field.Name.StartsWith(TEXT("wftestkey"));
			});
			ASSERT_THAT(IsTrue(!bListed, TEXT("No field is listed for it")));
		}
	};
}
