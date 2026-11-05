// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

// ControlRig only takes a dependency on RigVMDeveloper in editor builds, so the model headers below
// are not on the include path otherwise.
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Misc/FrameNumber.h"
#include "Misc/ScopeExit.h"
#include "RigVMCore/RigVMDispatchFactory.h"
#include "RigVMCore/RigVMRegistry.h"
#include "RigVMCore/RigVMTemplate.h"
#include "RigVMModel/Nodes/RigVMTemplateNode.h"
#include "RigVMModel/RigVMController.h"
#include "RigVMModel/RigVMGraph.h"
#include "RigVMModel/RigVMSchema.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "Units/Core/RigUnit_UserData.h"

namespace UE::ControlRig::Private
{
	// Stands in for the user defined struct that goes missing in UE-391917. FFrameNumber is a
	// reflected USTRUCT holding a single int32, and RigVM does not register it as a type on its own,
	// so the test owns its whole lifetime in the shared registry. Removing a type that other loaded
	// assets are resolved against would invalidate their permutations too.
	static UScriptStruct* GetRemovableStruct()
	{
		return TBaseStructure<FFrameNumber>::Get();
	}

	// A throwaway graph and controller. Both are rooted because the controller edits the graph
	// through UObject references and a collection in the middle of the test would take it down.
	struct FTemplateNodeFixture
	{
		FTemplateNodeFixture()
			: Graph(NewObject<URigVMGraph>(GetTransientPackage(), NAME_None, RF_Transient))
			, Controller(NewObject<URigVMController>(GetTransientPackage(), NAME_None, RF_Transient))
		{
			Graph->AddToRoot();
			Controller->AddToRoot();

			// GetSchema returns null until a class is set, and the node creation below goes through
			// the schema to decide what is allowed.
			Controller->SetSchemaClass(URigVMSchema::StaticClass());
			Controller->SetGraph(Graph);
		}

		~FTemplateNodeFixture()
		{
			Controller->RemoveFromRoot();
			Graph->RemoveFromRoot();
		}

		URigVMGraph* Graph;
		URigVMController* Controller;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FControlRigUserDataDispatchAfterTypeRemoval, "Animation.ControlRig.UserData.DispatchAfterTypeRemoval", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// UE-391917: deleting a user defined struct, or migrating content that contains one, broadcasts a
// registry change while a rig that resolved a Get User Data node to that struct is still loaded.
// FRigVMClient::RefreshAllModels re-resolves the node, FRigVMTemplate::GetTypesForPermutation can no
// longer produce a full type map, and the partial map reached
// FRigDispatch_GetUserData::GetDispatchFunctionImpl, whose FindChecked calls assert with
// "Assertion failed: Pair != nullptr [Map.h.inl] [Line: 638]".
//
// Note that GetOrCreateDispatchFunction_NoLock calls GetPermutationNameImpl directly, bypassing the
// argument count guard in GetPermutationName_NoLock - so nothing between the template and the
// factory rejects the partial map on its own.
//
// Driving this from the editor means catching a narrow window: RefreshAllModels only re-resolves a
// node that has no wildcard pins *and* a null resolved function at the same moment, which is why
// the ticket is still marked Unconfirmed after 364 reported occurrences. Removing the type from the
// registry directly puts the node in that state with no asset, migration or UI work.
bool FControlRigUserDataDispatchAfterTypeRemoval::RunTest(const FString& Parameters)
{
	using namespace UE::ControlRig::Private;

	FRigVMRegistry& Registry = FRigVMRegistry::Get();

	UScriptStruct* RemovableStruct = GetRemovableStruct();
	if (!TestNotNull(TEXT("Stand-in struct is reflected"), RemovableStruct))
	{
		return false;
	}

	const FRigVMTemplateArgumentType RemovableType(RemovableStruct);

	// Guard against a vacuous pass. If something else already registered this type then the removal
	// below would disturb state the test does not own, and a clean run would not mean what it
	// claims.
	if (!TestTrue(TEXT("Stand-in struct is unregistered before the test runs"), Registry.GetTypeIndex(RemovableType) == INDEX_NONE))
	{
		return false;
	}

	ON_SCOPE_EXIT
	{
		// Leave the shared registry as we found it whichever way the test exits. The type was absent
		// beforehand, so restoring means taking it back out.
		const TRigVMTypeIndex LeftoverTypeIndex = Registry.GetTypeIndex(RemovableType);
		if (LeftoverTypeIndex != INDEX_NONE)
		{
			Registry.RemoveType(LeftoverTypeIndex);
		}
	};

	const TRigVMTypeIndex TypeIndex = Registry.FindOrAddType(RemovableType);
	if (!TestTrue(TEXT("Stand-in struct was registered as a RigVM type"), TypeIndex != INDEX_NONE))
	{
		return false;
	}

	const FRigVMDispatchFactory* Factory = Registry.FindDispatchFactory(
		FRigVMDispatchFactory::GetFactoryName(FRigDispatch_GetUserData::StaticStruct()));
	if (!TestNotNull(TEXT("Get User Data dispatch factory is registered"), Factory))
	{
		return false;
	}

	const FRigVMTemplate* Template = Factory->GetTemplate();
	if (!TestNotNull(TEXT("Get User Data template exists"), Template))
	{
		return false;
	}

	FTemplateNodeFixture Fixture;

	URigVMTemplateNode* Node = Fixture.Controller->AddTemplateNode(
		Template->GetNotation(), FVector2D::ZeroVector, TEXT("GetUserData"), false, false);
	if (!TestNotNull(TEXT("Get User Data node was added"), Node))
	{
		return false;
	}

	// Mirrors FRigDispatch_GetUserData::ArgDefaultName, which is protected on the factory.
	URigVMPin* DefaultPin = Node->FindPin(TEXT("Default"));
	if (!TestNotNull(TEXT("Node has a Default pin"), DefaultPin))
	{
		return false;
	}

	// OnNewArgumentType drives Default and Result from the same type index, so resolving one pin
	// resolves the node.
	if (!TestTrue(TEXT("Default pin resolved to the stand-in struct"),
		Fixture.Controller->ResolveWildCardPin(DefaultPin, TypeIndex, false, false)))
	{
		return false;
	}

	// Both of these are preconditions of the branch in FRigVMClient::RefreshAllModels that reaches
	// the crash. If the node were still wildcarded, or had never resolved a function, the call below
	// would take a different path and the test would pass without exercising anything.
	if (!TestFalse(TEXT("Node has no wildcard pins before the type is removed"), Node->HasWildCardPin()))
	{
		return false;
	}
	if (!TestNotNull(TEXT("Node has a resolved function before the type is removed"), Node->GetResolvedFunction()))
	{
		return false;
	}

	// What FRigVMRegistry_RWLock::OnAssetRemoved does once the asset registry reports the struct's
	// package as deleted.
	if (!TestTrue(TEXT("Stand-in struct type was removed from the registry"), Registry.RemoveType(TypeIndex)))
	{
		return false;
	}

	// The soft failure reports through URigVMController, which logs at Error. Expect it rather than
	// silencing reporting, so the message stays covered.
	AddExpectedError(TEXT("has an incomplete type map"), EAutomationExpectedErrorFlags::Contains, 0);

	// Before the fix this asserted inside FRigDispatch_GetUserData::GetDispatchFunctionImpl.
	const bool bResolved = Fixture.Controller->FullyResolveTemplateNode(Node, INDEX_NONE, false);
	TestFalse(TEXT("Resolving a node whose type was removed fails instead of asserting"), bResolved);

	// The node also has to be left in a clean unresolved state rather than a half resolved one, so
	// the next refresh soft-fails the same way instead of tripping over the leftovers. Note that
	// GetResolvedFunction is not the way to observe this: it memoizes CachedFunction, which was
	// already populated above and is not cleared by the reset.
	const bool bResolvedAgain = Fixture.Controller->FullyResolveTemplateNode(Node, INDEX_NONE, false);
	TestFalse(TEXT("Resolving the same node a second time also fails cleanly"), bResolvedAgain);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
