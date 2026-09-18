// Copyright Epic Games, Inc. All Rights Reserved.

#include "Async/Future.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Delegates/IDelegateInstance.h"
#include "Engine/Blueprint.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "Templates/ValueOrError.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#include "Tests/FakeToolset.h"
#include "Tests/ToolsetRegistryTestFactory.h"
#include "Tests/ToolsetRegistryTestFlags.h"
#include "ToolsetRegistry/FunctionLibraryToolset.h"
#include "ToolsetRegistry/Toolset.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "ToolsetRegistry/ToolsetJsonSchema.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#include "ToolsetRegistry/ToolsetRegistryManifest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::ToolsetRegistry
{
	namespace
	{
		class FInvalidatableToolset : public FFakeToolset
		{
		public:
			explicit FInvalidatableToolset(const FString& Name)
				: FFakeToolset(Name)
			{
			}

			virtual bool IsValid() const override
			{
				return bValid;
			}

			bool bValid = true;
		};
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FFunctionLibraryToolsetValidityTest,
		"AIAssistant.ToolsetRegistry.Validity.FunctionLibraryClass",
		ToolsetRegistryTest::Flags);

	bool FFunctionLibraryToolsetValidityTest::RunTest(const FString& UnusedParameters)
	{
		// A transient Blueprint supplies a non-rooted class without modifying a native test class.
		const FName BlueprintName = MakeUniqueObjectName(
			GetTransientPackage(), UBlueprint::StaticClass(), "ToolsetValidityTest");
		TStrongObjectPtr<UBlueprint> Blueprint(FKismetEditorUtilities::CreateBlueprint(
			UToolsetDefinition::StaticClass(), GetTransientPackage(), BlueprintName, BPTYPE_Normal));
		if (!TestNotNull(TEXT("Blueprint created"), Blueprint.Get()))
		{
			return false;
		}
		Blueprint->ClearFlags(RF_Standalone);
		UClass* ToolsetClass = Blueprint->GeneratedClass;
		if (!TestNotNull(TEXT("Blueprint generated class"), ToolsetClass))
		{
			return false;
		}

		FToolsetManifestEntry Entry;
		Entry.ToolsetClass = FSoftClassPath(ToolsetClass);
		TSharedRef<FFunctionLibraryToolset> Toolset = MakeShared<FFunctionLibraryToolset>(MoveTemp(Entry));
		const FString ToolsetName = Toolset->GetToolsetName();
		const EClassFlags OriginalClassFlags = ToolsetClass->ClassFlags;
		ON_SCOPE_EXIT
		{
			ToolsetClass->ClassFlags = OriginalClassFlags;
			ToolsetClass->ClearGarbage();
		};

		TestTrue(TEXT("Live backing class is valid"), Toolset->IsValid());
		ToolsetClass->ClassFlags |= CLASS_NewerVersionExists;
		TestFalse(TEXT("Superseded backing class is invalid"), Toolset->IsValid());
		ToolsetClass->ClassFlags = OriginalClassFlags;
		TestTrue(TEXT("Restored backing class is valid"), Toolset->IsValid());

		ToolsetClass->MarkAsGarbage();
		TestFalse(TEXT("Garbage backing class is invalid"), Toolset->IsValid());
		TestEqual(TEXT("Invalid toolset retains its registered name"), Toolset->GetToolsetName(), ToolsetName);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FToolsetRegistryInvalidHandlerTest,
		"AIAssistant.ToolsetRegistry.Validity.RegistryGuards",
		ToolsetRegistryTest::Flags);

	bool FToolsetRegistryInvalidHandlerTest::RunTest(const FString& UnusedParameters)
	{
		TSharedPtr<FToolsetRegistry> Registry = FToolsetRegistryTestFactory::CreateForTesting();
		TSharedRef<FInvalidatableToolset> Toolset = MakeShared<FInvalidatableToolset>(TEXT("Invalidatable"));
		TSharedRef<FFakeToolset> UnaffectedToolset = MakeShared<FFakeToolset>(TEXT("Unaffected"));

		Toolset->bValid = false;
		AddExpectedError(TEXT("Cannot register invalid toolset 'Invalidatable'"));
		TestFalse(TEXT("Invalid handler cannot register"), Registry->RegisterToolset(Toolset));
		Toolset->bValid = true;
		TestTrue(TEXT("Live handler registers"), Registry->RegisterToolset(Toolset));
		TestTrue(TEXT("Unaffected handler registers"), Registry->RegisterToolset(UnaffectedToolset));
		TestEqual(TEXT("Both live schemas are advertised"), Registry->GetToolsetJsonSchemas().Num(), 2);

		Toolset->bValid = false;
		FString ErrorMessage;
		TestFalse(TEXT("Invalid handler cannot be found"),
			Registry->Find(TEXT("Invalidatable"), false, &ErrorMessage).IsValid());
		TestEqual(TEXT("Lookup reports missing toolset"), ErrorMessage, TEXT("Toolset 'Invalidatable' not found"));

		AddExpectedError(TEXT("Toolset 'Invalidatable' not found"));
		TFuture<TValueOrError<FString, FString>> Result = Registry->ExecuteTool(
			TEXT("Invalidatable.SomeTool"), TEXT("{}"));
		if (!TestTrue(TEXT("Invalid handler fails synchronously"), Result.IsReady()))
		{
			return false;
		}
		const TValueOrError<FString, FString>& ValueOrError = Result.Get();
		if (TestTrue(TEXT("Invalid handler cannot execute"), ValueOrError.HasError()))
		{
			TestEqual(TEXT("Execution reports missing toolset"),
				ValueOrError.GetError(), TEXT("Toolset 'Invalidatable' not found"));
		}

		TArray<FString> VisitedNames;
		Registry->ForEachToolset([&VisitedNames](const FString& Name, const FToolset&)
		{
			VisitedNames.Add(Name);
		});
		TestEqual(TEXT("Only one live handler is visited"), VisitedNames.Num(), 1);
		TestTrue(TEXT("Unaffected handler is visited"), VisitedNames.Contains(TEXT("Unaffected")));
		TestEqual(TEXT("Only the live schema is advertised"), Registry->GetToolsetJsonSchemas().Num(), 1);

		TSharedRef<FFakeToolset> Replacement = MakeShared<FFakeToolset>(TEXT("Invalidatable"));
		TestTrue(TEXT("Invalid handler releases its name"), Registry->RegisterToolset(Replacement));
		TestTrue(TEXT("Lookup returns the replacement"), Registry->Find(TEXT("Invalidatable")).Get() == &Replacement.Get());
		TestEqual(TEXT("Replacement schema is advertised"), Registry->GetToolsetJsonSchemas().Num(), 2);
		AddExpectedError(TEXT("Toolset 'Invalidatable' already registered."));
		TestFalse(TEXT("Live replacement still rejects duplicates"), Registry->RegisterToolset(Replacement));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FToolsetRegistryUnloadingObjectsTest,
		"AIAssistant.ToolsetRegistry.Validity.UnloadingObjects",
		ToolsetRegistryTest::Flags);

	bool FToolsetRegistryUnloadingObjectsTest::RunTest(const FString& UnusedParameters)
	{
		TSharedPtr<FToolsetRegistry> Registry = FToolsetRegistryTestFactory::CreateForTesting();
		TStrongObjectPtr<UClass> ToolsetClass(NewObject<UClass>());
		ToolsetClass->SetSuperStruct(UToolsetDefinition::StaticClass());
		const FString ToolsetName = FFunctionLibraryToolset::GetToolsetClassName(ToolsetClass.Get());
		TSharedRef<FFakeToolset> Toolset = MakeShared<FFakeToolset>(ToolsetName);
		TSharedRef<FFakeToolset> Sibling = MakeShared<FFakeToolset>(TEXT("UnloadSibling"));
		const FName OriginalPlugin("ValidityOriginalPlugin");
		const FName ReplacementPlugin("ValidityReplacementPlugin");
		TestTrue(TEXT("Toolset registered for original plugin"), Registry->RegisterToolsetForPlugin(OriginalPlugin, Toolset));
		TestTrue(TEXT("Sibling registered for original plugin"), Registry->RegisterToolsetForPlugin(OriginalPlugin, Sibling));

		int32 ChangeCount = 0;
		const FDelegateHandle ChangeHandle = Registry->OnToolsetRegistered().AddLambda([&ChangeCount]()
		{
			++ChangeCount;
		});
		ON_SCOPE_EXIT
		{
			Registry->OnToolsetRegistered().Remove(ChangeHandle);
		};

		TArray<UObject*> UnrelatedObjects = { nullptr, GetTransientPackage(), UObject::StaticClass() };
		FToolsetRegistryTestFactory::CleanupUnloadingObjectsForTesting(*Registry, MakeArrayView(UnrelatedObjects));
		TestEqual(TEXT("Unrelated objects do not notify"), ChangeCount, 0);
		TestTrue(TEXT("Unrelated objects preserve toolset"), Registry->Find(ToolsetName).IsValid());

		TArray<UObject*> UnloadingObjects = { ToolsetClass.Get(), ToolsetClass.Get() };
		FToolsetRegistryTestFactory::CleanupUnloadingObjectsForTesting(*Registry, MakeArrayView(UnloadingObjects));
		TestFalse(TEXT("Unloaded class removes its toolset"), Registry->Find(ToolsetName).IsValid());
		TestTrue(TEXT("Unrelated sibling remains registered"), Registry->Find(TEXT("UnloadSibling")).IsValid());
		TestEqual(TEXT("Cleanup broadcasts once despite duplicate objects"), ChangeCount, 1);
		FToolsetRegistryTestFactory::CleanupUnloadingObjectsForTesting(*Registry, MakeArrayView(UnloadingObjects));
		TestEqual(TEXT("Repeated cleanup does not notify"), ChangeCount, 1);

		TSharedRef<FFakeToolset> Replacement = MakeShared<FFakeToolset>(ToolsetName);
		TestTrue(TEXT("Unloaded name can register for another plugin"),
			Registry->RegisterToolsetForPlugin(ReplacementPlugin, Replacement));
		Registry->UnregisterToolsetsForPlugin(OriginalPlugin);
		TestFalse(TEXT("Original plugin still owns its sibling"), Registry->Find(TEXT("UnloadSibling")).IsValid());
		TestTrue(TEXT("Original plugin no longer owns unloaded name"),
			Registry->Find(ToolsetName).Get() == &Replacement.Get());
		Registry->UnregisterToolsetsForPlugin(ReplacementPlugin);
		TestFalse(TEXT("Replacement plugin owns the new handler"), Registry->Find(ToolsetName).IsValid());
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS

