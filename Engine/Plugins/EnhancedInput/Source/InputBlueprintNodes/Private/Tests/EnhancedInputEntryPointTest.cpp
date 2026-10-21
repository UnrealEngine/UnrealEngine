// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "BlueprintEditorLibrary.h"
#include "BlueprintEditorLibrary/BlueprintReferences.h"
#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Actor.h"
#include "InputAction.h"
#include "K2Node_EnhancedInputAction.h"
#include "K2Node_EventNodeInterface.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnhancedInputEntryPointTest, "Editor.EnhancedInput.BlueprintReferences.EntryPoint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FEnhancedInputEntryPointTest::RunTest(const FString& Parameters)
{
	const FName BlueprintName = MakeUniqueObjectName(GetTransientPackage(), UBlueprint::StaticClass(), TEXT("BP_EnhancedInputEntry"));
	UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), GetTransientPackage(), BlueprintName,
		BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
	if (!TestNotNull(TEXT("Blueprint"), Blueprint))
	{
		return false;
	}
	UEdGraph* Graph = UBlueprintEditorLibrary::FindEventGraph(Blueprint);
	UEdGraph* Function = UBlueprintEditorLibrary::AddFunctionGraph(Blueprint, TEXT("NotAnEventGraph"));
	// The palette lists assets only, so each action the test creates from lives in a package of its own.
	UPackage* ActionPackage = CreatePackage(*FString::Printf(TEXT("/Temp/EnhancedInputEntry/Pkg_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	UInputAction* Action = NewObject<UInputAction>(ActionPackage, TEXT("IA_EntryTest"), RF_Public | RF_Standalone);
	if (!TestNotNull(TEXT("event graph"), Graph) || !TestNotNull(TEXT("function graph"), Function))
	{
		return false;
	}
	check(Graph && Function);

	// The node names its own family, so the module registers nothing and the library finds the family from the class.
	const FString Family = GetDefault<UK2Node_EnhancedInputAction>()->GetReferenceFamily();
	if (!TestFalse(TEXT("the node declares a family"), Family.IsEmpty()))
	{
		return false;
	}

	// An asset named differently from its package spells its object path.
	const FString Identity = Family + Action->GetPathName();
	FString Error;
	UEdGraphNode* Node = UE::BlueprintReferences::CreateEntryPoint(*Graph, TEXT("entry ") + Identity, FVector2D::ZeroVector, Error);
	if (TestNotNull(FString::Printf(TEXT("creates %s (%s)"), *Identity, *Error), Node))
	{
		check(Node);
		TestTrue(TEXT("an enhanced input action node"), Cast<UK2Node_EnhancedInputAction>(Node) != nullptr);
		TestEqual(TEXT("reads back"), UE::BlueprintReferences::GetNodeReference(*Node), FString(TEXT("entry ")) + Identity);
	}

	TestNull(TEXT("a second creation is refused"), UE::BlueprintReferences::CreateEntryPoint(*Graph, Identity, FVector2D::ZeroVector, Error));
	TestTrue(TEXT("naming the graph"), Error.Contains(TEXT("already implemented in graph")));
	TestNull(TEXT("a reference refuses it"), UE::BlueprintReferences::CreateNodeFromReference(*Graph, Identity, FVector2D::ZeroVector, Error));
	TestTrue(TEXT("and names the creator"), Error.Contains(GET_FUNCTION_NAME_CHECKED(UBlueprintEditorLibrary, CreateEntryPoint).ToString()));
	TestNull(TEXT("an event graph is required"), UE::BlueprintReferences::CreateEntryPoint(*Function, Identity, FVector2D::ZeroVector, Error));
	TestTrue(TEXT("and named"), Error.Contains(TEXT("event graph")));
	TestNull(TEXT("the bare path is not an entry point"), UE::BlueprintReferences::CreateEntryPoint(*Graph, Action->GetPathName(), FVector2D::ZeroVector, Error));
	TestNull(TEXT("a missing asset is refused"), UE::BlueprintReferences::CreateEntryPoint(*Graph, Family + TEXT("/Game/NoSuchInputAction.NoSuchInputAction"), FVector2D::ZeroVector, Error));
	TestTrue(TEXT("naming the input"), Error.Contains(TEXT("NoSuchInputAction")));
	UInputAction* Transient = NewObject<UInputAction>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UInputAction::StaticClass(), TEXT("IA_EntryTransient")));
	TestNull(TEXT("an action the palette does not list is refused"), UE::BlueprintReferences::CreateEntryPoint(*Graph, Family + Transient->GetPathName(), FVector2D::ZeroVector, Error));
	TestTrue(TEXT("saying the palette does not list it"), Error.Contains(Transient->GetName()) && Error.Contains(TEXT("palette")));

	// An asset named after its package spells the package, so its object path is the same entry point.
	const FString PackagePath = FString::Printf(TEXT("/Temp/EnhancedInputEntry/IA_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	UPackage* Package = CreatePackage(*PackagePath);
	UInputAction* Named = NewObject<UInputAction>(Package, FName(*FPackageName::GetShortName(PackagePath)), RF_Public | RF_Standalone);
	const FString NamedIdentity = Family + PackagePath;
	UEdGraphNode* NamedNode = UE::BlueprintReferences::CreateEntryPoint(*Graph, TEXT("entry ") + NamedIdentity, FVector2D::ZeroVector, Error);
	if (TestNotNull(FString::Printf(TEXT("creates %s (%s)"), *NamedIdentity, *Error), NamedNode))
	{
		check(NamedNode);
		TestEqual(TEXT("reads back the package path"), UE::BlueprintReferences::GetNodeReference(*NamedNode), FString(TEXT("entry ")) + NamedIdentity);

		const IK2Node_EventNodeInterface* NodeInterface = Cast<IK2Node_EventNodeInterface>(NamedNode);
		if (TestNotNull(TEXT("the node names itself"), NodeInterface))
		{
			check(NodeInterface);
			TestEqual(TEXT("with the package path"), NodeInterface->GetReferenceIdentity(), NamedIdentity);
			FString CanonicalError;
			TestEqual(TEXT("the object path canonicalizes to it"),
				NodeInterface->CanonicalizeReferenceIdentity(Family + Named->GetPathName(), CanonicalError),
				NamedIdentity);
			TestTrue(TEXT("a missing asset canonicalizes to nothing and says why"),
				NodeInterface->CanonicalizeReferenceIdentity(Family + TEXT("/Game/NoSuchInputAction"), CanonicalError).IsEmpty() && CanonicalError.Contains(TEXT("NoSuchInputAction")));

			UK2Node_EnhancedInputAction* Fresh = NewObject<UK2Node_EnhancedInputAction>(Graph);
			TestTrue(TEXT("a fresh node is unnamed"), Fresh->GetReferenceIdentity().IsEmpty());
			TestTrue(TEXT("a fresh node configures from the identity"), Fresh->InitializeFromReferenceIdentity(NamedIdentity, CanonicalError));
			TestTrue(TEXT("onto the same asset"), Fresh->InputAction == Named && Fresh->GetReferenceIdentity() == NamedIdentity);
		}
	}
	// Only a spelling that must resolve to the asset belongs here; a spelling that resolves to nothing would pass for the wrong reason.
	UEdGraphNode* ObjectPathNode = UE::BlueprintReferences::CreateEntryPoint(*Graph, Family + Named->GetPathName(), FVector2D::ZeroVector, Error);
	TestNull(TEXT("the object path of the asset is refused"), ObjectPathNode);
	TestTrue(TEXT("as a duplicate"), Error.Contains(TEXT("already implemented in graph")));
	Named->ClearFlags(RF_Standalone);
	Package->MarkAsGarbage();
	Action->ClearFlags(RF_Standalone);
	ActionPackage->MarkAsGarbage();

	Blueprint->ClearFlags(RF_Standalone);
	Blueprint->MarkAsGarbage();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
