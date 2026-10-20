// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

#include "BindableValueFunctionTests.h"
#include "UAFTestsUtilities.h"
#include "UAFTestBlueprintLibrary.h"
#include "FunctionReferenceTestTypes.h"
#include "CQTest.h"

#include "AnimNextFunctionReference.h"
#include "AnimNextRigVMAsset.h"
#include "BindingPropertyUtils.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodes/UAFCallFunctionNode.h"
#include "UAF/AnimNodes/UAFTwoWayBlendNode.h"
#include "Param/ParamCompatibility.h"
#include "Param/ParamUtils.h"
#include "RigVMCore/RigVMGraphFunctionDefinition.h"
#include "BindableValue/UAFBindableTypes.h"
#include "BindableValue/UAFPropertyBinding.h"
#include "Graph/AnimNextAnimationGraph.h"
#include "Module/AnimNextModule.h"
#include "Module/AnimNextModuleFactory.h"
#include "Script/UAFRigVMComponent.h"
#include "UAFAssetInstance.h"
#include "UAFBindableArrayTestTypes.h"
#include "UAFBindableBitfieldTestTypes.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "UncookedOnlyUtils.h"

// Enables the characterization test that pins the pre-fix bitfield-bool sub-property behavior.
// It must pass against the unfixed resolver and fail against the fixed one; off by default.
#ifndef UAF_TEST_BITFIELD_BOOL_PREFIX_BEHAVIOR
#define UAF_TEST_BITFIELD_BOOL_PREFIX_BEHAVIOR 0
#endif

// ---------------------------------------------------------------------------
// Test fixture — friend of FUAFAssetInstance for accessing protected members
// ---------------------------------------------------------------------------

namespace UE::UAF::Tests
{

struct FUAFBindingTestFixture
{
	static void InitInstanceFromAsset(FUAFAssetInstance& InInstance, const UUAFRigVMAsset* InAsset)
	{
		InInstance.Asset = InAsset;
		InInstance.InitializeVariables();
		InInstance.CopyDefaultComponents();
		InInstance.BindDefaultComponents();
		// Ensure the RigVM component exists — it may not be in the asset's default
		// components, so GetComponent lazily creates it and calls OnBindToInstance
		// which sets up the VM, execution context, and external variable runtime data.
		[[maybe_unused]] FUAFRigVMComponent& RigVMComponent = InInstance.GetOrAddComponent<FUAFRigVMComponent>();
	}
};

} // namespace UE::UAF::Tests

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

namespace
{

using FFixture = UE::UAF::Tests::FUAFBindingTestFixture;

UUAFSystem* CreateAssetWithParameterlessFunction(
	const FString& InFunctionName,
	const FString& InReturnCPPType,
	const FString& InDefaultValue,
	const FName& InReturnCPPTypeObjectPath = NAME_None)
{
	UUAFSystem* Asset = CastChecked<UUAFSystem>(
		UAFTestsUtilities::CreateFactoryObject(
			NewObject<UUAFSystemFactory>(GetTransientPackage()),
			UUAFSystem::StaticClass()));

	URigVMLibraryNode* FuncNode = UAFTestsUtilities::AddFunctionNode(Asset, InFunctionName);
	UAFTestsUtilities::AddPin(Asset, FuncNode, ERigVMPinDirection::Output,
		TEXT("ReturnValue"), InReturnCPPType, InReturnCPPTypeObjectPath, InDefaultValue);

	// Mark the function as public so BuildFunctionHeadersContext includes it and
	// BuildFunctionWrapperEvents creates the proper wrapper entry + external variables.
	UUAFTestBlueprintLibrary::MarkFunctionAsPublic(Asset, FName(InFunctionName));

	// Recompile — now the function is public, BuildFunctionWrapperEvents will create
	// wrapper events with external variables, populating FunctionData on the asset.
	UUAFTestBlueprintLibrary::RecompileVM(Asset);

	return Asset;
}

/** Creates a binding using EventName only (no GUID) — for backward compat testing. */
FUAFPropertyBinding MakeFunctionBinding(FName InFunctionName, const UUAFRigVMAsset* InAsset)
{
	FUAFPropertyBinding Binding;
	Binding.SourceType = EUAFBindingSourceType::Function;
	Binding.FunctionCall = FUAFFunctionCall(FAnimNextFunctionReference::FromEventName(UE::UAF::UncookedOnly::FUtils::MakeFunctionWrapperEventFName(InFunctionName), InAsset));
	return Binding;
}

/** Creates a binding using GUID + EventName (rename-robust). */
FUAFPropertyBinding MakeFunctionBindingWithGuid(FName InFunctionName, const UUAFRigVMAsset* InAsset)
{
	FUAFPropertyBinding Binding;
	Binding.SourceType = EUAFBindingSourceType::Function;

	FGuid FunctionGuid = UUAFTestBlueprintLibrary::GetFunctionGuid(InAsset, InFunctionName);

	// Build the reference with GUID via a temporary header
	FRigVMGraphFunctionHeader TempHeader;
	TempHeader.Name = InFunctionName;
	TempHeader.LibraryPointer = FRigVMGraphFunctionIdentifier(FSoftObjectPath(), FString(), FunctionGuid);
	Binding.FunctionCall = FUAFFunctionCall(FAnimNextFunctionReference::FromHeader(TempHeader, InAsset));

	return Binding;
}

/** Builds a minimal FRigVMGraphFunctionHeader with a single output argument of the given type. */
FRigVMGraphFunctionHeader MakeTestFunctionHeader(FName InCPPType, UObject* InCPPTypeObject = nullptr)
{
	FRigVMGraphFunctionHeader Header;
	Header.Name = TEXT("TestFunc");

	// Add execute context argument (always present, should be ignored by filters)
	FRigVMGraphFunctionArgument ExecArg;
	ExecArg.Name = TEXT("ExecuteContext");
	ExecArg.CPPType = TEXT("FAnimNextExecuteContext");
	ExecArg.Direction = ERigVMPinDirection::IO;
	Header.Arguments.Add(ExecArg);

	// Add output argument (return value)
	FRigVMGraphFunctionArgument OutputArg;
	OutputArg.Name = TEXT("ReturnValue");
	OutputArg.CPPType = InCPPType;
	OutputArg.CPPTypeObject = InCPPTypeObject;
	OutputArg.Direction = ERigVMPinDirection::Output;
	Header.Arguments.Add(OutputArg);

	return Header;
}

/** Resolves the real header for a function on the asset via the editor-data name lookup. */
FRigVMGraphFunctionHeader ResolveHeaderByName(FName InFunctionName, const UUAFRigVMAsset* InAsset)
{
	const FAnimNextFunctionReference NameReference = FAnimNextFunctionReference::FromEventName(
		UE::UAF::UncookedOnly::FUtils::MakeFunctionWrapperEventFName(InFunctionName), InAsset);
	return UE::UAF::UncookedOnly::FUtils::ResolveFunctionHeader(NameReference);
}

/** Builds a reference stamped with the legacy variant Guid, as FromHeader did before UE-387884 was fixed. */
FAnimNextFunctionReference MakeStaleVariantGuidReference(const FRigVMGraphFunctionHeader& InHeader, const UUAFRigVMAsset* InAsset)
{
	FRigVMGraphFunctionHeader StaleHeader = InHeader;
	StaleHeader.LibraryPointer = FRigVMGraphFunctionIdentifier(FSoftObjectPath(), FString(), InHeader.Variant.Guid);
	return FAnimNextFunctionReference::FromHeader(StaleHeader, InAsset);
}

/** Tests return type compatibility using the same check as the function picker filter. */
bool IsReturnTypeCompatible(const FAnimNextParamType& InTargetType, FName InReturnCPPType, UObject* InCPPTypeObject = nullptr)
{
	FRigVMTemplateArgumentType RigVMArgType(InReturnCPPType, InCPPTypeObject);
	FAnimNextParamType ReturnType = FAnimNextParamType::FromRigVMTemplateArgument(RigVMArgType);
	return UE::UAF::FParamUtils::GetCompatibility(InTargetType, ReturnType).IsCompatibleWithDataLoss();
}

const FName BitfieldBoolVariableName(TEXT("BitfieldBools"));

/** Creates an asset hosting one FUAFBitfieldBoolTestStruct variable. */
UUAFSystem* CreateAssetWithBitfieldBoolVariable()
{
	UUAFSystem* Asset = CastChecked<UUAFSystem>(
		UAFTestsUtilities::CreateFactoryObject(
			NewObject<UUAFSystemFactory>(GetTransientPackage()),
			UUAFSystem::StaticClass()));
	UAFTestsUtilities::AddVariable(Asset, FAnimNextParamType::GetType<FUAFBitfieldBoolTestStruct>(), BitfieldBoolVariableName.ToString());
	UUAFTestBlueprintLibrary::RecompileVM(Asset);
	return Asset;
}

/** Every bit set to !bValue except InMember, so a neighboring bit leaking into the read is visible. */
FUAFBitfieldBoolTestStruct MakeBitfieldBools(FName InMember, bool bValue)
{
	FUAFBitfieldBoolTestStruct Bits;
	Bits.bLow = Bits.bMid = Bits.bHigh = !bValue;
	Bits.bWide0 = Bits.bWide1 = Bits.bWide2 = Bits.bWide3 = Bits.bWide4 = !bValue;
	Bits.bWide5 = Bits.bWide6 = Bits.bWide7 = Bits.bWide8 = Bits.bWide9 = !bValue;
	if (InMember == TEXT("bLow")) { Bits.bLow = bValue; }
	else if (InMember == TEXT("bMid")) { Bits.bMid = bValue; }
	else if (InMember == TEXT("bHigh")) { Bits.bHigh = bValue; }
	else if (InMember == TEXT("bWide9")) { Bits.bWide9 = bValue; }
	return Bits;
}

/**
 * Stores InBits in the variable and resolves an FBindableBool sub-property binding to InMember.
 * Returns the raw byte of the resolved bool: a correct read is exactly 0 or 1. The constant is set
 * to the opposite of the expected value so a silently ignored binding cannot pass either.
 */
uint8 ResolveBitfieldBoolRaw(FUAFAssetInstance& InInstance, const UUAFRigVMAsset* InAsset, FName InMember, const FUAFBitfieldBoolTestStruct& InBits, bool bExpected)
{
	const FAnimNextVariableReference Reference = FAnimNextVariableReference::FromName(BitfieldBoolVariableName, InAsset);
	if (InInstance.SetVariable(Reference, InBits) != EPropertyBagResult::Success)
	{
		return 0xFF;
	}

	FUAFPropertyBinding Binding;
	Binding.SourceType = EUAFBindingSourceType::SubProperty;
	Binding.SourceVariable = Reference;
	Binding.SubPropertyPath.FromString(InMember.ToString());

	FBindableBool Field;
	Field.SetConstantValue(!bExpected);
	Field.SetBinding(MoveTemp(Binding));

	const bool bResolved = Field.GetValue(&InInstance);
	uint8 Raw = 0;
	FMemory::Memcpy(&Raw, &bResolved, sizeof(Raw));
	return Raw;
}

/** Creates an asset hosting one variable of InType, recompiled so instances pick it up. */
UUAFSystem* CreateAssetWithVariable(const FAnimNextParamType& InType, FName InName)
{
	UUAFSystem* Asset = CastChecked<UUAFSystem>(
		UAFTestsUtilities::CreateFactoryObject(
			NewObject<UUAFSystemFactory>(GetTransientPackage()),
			UUAFSystem::StaticClass()));
	UAFTestsUtilities::AddVariable(Asset, InType, InName.ToString());
	UUAFTestBlueprintLibrary::RecompileVM(Asset);
	return Asset;
}

FUAFPropertyBinding MakeVariableSourceBinding(EUAFBindingSourceType InSourceType, FName InVariableName, const UUAFRigVMAsset* InAsset, const TCHAR* InSubPropertyPath = nullptr)
{
	FUAFPropertyBinding Binding;
	Binding.SourceType = InSourceType;
	Binding.SourceVariable = FAnimNextVariableReference::FromName(InVariableName, InAsset);
	if (InSubPropertyPath != nullptr)
	{
		Binding.SubPropertyPath.FromString(InSubPropertyPath);
	}
	return Binding;
}

/** Stable, always-loaded objects to fill object arrays with (class objects resolve by path on load). */
TArray<TObjectPtr<UObject>> MakeTestObjectList()
{
	return { UObject::StaticClass(), UUAFSystem::StaticClass(), UPackage::StaticClass() };
}

/**
 * Runs InCheck once per binding source, each time with a binding to a source that holds InSource.*InMember: a variable of
 * the member's type, the member itself as a sub-property of a struct variable, and a function returning it
 * (InFunctionDefault is the return value as pin text). A conversion must give the same result for all three.
 */
template<typename MemberType>
void ForEachBindingSource(FAutomationTestBase& InTestRunner, const FUAFConversionSourceStruct& InSource, MemberType FUAFConversionSourceStruct::* InMember,
	const TCHAR* InMemberName, const TCHAR* InReturnCPPType, const TCHAR* InFunctionDefault, const TCHAR* InReturnTypeObjectPath,
	TFunctionRef<void(const TCHAR* /*SourceName*/, const FUAFPropertyBinding& /*Binding*/, FUAFAssetInstance& /*Instance*/)> InCheck)
{
	const FName VariableName(TEXT("Source"));
	{
		UUAFSystem* Asset = CreateAssetWithVariable(FAnimNextParamType::GetType<MemberType>(), VariableName);
		FUAFAssetInstance Instance;
		FFixture::InitInstanceFromAsset(Instance, Asset);
		if (Instance.SetVariable(FAnimNextVariableReference::FromName(VariableName, Asset), InSource.*InMember) != EPropertyBagResult::Success)
		{
			InTestRunner.AddError(FString::Printf(TEXT("Could not set the '%s' source variable"), InMemberName));
			return;
		}
		InCheck(TEXT("variable"), MakeVariableSourceBinding(EUAFBindingSourceType::Variable, VariableName, Asset), Instance);
	}
	{
		UUAFSystem* Asset = CreateAssetWithVariable(FAnimNextParamType::GetType<FUAFConversionSourceStruct>(), VariableName);
		FUAFAssetInstance Instance;
		FFixture::InitInstanceFromAsset(Instance, Asset);
		if (Instance.SetVariable(FAnimNextVariableReference::FromName(VariableName, Asset), InSource) != EPropertyBagResult::Success)
		{
			InTestRunner.AddError(TEXT("Could not set the source struct variable"));
			return;
		}
		InCheck(TEXT("sub-property"), MakeVariableSourceBinding(EUAFBindingSourceType::SubProperty, VariableName, Asset, InMemberName), Instance);
	}
	{
		UUAFSystem* Asset = CreateAssetWithParameterlessFunction(TEXT("GetSource"), InReturnCPPType, InFunctionDefault,
			InReturnTypeObjectPath ? FName(InReturnTypeObjectPath) : FName(NAME_None));
		FUAFAssetInstance Instance;
		FFixture::InitInstanceFromAsset(Instance, Asset);
		InCheck(TEXT("function"), MakeFunctionBinding(TEXT("GetSource"), Asset), Instance);
	}
}

} // anonymous namespace

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

TEST_CLASS(FBindableValueFunctionTests, "Animation.UAF.Functional")
{
	// An asset in a non-transient package, which later asset registry queries must not see
	UUAFTestCreateObjectOnTagQueryAsset* TagQueryAsset = nullptr;

	AFTER_EACH()
	{
		if (TagQueryAsset != nullptr)
		{
			TagQueryAsset->ClearFlags(RF_Public | RF_Standalone);
			TagQueryAsset->MarkAsGarbage();
			TagQueryAsset = nullptr;
		}
	}

	TEST_METHOD(FBindableFloat_FunctionBinding_ResolvesReturnValue)
	{
		TestCommandBuilder
			.Do(TEXT("Create asset, compile, and verify function binding resolves float"), [&]()
			{
				UUAFSystem* Asset = CreateAssetWithParameterlessFunction(
					TEXT("GetFloat"), TEXT("float"), TEXT("42.0"));
				ASSERT_THAT(IsNotNull(Asset));
				ASSERT_THAT(IsNotNull(Asset->GetRigVM()));

				FUAFAssetInstance Instance;
				FFixture::InitInstanceFromAsset(Instance, Asset);

				FBindableFloat Field;
				Field.SetConstantValue(0.0f);
				Field.SetBinding(MakeFunctionBinding(TEXT("GetFloat"), Asset));

				const float Result = Field.GetValue(&Instance);
				ASSERT_THAT(IsNear(Result, 42.0f, UE_KINDA_SMALL_NUMBER));
			});
	}

	TEST_METHOD(FBindableBool_FunctionBinding_ResolvesReturnValue)
	{
		TestCommandBuilder
			.Do(TEXT("Create asset, compile, and verify function binding resolves bool"), [&]()
			{
				UUAFSystem* Asset = CreateAssetWithParameterlessFunction(
					TEXT("GetBool"), TEXT("bool"), TEXT("true"));
				ASSERT_THAT(IsNotNull(Asset));

				FUAFAssetInstance Instance;
				FFixture::InitInstanceFromAsset(Instance, Asset);

				FBindableBool Field;
				Field.SetConstantValue(false);
				Field.SetBinding(MakeFunctionBinding(TEXT("GetBool"), Asset));

				ASSERT_THAT(IsTrue(Field.GetValue(&Instance)));
			});
	}

	TEST_METHOD(FBindableInt32_FunctionBinding_ResolvesReturnValue)
	{
		TestCommandBuilder
			.Do(TEXT("Create asset, compile, and verify function binding resolves int32"), [&]()
			{
				UUAFSystem* Asset = CreateAssetWithParameterlessFunction(
					TEXT("GetInt"), TEXT("int32"), TEXT("99"));
				ASSERT_THAT(IsNotNull(Asset));

				FUAFAssetInstance Instance;
				FFixture::InitInstanceFromAsset(Instance, Asset);

				FBindableInt32 Field;
				Field.SetConstantValue(0);
				Field.SetBinding(MakeFunctionBinding(TEXT("GetInt"), Asset));

				ASSERT_THAT(AreEqual(99, Field.GetValue(&Instance)));
			});
	}
	TEST_METHOD(FBindableFloat_FunctionBinding_OverridesConstantValue)
	{
		TestCommandBuilder
			.Do(TEXT("Verify function binding takes precedence over ConstantValue"), [&]()
			{
				UUAFSystem* Asset = CreateAssetWithParameterlessFunction(
					TEXT("GetFloat"), TEXT("float"), TEXT("42.0"));
				ASSERT_THAT(IsNotNull(Asset));

				FUAFAssetInstance Instance;
				FFixture::InitInstanceFromAsset(Instance, Asset);

				FBindableFloat Field;
				Field.SetConstantValue(999.0f);
				Field.SetBinding(MakeFunctionBinding(TEXT("GetFloat"), Asset));

				// Function result (42.0) should override ConstantValue (999.0)
				ASSERT_THAT(IsNear(Field.GetValue(&Instance), 42.0f, UE_KINDA_SMALL_NUMBER));
			});
	}

	TEST_METHOD(FBindableFloat_FunctionBinding_InvalidEventNameFallsBack)
	{
		TestCommandBuilder
			.Do(TEXT("Verify invalid function event name falls back to ConstantValue"), [&]()
			{
				UUAFSystem* Asset = CreateAssetWithParameterlessFunction(
					TEXT("GetFloat"), TEXT("float"), TEXT("42.0"));
				ASSERT_THAT(IsNotNull(Asset));

				FUAFAssetInstance Instance;
				FFixture::InitInstanceFromAsset(Instance, Asset);

				FBindableFloat Field;
				Field.SetConstantValue(999.0f);

				// Use a bogus event name that doesn't exist
				FUAFPropertyBinding Binding;
				Binding.SourceType = EUAFBindingSourceType::Function;
				Binding.FunctionCall = FUAFFunctionCall(FAnimNextFunctionReference::FromEventName(UE::UAF::UncookedOnly::FUtils::MakeFunctionWrapperEventFName(TEXT("NonExistentFunction")), Asset));
				Field.SetBinding(MoveTemp(Binding));

				// Should fall back to ConstantValue since function handle is invalid
				ASSERT_THAT(IsNear(Field.GetValue(&Instance), 999.0f, UE_KINDA_SMALL_NUMBER));
			});
	}

	// TODO: Add end-to-end test for functions with input variable arguments once the test
	// infrastructure supports full instance initialization with internal wrapper variables.
	// The runtime fix (ArgIndices.Last() + >= 1) and UI filter fix (skip bIsInputVariable)
	// are validated by manual editor testing with real system functions.

	// -----------------------------------------------------------------------
	// GUID-based function reference tests
	// -----------------------------------------------------------------------

	TEST_METHOD(FBindableFloat_GuidBinding_ResolvesAfterEventNameChange)
	{
		TestCommandBuilder
			.Do(TEXT("Verify GUID-based lookup works even when EventName is stale (simulates rename)"), [&]()
			{
				UUAFSystem* Asset = CreateAssetWithParameterlessFunction(
					TEXT("GetFloat"), TEXT("float"), TEXT("42.0"));
				ASSERT_THAT(IsNotNull(Asset));

				FUAFAssetInstance Instance;
				FFixture::InitInstanceFromAsset(Instance, Asset);

				// Create a GUID-based binding, then corrupt the EventName to simulate rename
				FUAFPropertyBinding Binding = MakeFunctionBindingWithGuid(TEXT("GetFloat"), Asset);
				// Override the EventName with a stale/wrong name
				FAnimNextFunctionReference StaleRef = FAnimNextFunctionReference::FromEventName(UE::UAF::UncookedOnly::FUtils::MakeFunctionWrapperEventFName(TEXT("OldName")), Asset);
				// But keep the GUID from the original — build a reference with correct GUID + wrong EventName
				FRigVMGraphFunctionHeader HeaderWithStaleEvent;
				HeaderWithStaleEvent.Name = TEXT("OldName"); // wrong name
				HeaderWithStaleEvent.LibraryPointer = FRigVMGraphFunctionIdentifier(FSoftObjectPath(), FString(), UUAFTestBlueprintLibrary::GetFunctionGuid(Asset, TEXT("GetFloat")));
				Binding.FunctionCall = FUAFFunctionCall(FAnimNextFunctionReference::FromHeader(HeaderWithStaleEvent, Asset));

				FBindableFloat Field;
				Field.SetConstantValue(0.0f);
				Field.SetBinding(MoveTemp(Binding));

				// GUID lookup should find the function even though EventName is wrong
				ASSERT_THAT(IsNear(Field.GetValue(&Instance), 42.0f, UE_KINDA_SMALL_NUMBER));
			});
	}

	TEST_METHOD(FBindableFloat_EventNameFallback_WorksWithoutGuid)
	{
		TestCommandBuilder
			.Do(TEXT("Verify EventName fallback works when GUID is invalid (backward compat)"), [&]()
			{
				UUAFSystem* Asset = CreateAssetWithParameterlessFunction(
					TEXT("GetFloat"), TEXT("float"), TEXT("42.0"));
				ASSERT_THAT(IsNotNull(Asset));

				FUAFAssetInstance Instance;
				FFixture::InitInstanceFromAsset(Instance, Asset);

				// Create binding with EventName only (no GUID) — simulates old serialized data
				FBindableFloat Field;
				Field.SetConstantValue(0.0f);
				Field.SetBinding(MakeFunctionBinding(TEXT("GetFloat"), Asset));

				// Should resolve via EventName fallback
				ASSERT_THAT(IsNear(Field.GetValue(&Instance), 42.0f, UE_KINDA_SMALL_NUMBER));
			});
	}

	// -----------------------------------------------------------------------
	// Stale variant Guid re-stamp tests (UE-387884)
	// -----------------------------------------------------------------------

	TEST_METHOD(ResolveFunctionHeader_VariantGuidReference_Resolves)
	{
		TestCommandBuilder
			.Do(TEXT("A reference holding the legacy variant Guid still resolves to the function header"), [&]()
			{
				UUAFSystem* Asset = CreateAssetWithParameterlessFunction(
					TEXT("GetFloat"), TEXT("float"), TEXT("42.0"));
				ASSERT_THAT(IsNotNull(Asset));

				const FRigVMGraphFunctionHeader Header = ResolveHeaderByName(TEXT("GetFloat"), Asset);
				ASSERT_THAT(IsTrue(Header.IsValid()));
				ASSERT_THAT(IsTrue(Header.Variant.Guid.IsValid()));
				ASSERT_THAT(IsTrue(Header.Variant.Guid != Header.LibraryPointer.GetGuid()));

				const FAnimNextFunctionReference StaleReference = MakeStaleVariantGuidReference(Header, Asset);
				const FRigVMGraphFunctionHeader ResolvedHeader = UE::UAF::UncookedOnly::FUtils::ResolveFunctionHeader(StaleReference);
				ASSERT_THAT(IsTrue(ResolvedHeader.IsValid()));
				ASSERT_THAT(AreEqual(FName(TEXT("GetFloat")), ResolvedHeader.Name));
			});
	}

	TEST_METHOD(ReStampStaleFunctionReferenceGuid_VariantGuid_ReStampsToIdentityGuid)
	{
		TestCommandBuilder
			.Do(TEXT("Re-stamping rewrites a legacy variant Guid to the identity Guid, exactly once"), [&]()
			{
				UUAFSystem* Asset = CreateAssetWithParameterlessFunction(
					TEXT("GetFloat"), TEXT("float"), TEXT("42.0"));
				ASSERT_THAT(IsNotNull(Asset));

				const FRigVMGraphFunctionHeader Header = ResolveHeaderByName(TEXT("GetFloat"), Asset);
				ASSERT_THAT(IsTrue(Header.IsValid()));
				ASSERT_THAT(IsTrue(Header.Variant.Guid.IsValid()));

				FAnimNextFunctionReference Reference = MakeStaleVariantGuidReference(Header, Asset);
				ASSERT_THAT(AreEqual(Header.Variant.Guid, Reference.GetFunctionGuid()));

				ASSERT_THAT(IsTrue(UE::UAF::UncookedOnly::FUtils::ReStampStaleFunctionReferenceGuid(Reference)));
				ASSERT_THAT(AreEqual(Header.LibraryPointer.GetGuid(), Reference.GetFunctionGuid()));

				// Idempotent: a second pass reports no change and keeps the identity Guid
				ASSERT_THAT(IsFalse(UE::UAF::UncookedOnly::FUtils::ReStampStaleFunctionReferenceGuid(Reference)));
				ASSERT_THAT(AreEqual(Header.LibraryPointer.GetGuid(), Reference.GetFunctionGuid()));
			});
	}

	TEST_METHOD(ReStampStaleFunctionReferenceGuid_IdentityOrUnknownGuid_IsUntouched)
	{
		TestCommandBuilder
			.Do(TEXT("Re-stamping leaves identity-Guid and unknown-Guid references alone"), [&]()
			{
				UUAFSystem* Asset = CreateAssetWithParameterlessFunction(
					TEXT("GetFloat"), TEXT("float"), TEXT("42.0"));
				ASSERT_THAT(IsNotNull(Asset));

				const FRigVMGraphFunctionHeader Header = ResolveHeaderByName(TEXT("GetFloat"), Asset);
				ASSERT_THAT(IsTrue(Header.IsValid()));

				FAnimNextFunctionReference IdentityReference = FAnimNextFunctionReference::FromHeader(Header, Asset);
				ASSERT_THAT(IsFalse(UE::UAF::UncookedOnly::FUtils::ReStampStaleFunctionReferenceGuid(IdentityReference)));
				ASSERT_THAT(AreEqual(Header.LibraryPointer.GetGuid(), IdentityReference.GetFunctionGuid()));

				FRigVMGraphFunctionHeader UnknownHeader = Header;
				const FGuid UnknownGuid = FGuid::NewGuid();
				UnknownHeader.LibraryPointer = FRigVMGraphFunctionIdentifier(FSoftObjectPath(), FString(), UnknownGuid);
				FAnimNextFunctionReference UnknownReference = FAnimNextFunctionReference::FromHeader(UnknownHeader, Asset);
				ASSERT_THAT(IsFalse(UE::UAF::UncookedOnly::FUtils::ReStampStaleFunctionReferenceGuid(UnknownReference)));
				ASSERT_THAT(AreEqual(UnknownGuid, UnknownReference.GetFunctionGuid()));
			});
	}

	TEST_METHOD(ReStampStaleFunctionReferences_FixesBindingInsideBindable)
	{
		TestCommandBuilder
			.Do(TEXT("The re-stamp walk reaches a function binding held by a bindable value"), [&]()
			{
				UUAFSystem* Asset = CreateAssetWithParameterlessFunction(
					TEXT("GetFloat"), TEXT("float"), TEXT("42.0"));
				ASSERT_THAT(IsNotNull(Asset));

				const FRigVMGraphFunctionHeader Header = ResolveHeaderByName(TEXT("GetFloat"), Asset);
				ASSERT_THAT(IsTrue(Header.IsValid()));
				ASSERT_THAT(IsTrue(Header.Variant.Guid.IsValid()));

				FUAFPropertyBinding Binding;
				Binding.SourceType = EUAFBindingSourceType::Function;
				Binding.FunctionCall = FUAFFunctionCall(MakeStaleVariantGuidReference(Header, Asset));

				FBindableFloat Field;
				Field.SetConstantValue(0.0f);
				Field.SetBinding(MoveTemp(Binding));

				const int32 NumReStamped = UE::UAF::UncookedOnly::BindingPropertyUtils::ReStampStaleFunctionReferences(
					FBindableFloat::StaticStruct(), &Field);
				ASSERT_THAT(AreEqual(1, NumReStamped));
				ASSERT_THAT(IsNotNull(Field.GetBinding()));
				ASSERT_THAT(AreEqual(Header.LibraryPointer.GetGuid(), Field.GetBinding()->FunctionCall.GetFunction().GetFunctionGuid()));
			});
	}

	TEST_METHOD(ReStampStaleFunctionReferences_FixesStandaloneReferenceProperty)
	{
		TestCommandBuilder
			.Do(TEXT("The re-stamp walk reaches a bare function reference property"), [&]()
			{
				UUAFSystem* Asset = CreateAssetWithParameterlessFunction(
					TEXT("GetFloat"), TEXT("float"), TEXT("42.0"));
				ASSERT_THAT(IsNotNull(Asset));

				const FRigVMGraphFunctionHeader Header = ResolveHeaderByName(TEXT("GetFloat"), Asset);
				ASSERT_THAT(IsTrue(Header.IsValid()));
				ASSERT_THAT(IsTrue(Header.Variant.Guid.IsValid()));

				FUAFPropertyBinding Binding;
				Binding.SourceType = EUAFBindingSourceType::Function;
				Binding.FunctionCall = FUAFFunctionCall(MakeStaleVariantGuidReference(Header, Asset));

				const int32 NumReStamped = UE::UAF::UncookedOnly::BindingPropertyUtils::ReStampStaleFunctionReferences(
					FUAFPropertyBinding::StaticStruct(), &Binding);
				ASSERT_THAT(AreEqual(1, NumReStamped));
				ASSERT_THAT(AreEqual(Header.LibraryPointer.GetGuid(), Binding.FunctionCall.GetFunction().GetFunctionGuid()));
			});
	}

	TEST_METHOD(ReStampStaleFunctionReferences_FixesBakedAnimNodeDescCopy)
	{
		TestCommandBuilder
			.Do(TEXT("The re-stamp walk fixes the editable desc and its baked copy behind SkipBindingTraversal"), [&]()
			{
				UUAFSystem* Asset = CreateAssetWithParameterlessFunction(
					TEXT("GetFloat"), TEXT("float"), TEXT("42.0"));
				ASSERT_THAT(IsNotNull(Asset));

				const FRigVMGraphFunctionHeader Header = ResolveHeaderByName(TEXT("GetFloat"), Asset);
				ASSERT_THAT(IsTrue(Header.IsValid()));
				ASSERT_THAT(IsTrue(Header.Variant.Guid.IsValid()));

				FUAFPropertyBinding Binding;
				Binding.SourceType = EUAFBindingSourceType::Function;
				Binding.FunctionCall = FUAFFunctionCall(MakeStaleVariantGuidReference(Header, Asset));

				TInstancedStruct<UE::UAF::FUAFAnimNodeDesc> Base;
				Base.InitializeAs<UE::UAF::FUAFTwoWayBlendDesc>();
				Base.GetMutable<UE::UAF::FUAFTwoWayBlendDesc>().Alpha.SetBinding(MoveTemp(Binding));

				UE::UAF::FUAFAnimNodeDescEx DescEx;
				DescEx.SetBase(Base);

				// SetBase bakes a copy of the desc tree; both copies carry the stale Guid at this point
				const UE::UAF::FUAFTwoWayBlendDesc* BakedDesc = DescEx.Get().GetPtr<UE::UAF::FUAFTwoWayBlendDesc>();
				ASSERT_THAT(IsNotNull(BakedDesc));
				ASSERT_THAT(IsNotNull(BakedDesc->Alpha.GetBinding()));
				ASSERT_THAT(AreEqual(Header.Variant.Guid, BakedDesc->Alpha.GetBinding()->FunctionCall.GetFunction().GetFunctionGuid()));

				const int32 NumReStamped = UE::UAF::UncookedOnly::BindingPropertyUtils::ReStampStaleFunctionReferences(
					UE::UAF::FUAFAnimNodeDescEx::StaticStruct(), &DescEx);
				ASSERT_THAT(AreEqual(2, NumReStamped));

				const UE::UAF::FUAFTwoWayBlendDesc* BaseDesc = DescEx.GetBase().GetPtr<UE::UAF::FUAFTwoWayBlendDesc>();
				ASSERT_THAT(IsNotNull(BaseDesc));
				ASSERT_THAT(IsNotNull(BaseDesc->Alpha.GetBinding()));
				ASSERT_THAT(AreEqual(Header.LibraryPointer.GetGuid(), BaseDesc->Alpha.GetBinding()->FunctionCall.GetFunction().GetFunctionGuid()));

				BakedDesc = DescEx.Get().GetPtr<UE::UAF::FUAFTwoWayBlendDesc>();
				ASSERT_THAT(IsNotNull(BakedDesc));
				ASSERT_THAT(AreEqual(Header.LibraryPointer.GetGuid(), BakedDesc->Alpha.GetBinding()->FunctionCall.GetFunction().GetFunctionGuid()));
			});
	}

	TEST_METHOD(ReStampStaleFunctionReferences_FixesCallFunctionNode)
	{
		TestCommandBuilder
			.Do(TEXT("The re-stamp walk reaches the function call of a call function node and its baked copy"), [&]()
			{
				UUAFSystem* Asset = CreateAssetWithParameterlessFunction(
					TEXT("GetFloat"), TEXT("float"), TEXT("42.0"));
				ASSERT_THAT(IsNotNull(Asset));

				const FRigVMGraphFunctionHeader Header = ResolveHeaderByName(TEXT("GetFloat"), Asset);
				ASSERT_THAT(IsTrue(Header.IsValid()));
				ASSERT_THAT(IsTrue(Header.Variant.Guid.IsValid()));

				TInstancedStruct<UE::UAF::FUAFAnimNodeDesc> Base;
				Base.InitializeAs<UE::UAF::FUAFCallFunctionNodeDesc>();
				Base.GetMutable<UE::UAF::FUAFCallFunctionNodeDesc>().FunctionCall = FUAFFunctionCall(MakeStaleVariantGuidReference(Header, Asset));

				UE::UAF::FUAFAnimNodeDescEx DescEx;
				DescEx.SetBase(Base);

				const int32 NumReStamped = UE::UAF::UncookedOnly::BindingPropertyUtils::ReStampStaleFunctionReferences(
					UE::UAF::FUAFAnimNodeDescEx::StaticStruct(), &DescEx);
				ASSERT_THAT(AreEqual(2, NumReStamped));

				const UE::UAF::FUAFCallFunctionNodeDesc* BaseDesc = DescEx.GetBase().GetPtr<UE::UAF::FUAFCallFunctionNodeDesc>();
				ASSERT_THAT(IsNotNull(BaseDesc));
				ASSERT_THAT(AreEqual(Header.LibraryPointer.GetGuid(), BaseDesc->FunctionCall.GetFunction().GetFunctionGuid()));

				const UE::UAF::FUAFCallFunctionNodeDesc* BakedDesc = DescEx.Get().GetPtr<UE::UAF::FUAFCallFunctionNodeDesc>();
				ASSERT_THAT(IsNotNull(BakedDesc));
				ASSERT_THAT(AreEqual(Header.LibraryPointer.GetGuid(), BakedDesc->FunctionCall.GetFunction().GetFunctionGuid()));
			});
	}

	// Regression coverage for UE-399569: a reference with no owning asset resolves through the asset registry, which
	// calls GetAssetRegistryTags on in-memory assets. A Control Rig node desc creates a UObject there, so the on-load
	// re-stamp must not walk the sub-objects of the asset while it holds the UObject hash lock.
	TEST_METHOD(ReStampStaleFunctionReferencesOnLoad_AssetRegistryQueryCreatesObject_DoesNotCrash)
	{
		TestCommandBuilder
			.Do(TEXT("The on-load re-stamp of a sub-object tolerates an asset registry query that creates a UObject"), [&]()
			{
				UUAFSystem* Asset = CreateAssetWithParameterlessFunction(
					TEXT("GetFloat"), TEXT("float"), TEXT("42.0"));
				ASSERT_THAT(IsNotNull(Asset));

				const FRigVMGraphFunctionHeader Header = ResolveHeaderByName(TEXT("GetFloat"), Asset);
				ASSERT_THAT(IsTrue(Header.IsValid()));

				UUAFTestFunctionReferenceHolder* Holder = NewObject<UUAFTestFunctionReferenceHolder>(Asset);
				Holder->Reference = MakeStaleVariantGuidReference(Header, nullptr);
				ASSERT_THAT(IsFalse(Holder->Reference.IsNone()));

				// The asset registry only queries the tags of public objects that live in a non-transient package
				UPackage* TagQueryPackage = CreatePackage(TEXT("/Temp/UAFTests/ReStampTagQueryAsset"));
				TagQueryAsset = NewObject<UUAFTestCreateObjectOnTagQueryAsset>(TagQueryPackage, NAME_None, RF_Public | RF_Standalone);
				ASSERT_THAT(IsTrue(TagQueryAsset->IsAsset()));

				UUAFTestBlueprintLibrary::ReStampStaleFunctionReferencesOnLoad(Asset);

				ASSERT_THAT(IsTrue(TagQueryAsset->NumObjectsCreated > 0));
			});
	}

	// -----------------------------------------------------------------------
	// Return type compatibility tests
	// -----------------------------------------------------------------------

	TEST_METHOD(ReturnTypeCompatibility_FloatToFloat_IsCompatible)
	{
		TestCommandBuilder
			.Do(TEXT("float return → FBindableFloat is compatible"), [&]()
			{
				const FAnimNextParamType FloatType = FAnimNextParamType::GetType<float>();
				ASSERT_THAT(IsTrue(IsReturnTypeCompatible(FloatType, TEXT("float"))));
			});
	}

	TEST_METHOD(ReturnTypeCompatibility_DoubleToFloat_IsCompatible)
	{
		TestCommandBuilder
			.Do(TEXT("double return → FBindableFloat is compatible (demotion)"), [&]()
			{
				const FAnimNextParamType FloatType = FAnimNextParamType::GetType<float>();
				ASSERT_THAT(IsTrue(IsReturnTypeCompatible(FloatType, TEXT("double"))));
			});
	}

	TEST_METHOD(ReturnTypeCompatibility_FloatToDouble_IsCompatible)
	{
		TestCommandBuilder
			.Do(TEXT("float return → FBindableDouble is compatible (promotion)"), [&]()
			{
				const FAnimNextParamType DoubleType = FAnimNextParamType::GetType<double>();
				ASSERT_THAT(IsTrue(IsReturnTypeCompatible(DoubleType, TEXT("float"))));
			});
	}

	TEST_METHOD(ReturnTypeCompatibility_BoolToBool_IsCompatible)
	{
		TestCommandBuilder
			.Do(TEXT("bool return → FBindableBool is compatible"), [&]()
			{
				const FAnimNextParamType BoolType = FAnimNextParamType::GetType<bool>();
				ASSERT_THAT(IsTrue(IsReturnTypeCompatible(BoolType, TEXT("bool"))));
			});
	}

	TEST_METHOD(ReturnTypeCompatibility_QuatToFloat_IsIncompatible)
	{
		TestCommandBuilder
			.Do(TEXT("FQuat return → FBindableFloat is incompatible"), [&]()
			{
				const FAnimNextParamType FloatType = FAnimNextParamType::GetType<float>();
				ASSERT_THAT(IsFalse(IsReturnTypeCompatible(FloatType, TEXT("FQuat"), TBaseStructure<FQuat>::Get())));
			});
	}

	TEST_METHOD(ReturnTypeCompatibility_VectorToFloat_IsIncompatible)
	{
		TestCommandBuilder
			.Do(TEXT("FVector return → FBindableFloat is incompatible"), [&]()
			{
				const FAnimNextParamType FloatType = FAnimNextParamType::GetType<float>();
				ASSERT_THAT(IsFalse(IsReturnTypeCompatible(FloatType, TEXT("FVector"), TBaseStructure<FVector>::Get())));
			});
	}

	TEST_METHOD(FunctionCall_LoadsOldReferenceText)
	{
		TestCommandBuilder.Do(TEXT("A function reference saved as text before it became a function call loads into the call"), [this]()
		{
			FRigVMGraphFunctionHeader Header;
			Header.Name = TEXT("OldFunction");
			Header.LibraryPointer = FRigVMGraphFunctionIdentifier(FSoftObjectPath(), FString(), FGuid::NewGuid());
			const FAnimNextFunctionReference Reference = FAnimNextFunctionReference::FromHeader(Header, nullptr);

			FString ReferenceText;
			FAnimNextFunctionReference::StaticStruct()->ExportText(ReferenceText, &Reference, nullptr, nullptr, PPF_None, nullptr);
			const FString BindingText = FString::Printf(TEXT("(SourceFunction=%s,SourceType=Function)"), *ReferenceText);

			FUAFPropertyBinding Binding;
			ASSERT_THAT(IsNotNull(FUAFPropertyBinding::StaticStruct()->ImportText(*BindingText, &Binding, nullptr, PPF_None, GLog, TEXT("FUAFPropertyBinding"))));
			ASSERT_THAT(IsTrue(Binding.SourceType == EUAFBindingSourceType::Function));
			ASSERT_THAT(IsTrue(Binding.FunctionCall.GetFunction() == Reference));
		});
	}

	TEST_METHOD(FunctionCall_LoadsOldReferenceBinary)
	{
		TestCommandBuilder.Do(TEXT("A function reference saved as tagged data before it became a function call loads into the call"), [this]()
		{
			FRigVMGraphFunctionHeader Header;
			Header.Name = TEXT("OldFunction");
			Header.LibraryPointer = FRigVMGraphFunctionIdentifier(FSoftObjectPath(), FString(), FGuid::NewGuid());

			FUAFLegacyFunctionBindingTestStruct Legacy;
			Legacy.SourceFunction = FAnimNextFunctionReference::FromHeader(Header, nullptr);
			Legacy.SourceType = EUAFBindingSourceType::Function;

			TArray<uint8> Bytes;
			FMemoryWriter MemoryWriter(Bytes, /*bIsPersistent=*/true);
			FObjectAndNameAsStringProxyArchive Writer(MemoryWriter, false);
			FUAFLegacyFunctionBindingTestStruct::StaticStruct()->SerializeItem(Writer, &Legacy, nullptr);

			// SerializeItem rather than SerializeTaggedProperties, because only SerializeItem runs PostSerialize
			FUAFPropertyBinding Binding;
			FMemoryReader MemoryReader(Bytes, /*bIsPersistent=*/true);
			FObjectAndNameAsStringProxyArchive Reader(MemoryReader, false);
			FUAFPropertyBinding::StaticStruct()->SerializeItem(Reader, &Binding, nullptr);

			ASSERT_THAT(IsTrue(Binding.SourceType == EUAFBindingSourceType::Function));
			ASSERT_THAT(IsTrue(Binding.FunctionCall.GetFunction() == Legacy.SourceFunction));
		});
	}

	TEST_METHOD(FunctionCall_LoadsLegacyBindingText)
	{
		TestCommandBuilder.Do(TEXT("A function binding saved in a bindable's legacy __Binding text loads into the call"), [this]()
		{
			FRigVMGraphFunctionHeader Header;
			Header.Name = TEXT("OldFunction");
			Header.LibraryPointer = FRigVMGraphFunctionIdentifier(FSoftObjectPath(), FString(), FGuid::NewGuid());
			const FAnimNextFunctionReference Reference = FAnimNextFunctionReference::FromHeader(Header, nullptr);

			FString ReferenceText;
			FAnimNextFunctionReference::StaticStruct()->ExportText(ReferenceText, &Reference, nullptr, nullptr, PPF_None, nullptr);
			const FString BindableText = FString::Printf(TEXT("(ConstantValue=True,__Binding=(SourceFunction=%s,SourceType=Function))"), *ReferenceText);

			FBindableBool Bindable;
			ASSERT_THAT(IsNotNull(FBindableBool::StaticStruct()->ImportText(*BindableText, &Bindable, nullptr, PPF_SerializedAsImportText, GLog, TEXT("FBindableBool"))));
			ASSERT_THAT(IsTrue(Bindable.GetConstantValue()));
			ASSERT_THAT(IsNotNull(Bindable.GetBinding()));
			ASSERT_THAT(IsTrue(Bindable.GetBinding()->SourceType == EUAFBindingSourceType::Function));
			ASSERT_THAT(IsTrue(Bindable.GetBinding()->FunctionCall.GetFunction() == Reference));
		});
	}
};

// Sub-property bindings whose leaf is a bitfield bool. A copy that applies the leaf's bit mask to the
// native bool target stores the mask itself (e.g. 0x04), which is not a valid bool value.
// Sub-property bindings from integer members narrower than the target convert by value, so signed values
// sign-extend instead of being byte-copied into the low bytes.
TEST_CLASS(FBindableIntSubPropertyTests, "Animation.UAF.Functional")
{
	TEST_METHOD(FBindableInt32_NarrowSignedLeaf_SignExtends)
	{
		TestCommandBuilder
			.Do(TEXT("int8/int16 members resolve with their sign; uint8 members stay unsigned"), [&]()
			{
				const FName VariableName(TEXT("NarrowInts"));
				UUAFSystem* Asset = CreateAssetWithVariable(FAnimNextParamType::GetType<FUAFNarrowIntTestStruct>(), VariableName);
				FUAFAssetInstance Instance;
				FFixture::InitInstanceFromAsset(Instance, Asset);

				FUAFNarrowIntTestStruct Source;
				Source.SignedByte = -1;
				Source.SignedShort = -300;
				Source.UnsignedByte = 255;
				ASSERT_THAT(IsTrue(Instance.SetVariable(FAnimNextVariableReference::FromName(VariableName, Asset), Source) == EPropertyBagResult::Success));

				auto Resolve = [&Instance, &VariableName, Asset](const TCHAR* Member)
				{
					FBindableInt32 Field;
					Field.SetConstantValue(12345);
					Field.SetBinding(MakeVariableSourceBinding(EUAFBindingSourceType::SubProperty, VariableName, Asset, Member));
					return Field.GetValue(&Instance);
				};
				ASSERT_THAT(AreEqual(-1, Resolve(TEXT("SignedByte"))));
				ASSERT_THAT(AreEqual(-300, Resolve(TEXT("SignedShort"))));
				ASSERT_THAT(AreEqual(255, Resolve(TEXT("UnsignedByte"))));
			});
	}
};

// Every conversion gives the same result whether the value comes from a variable, a struct member (sub-property) or a
// function return. Constants are sentinels, so a source that falls back instead of converting fails.
TEST_CLASS(FBindableConversionConsistencyTests, "Animation.UAF.Functional")
{
	// Reports which binding source broke an expectation
	void Expect(bool bCondition, const TCHAR* InSourceName, const TCHAR* InExpectation)
	{
		if (!bCondition)
		{
			TestRunner->AddError(FString::Printf(TEXT("%s (%s binding)"), InExpectation, InSourceName));
		}
	}

	TEST_METHOD(Int32ToFloat_ConvertsByValue)
	{
		TestCommandBuilder
			.Do(TEXT("int32 into FBindableFloat"), [&]()
			{
				FUAFConversionSourceStruct Source;
				Source.Int32 = 7;
				ForEachBindingSource(*TestRunner, Source, &FUAFConversionSourceStruct::Int32, TEXT("Int32"), TEXT("int32"), TEXT("7"), nullptr,
					[this](const TCHAR* SourceName, const FUAFPropertyBinding& Binding, FUAFAssetInstance& Instance)
					{
						FBindableFloat Field(-1.f);
						Field.SetBinding(Binding);
						Expect(Field.GetValue(&Instance) == 7.f, SourceName, TEXT("int32 7 reads as 7.0f"));
					});
			});
	}

	TEST_METHOD(FloatToInt32_TruncatesTowardZero)
	{
		TestCommandBuilder
			.Do(TEXT("float into FBindableInt32"), [&]()
			{
				FUAFConversionSourceStruct Source;
				Source.Float = -2.75f;
				ForEachBindingSource(*TestRunner, Source, &FUAFConversionSourceStruct::Float, TEXT("Float"), TEXT("float"), TEXT("-2.750000"), nullptr,
					[this](const TCHAR* SourceName, const FUAFPropertyBinding& Binding, FUAFAssetInstance& Instance)
					{
						FBindableInt32 Field(12345);
						Field.SetBinding(Binding);
						Expect(Field.GetValue(&Instance) == -2, SourceName, TEXT("float -2.75 reads as -2"));
					});
			});
	}

	TEST_METHOD(DoubleToFloat_ConvertsByValue)
	{
		TestCommandBuilder
			.Do(TEXT("double into FBindableFloat"), [&]()
			{
				FUAFConversionSourceStruct Source;
				Source.Double = 1.5;
				ForEachBindingSource(*TestRunner, Source, &FUAFConversionSourceStruct::Double, TEXT("Double"), TEXT("double"), TEXT("1.500000"), nullptr,
					[this](const TCHAR* SourceName, const FUAFPropertyBinding& Binding, FUAFAssetInstance& Instance)
					{
						FBindableFloat Field(-1.f);
						Field.SetBinding(Binding);
						Expect(Field.GetValue(&Instance) == 1.5f, SourceName, TEXT("double 1.5 reads as 1.5f"));
					});
			});
	}

	TEST_METHOD(Int64ToInt32_Truncates)
	{
		TestCommandBuilder
			.Do(TEXT("int64 into FBindableInt32"), [&]()
			{
				FUAFConversionSourceStruct Source;
				Source.Int64 = (int64(1) << 33) + 5;
				ForEachBindingSource(*TestRunner, Source, &FUAFConversionSourceStruct::Int64, TEXT("Int64"), TEXT("int64"), TEXT("8589934597"), nullptr,
					[this](const TCHAR* SourceName, const FUAFPropertyBinding& Binding, FUAFAssetInstance& Instance)
					{
						FBindableInt32 Field(12345);
						Field.SetBinding(Binding);
						Expect(Field.GetValue(&Instance) == 5, SourceName, TEXT("int64 2^33 + 5 reads as its low 32 bits, 5"));
					});
			});
	}

	TEST_METHOD(BoolToInt32_ConvertsToOne)
	{
		TestCommandBuilder
			.Do(TEXT("bool into FBindableInt32"), [&]()
			{
				FUAFConversionSourceStruct Source;
				Source.Bool = true;
				ForEachBindingSource(*TestRunner, Source, &FUAFConversionSourceStruct::Bool, TEXT("Bool"), TEXT("bool"), TEXT("True"), nullptr,
					[this](const TCHAR* SourceName, const FUAFPropertyBinding& Binding, FUAFAssetInstance& Instance)
					{
						FBindableInt32 Field(12345);
						Field.SetBinding(Binding);
						Expect(Field.GetValue(&Instance) == 1, SourceName, TEXT("true reads as 1"));
					});
			});
	}

	TEST_METHOD(Int32ToBool_NonZeroIsTrue)
	{
		TestCommandBuilder
			.Do(TEXT("int32 into FBindableBool"), [&]()
			{
				FUAFConversionSourceStruct Source;
				Source.Int32 = 2;
				ForEachBindingSource(*TestRunner, Source, &FUAFConversionSourceStruct::Int32, TEXT("Int32"), TEXT("int32"), TEXT("2"), nullptr,
					[this](const TCHAR* SourceName, const FUAFPropertyBinding& Binding, FUAFAssetInstance& Instance)
					{
						FBindableBool Field(false);
						Field.SetBinding(Binding);
						Expect(Field.GetValue(&Instance), SourceName, TEXT("int32 2 reads as true"));
					});
			});
	}

	TEST_METHOD(FloatArrayToDoubleContainer_ConvertsElements)
	{
		TestCommandBuilder
			.Do(TEXT("TArray<float> into a TArray<double> container"), [&]()
			{
				FUAFConversionSourceStruct Source;
				Source.Floats = { 1.f, 2.f };
				ForEachBindingSource(*TestRunner, Source, &FUAFConversionSourceStruct::Floats, TEXT("Floats"), TEXT("TArray<float>"), TEXT("(1.000000,2.000000)"), nullptr,
					[this](const TCHAR* SourceName, const FUAFPropertyBinding& Binding, FUAFAssetInstance& Instance)
					{
						FBindableContainer Field = FBindableContainer::Make<TArray<double>>();
						Field.SetConstantValue(TArray<double>{ 99.0 });
						Field.SetBinding(Binding);
						Expect(Field.GetValue<TArray<double>>(&Instance) == TArray<double>{ 1.0, 2.0 }, SourceName, TEXT("floats read as doubles"));
					});
			});
	}

	TEST_METHOD(DoubleArrayToFloatContainer_ConvertsElements)
	{
		TestCommandBuilder
			.Do(TEXT("TArray<double> into a TArray<float> container"), [&]()
			{
				FUAFConversionSourceStruct Source;
				Source.Doubles = { 1.0, 2.0 };
				ForEachBindingSource(*TestRunner, Source, &FUAFConversionSourceStruct::Doubles, TEXT("Doubles"), TEXT("TArray<double>"), TEXT("(1.000000,2.000000)"), nullptr,
					[this](const TCHAR* SourceName, const FUAFPropertyBinding& Binding, FUAFAssetInstance& Instance)
					{
						FBindableContainer Field = FBindableContainer::Make<TArray<float>>();
						Field.SetConstantValue(TArray<float>{ 99.f });
						Field.SetBinding(Binding);
						Expect(Field.GetValue<TArray<float>>(&Instance) == TArray<float>{ 1.f, 2.f }, SourceName, TEXT("doubles read as floats"));
					});
			});
	}

	TEST_METHOD(SubclassObject_Upcasts)
	{
		TestCommandBuilder
			.Do(TEXT("a UUAFSystem into FBindableObject (a UObject)"), [&]()
			{
				FUAFConversionSourceStruct Source;
				Source.System = GetMutableDefault<UUAFSystem>();
				ForEachBindingSource(*TestRunner, Source, &FUAFConversionSourceStruct::System, TEXT("System"), TEXT("TObjectPtr<UUAFSystem>"),
					TEXT("/Script/UAF.Default__UAFSystem"), TEXT("/Script/UAF.UAFSystem"),
					[this](const TCHAR* SourceName, const FUAFPropertyBinding& Binding, FUAFAssetInstance& Instance)
					{
						FBindableObject Field(nullptr, UUAFSharedVariables::StaticClass());
						Field.SetBinding(Binding);
						Expect(Field.GetValue(&Instance) == GetMutableDefault<UUAFSystem>(), SourceName, TEXT("the subclass object reads as itself"));
					});
			});
	}

	TEST_METHOD(SubclassObjectArray_Upcasts)
	{
		TestCommandBuilder
			.Do(TEXT("TArray<UUAFSystem*> into a TArray<UObject*> container"), [&]()
			{
				FUAFConversionSourceStruct Source;
				Source.Systems = { GetMutableDefault<UUAFSystem>() };
				ForEachBindingSource(*TestRunner, Source, &FUAFConversionSourceStruct::Systems, TEXT("Systems"), TEXT("TArray<TObjectPtr<UUAFSystem>>"),
					TEXT("(/Script/UAF.Default__UAFSystem)"), TEXT("/Script/UAF.UAFSystem"),
					[this](const TCHAR* SourceName, const FUAFPropertyBinding& Binding, FUAFAssetInstance& Instance)
					{
						FBindableContainer Field = FBindableContainer::Make<TArray<TObjectPtr<UObject>>>();
						Field.SetBinding(Binding);
						const TArray<TObjectPtr<UObject>> Expected = { GetMutableDefault<UUAFSystem>() };
						Expect(Field.GetValue<TArray<TObjectPtr<UObject>>>(&Instance) == Expected, SourceName, TEXT("the elements read as UObjects"));
					});
			});
	}

	TEST_METHOD(BaseClassObjectArray_DowncastIsRefused)
	{
		TestCommandBuilder
			.Do(TEXT("TArray<UObject*> into a TArray<UUAFSystem*> container falls back to the constant"), [&]()
			{
				// A class object, which is not a UUAFSystem
				FUAFConversionSourceStruct Source;
				Source.Objects = { UPackage::StaticClass() };
				// The function source reports its refused copy-out
				TestRunner->AddExpectedError(TEXT("single-output copy-out failed for 'GetSource'"), EAutomationExpectedErrorFlags::Contains, 1);
				ForEachBindingSource(*TestRunner, Source, &FUAFConversionSourceStruct::Objects, TEXT("Objects"), TEXT("TArray<TObjectPtr<UObject>>"),
					TEXT("(/Script/CoreUObject.Package)"), TEXT("/Script/CoreUObject.Object"),
					[this](const TCHAR* SourceName, const FUAFPropertyBinding& Binding, FUAFAssetInstance& Instance)
					{
						const TArray<TObjectPtr<UUAFSystem>> Constant = { GetMutableDefault<UUAFSystem>() };
						FBindableContainer Field = FBindableContainer::Make<TArray<TObjectPtr<UUAFSystem>>>();
						Field.SetConstantValue(Constant);
						Field.SetBinding(Binding);
						Expect(Field.GetValue<TArray<TObjectPtr<UUAFSystem>>>(&Instance) == Constant, SourceName, TEXT("the downcast is refused and the constant used"));
					});
			});
	}

	TEST_METHOD(DerivedStruct_ReadsAsBase)
	{
		TestCommandBuilder
			.Do(TEXT("a struct derived from FBindableStruct's struct into FBindableStruct"), [this]()
			{
				FUAFConversionSourceStruct Source;
				Source.DerivedStruct.Floats = { 1.f, 2.f };
				Source.DerivedStruct.ExtraFloats = { 3.f };
				const UScriptStruct* ReturnStruct = FUAFDerivedArrayBindingSourceStruct::StaticStruct();
				ForEachBindingSource(*TestRunner, Source, &FUAFConversionSourceStruct::DerivedStruct, TEXT("DerivedStruct"), *ReturnStruct->GetStructCPPName(),
					TEXT("(Floats=(1.000000,2.000000),ExtraFloats=(3.000000))"), *ReturnStruct->GetPathName(),
					[this](const TCHAR* SourceName, const FUAFPropertyBinding& Binding, FUAFAssetInstance& Instance)
					{
						FUAFArrayBindingSourceStruct Constant;
						Constant.Floats = { 99.f };
						FBindableStruct Field(Constant);
						Field.SetBinding(Binding);
						FUAFArrayBindingSourceStruct Value;
						Field.GetValue(&Instance, Value);
						Expect(Value.Floats == TArray<float>{ 1.f, 2.f }, SourceName, TEXT("the derived struct reads as its base part"));
					});
			});
	}
};

// Setting a variable from a value of another type converts the caller's value into the variable, as reads do
TEST_CLASS(FVariableSetConversionTests, "Animation.UAF.Functional")
{
	TEST_METHOD(SetVariable_DoubleIntoFloatVariable_Converts)
	{
		TestCommandBuilder
			.Do(TEXT("A double written to a float variable reads back as the same value"), [&]()
			{
				const FName VariableName(TEXT("FloatVar"));
				UUAFSystem* Asset = CreateAssetWithVariable(FAnimNextParamType::GetType<float>(), VariableName);
				FUAFAssetInstance Instance;
				FFixture::InitInstanceFromAsset(Instance, Asset);
				const FAnimNextVariableReference Variable = FAnimNextVariableReference::FromName(VariableName, Asset);

				ASSERT_THAT(IsTrue(Instance.SetVariable(Variable, -3.25) == EPropertyBagResult::Success));
				float Value = 0.f;
				ASSERT_THAT(IsTrue(Instance.GetVariable(Variable, Value) == EPropertyBagResult::Success));
				ASSERT_THAT(IsTrue(Value == -3.25f));
			});
	}

	TEST_METHOD(SetVariable_FloatArrayIntoDoubleArrayVariable_Converts)
	{
		TestCommandBuilder
			.Do(TEXT("A TArray<float> written to a TArray<double> variable reads back element for element"), [&]()
			{
				const FName VariableName(TEXT("DoublesVar"));
				UUAFSystem* Asset = CreateAssetWithVariable(FAnimNextParamType::GetType<TArray<double>>(), VariableName);
				FUAFAssetInstance Instance;
				FFixture::InitInstanceFromAsset(Instance, Asset);
				const FAnimNextVariableReference Variable = FAnimNextVariableReference::FromName(VariableName, Asset);

				// Three elements, none an integer power of two, so a reinterpreted or mis-strided copy can't match by accident
				ASSERT_THAT(IsTrue(Instance.SetVariable(Variable, TArray<float>{ 1.5f, -3.25f, 6.125f }) == EPropertyBagResult::Success));
				TArray<double> Values;
				ASSERT_THAT(IsTrue(Instance.GetVariable(Variable, Values) == EPropertyBagResult::Success));
				ASSERT_THAT(IsTrue(Values == TArray<double>{ 1.5, -3.25, 6.125 }));
			});
	}
};

TEST_CLASS(FBindableBoolBitfieldSubPropertyTests, "Animation.UAF.Functional")
{
	TEST_METHOD(FBindableBool_SubPropertyBitfieldLeaf_ResolvesCanonicalBool)
	{
		TestCommandBuilder
			.Do(TEXT("Each bitfield layout resolves to exactly 0 or 1, for both values, with inverted neighbors"), [&]()
			{
				UUAFSystem* Asset = CreateAssetWithBitfieldBoolVariable();
				ASSERT_THAT(IsNotNull(Asset));

				FUAFAssetInstance Instance;
				FFixture::InitInstanceFromAsset(Instance, Asset);

				bool bAllCorrect = true;
				for (const TCHAR* Member : { TEXT("bLow"), TEXT("bMid"), TEXT("bHigh"), TEXT("bWide9") })
				{
					for (const bool bValue : { true, false })
					{
						const uint8 Raw = ResolveBitfieldBoolRaw(Instance, Asset, Member, MakeBitfieldBools(Member, bValue), bValue);
						bAllCorrect &= Assert.AreEqual(bValue ? 1 : 0, static_cast<int32>(Raw),
							FString::Printf(TEXT("%s = %s resolved to raw byte 0x%02X"), Member, bValue ? TEXT("true") : TEXT("false"), Raw));
					}
				}
				ASSERT_THAT(IsTrue(bAllCorrect));
			});
	}

#if UAF_TEST_BITFIELD_BOOL_PREFIX_BEHAVIOR
	TEST_METHOD(FBindableBool_SubPropertyBitfieldLeaf_PreFixBehavior)
	{
		TestCommandBuilder
			.Do(TEXT("Pins the pre-fix results: the leaf's own bit mask lands in the target byte"), [&]()
			{
				UUAFSystem* Asset = CreateAssetWithBitfieldBoolVariable();
				ASSERT_THAT(IsNotNull(Asset));

				FUAFAssetInstance Instance;
				FFixture::InitInstanceFromAsset(Instance, Asset);

				bool bAllMatch = true;
				// bMid is bit 1, bHigh is bit 2 of their byte: the target receives the raw mask
				bAllMatch &= Assert.AreEqual(0x02, static_cast<int32>(ResolveBitfieldBoolRaw(Instance, Asset, TEXT("bMid"), MakeBitfieldBools(TEXT("bMid"), true), true)), TEXT("bMid = true"));
				bAllMatch &= Assert.AreEqual(0x04, static_cast<int32>(ResolveBitfieldBoolRaw(Instance, Asset, TEXT("bHigh"), MakeBitfieldBools(TEXT("bHigh"), true), true)), TEXT("bHigh = true"));
				// bWide9 is bit 1 of the second byte of its uint32 unit
				bAllMatch &= Assert.AreEqual(0x02, static_cast<int32>(ResolveBitfieldBoolRaw(Instance, Asset, TEXT("bWide9"), MakeBitfieldBools(TEXT("bWide9"), true), true)), TEXT("bWide9 = true"));
				// False reads stay correct before the fix, so an always-true mutation also fails this test
				bAllMatch &= Assert.AreEqual(0x00, static_cast<int32>(ResolveBitfieldBoolRaw(Instance, Asset, TEXT("bHigh"), MakeBitfieldBools(TEXT("bHigh"), false), false)), TEXT("bHigh = false"));
				ASSERT_THAT(IsTrue(bAllMatch));
			});
	}
#endif // UAF_TEST_BITFIELD_BOOL_PREFIX_BEHAVIOR
};

// FBindableContainer (arrays): each binding source resolves the whole container, mismatched shapes fall back to the
// constant instead of copying, pin text round-trips without the bag's generated layout struct, nested object
// references are reported to GC, and data saved in pre-container layouts loads into the constants.
TEST_CLASS(FBindableContainerTests, "Animation.UAF.Functional")
{
	TEST_METHOD(Container_VariableBinding_ResolvesFloatArray)
	{
		TestCommandBuilder
			.Do(TEXT("A TArray<float> variable resolves as the whole container"), [&]()
			{
				const FName VariableName(TEXT("FloatArrayVar"));
				UUAFSystem* Asset = CreateAssetWithVariable(FAnimNextParamType::GetType<TArray<float>>(), VariableName);
				FUAFAssetInstance Instance;
				FFixture::InitInstanceFromAsset(Instance, Asset);

				const TArray<float> Source = { 1.f, 2.f, 3.f };
				ASSERT_THAT(IsTrue(Instance.SetVariable(FAnimNextVariableReference::FromName(VariableName, Asset), Source) == EPropertyBagResult::Success));

				FBindableContainer Field = FBindableContainer::Make<TArray<float>>();
				Field.SetConstantValue(TArray<float>{ 99.f });
				Field.SetBinding(MakeVariableSourceBinding(EUAFBindingSourceType::Variable, VariableName, Asset));

				ASSERT_THAT(IsTrue(Field.GetValue<TArray<float>>(&Instance) == Source));
			});
	}
	TEST_METHOD(TypeOnlyArrayRead_BuildsDestinationProperty_AndResizes)
	{
		TestCommandBuilder
			.Do(TEXT("A converting array read with no destination property still resizes a pre-filled destination correctly"), [&]()
			{
				const FName VariableName(TEXT("FloatArrayVar"));
				UUAFSystem* Asset = CreateAssetWithVariable(FAnimNextParamType::GetType<TArray<float>>(), VariableName);
				FUAFAssetInstance Instance;
				FFixture::InitInstanceFromAsset(Instance, Asset);

				const FAnimNextVariableReference Reference = FAnimNextVariableReference::FromName(VariableName, Asset);
				ASSERT_THAT(IsTrue(Instance.SetVariable(Reference, TArray<float>{ 1.5f, 2.5f }) == EPropertyBagResult::Success));

				// Shrinks from five elements; the destination property is built from the type
				TArray<double> Out = { 9.0, 9.0, 9.0, 9.0, 9.0 };
				const EPropertyBagResult Result = Instance.GetVariable(Reference, FAnimNextParamType::GetType<TArray<double>>(),
					TArrayView<uint8>(reinterpret_cast<uint8*>(&Out), sizeof(Out)));
				ASSERT_THAT(IsTrue(Result == EPropertyBagResult::Success));
				ASSERT_THAT(IsTrue(Out == TArray<double>{ 1.5, 2.5 }));

				// Grows from empty
				TArray<double> Grown;
				ASSERT_THAT(IsTrue(Instance.GetVariable(Reference, FAnimNextParamType::GetType<TArray<double>>(),
					TArrayView<uint8>(reinterpret_cast<uint8*>(&Grown), sizeof(Grown))) == EPropertyBagResult::Success));
				ASSERT_THAT(IsTrue(Grown == TArray<double>{ 1.5, 2.5 }));
			});
	}

	TEST_METHOD(Container_VariableBinding_ResolvesObjectArray)
	{
		TestCommandBuilder
			.Do(TEXT("A TArray<TObjectPtr<UObject>> variable resolves as the whole container"), [&]()
			{
				const FName VariableName(TEXT("ObjectArrayVar"));
				UUAFSystem* Asset = CreateAssetWithVariable(FAnimNextParamType::GetType<TArray<TObjectPtr<UObject>>>(), VariableName);
				FUAFAssetInstance Instance;
				FFixture::InitInstanceFromAsset(Instance, Asset);

				const TArray<TObjectPtr<UObject>> Source = MakeTestObjectList();
				ASSERT_THAT(IsTrue(Instance.SetVariable(FAnimNextVariableReference::FromName(VariableName, Asset), Source) == EPropertyBagResult::Success));

				FBindableContainer Field = FBindableContainer::Make<TArray<TObjectPtr<UObject>>>();
				Field.SetBinding(MakeVariableSourceBinding(EUAFBindingSourceType::Variable, VariableName, Asset));

				ASSERT_THAT(IsTrue(Field.GetValue<TArray<TObjectPtr<UObject>>>(&Instance) == Source));
			});
	}

	TEST_METHOD(Container_VariableBinding_ResolvesStructArrayWithObjects)
	{
		TestCommandBuilder
			.Do(TEXT("An array of structs holding object pointers resolves as the whole container"), [&]()
			{
				const FName VariableName(TEXT("ElementArrayVar"));
				UUAFSystem* Asset = CreateAssetWithVariable(FAnimNextParamType::GetType<TArray<FUAFContainerElementStruct>>(), VariableName);
				FUAFAssetInstance Instance;
				FFixture::InitInstanceFromAsset(Instance, Asset);

				const TArray<FUAFContainerElementStruct> Source = {
					{ TEXT("Walk"), UUAFSystem::StaticClass(), 0.25f },
					{ TEXT("Run"), UPackage::StaticClass(), 0.75f } };
				ASSERT_THAT(IsTrue(Instance.SetVariable(FAnimNextVariableReference::FromName(VariableName, Asset), Source) == EPropertyBagResult::Success));

				FBindableContainer Field = FBindableContainer::Make<TArray<FUAFContainerElementStruct>>();
				Field.SetBinding(MakeVariableSourceBinding(EUAFBindingSourceType::Variable, VariableName, Asset));

				ASSERT_THAT(IsTrue(Field.GetValue<TArray<FUAFContainerElementStruct>>(&Instance) == Source));
			});
	}

	TEST_METHOD(Container_SubPropertyBinding_ResolvesArrayMembers)
	{
		TestCommandBuilder
			.Do(TEXT("Array members of a struct variable resolve through sub-property bindings"), [&]()
			{
				const FName VariableName(TEXT("SourceStructVar"));
				UUAFSystem* Asset = CreateAssetWithVariable(FAnimNextParamType::GetType<FUAFArrayBindingSourceStruct>(), VariableName);
				FUAFAssetInstance Instance;
				FFixture::InitInstanceFromAsset(Instance, Asset);

				FUAFArrayBindingSourceStruct SourceStruct;
				SourceStruct.Floats = { 4.f, 5.f };
				SourceStruct.Objects = MakeTestObjectList();
				SourceStruct.Elements = { { TEXT("Idle"), UObject::StaticClass(), 1.f } };
				ASSERT_THAT(IsTrue(Instance.SetVariable(FAnimNextVariableReference::FromName(VariableName, Asset), SourceStruct) == EPropertyBagResult::Success));

				FBindableContainer FloatField = FBindableContainer::Make<TArray<float>>();
				FloatField.SetBinding(MakeVariableSourceBinding(EUAFBindingSourceType::SubProperty, VariableName, Asset, TEXT("Floats")));
				ASSERT_THAT(IsTrue(FloatField.GetValue<TArray<float>>(&Instance) == SourceStruct.Floats));

				FBindableContainer ObjectField = FBindableContainer::Make<TArray<TObjectPtr<UObject>>>();
				ObjectField.SetBinding(MakeVariableSourceBinding(EUAFBindingSourceType::SubProperty, VariableName, Asset, TEXT("Objects")));
				ASSERT_THAT(IsTrue(ObjectField.GetValue<TArray<TObjectPtr<UObject>>>(&Instance) == SourceStruct.Objects));

				FBindableContainer ElementField = FBindableContainer::Make<TArray<FUAFContainerElementStruct>>();
				ElementField.SetBinding(MakeVariableSourceBinding(EUAFBindingSourceType::SubProperty, VariableName, Asset, TEXT("Elements")));
				ASSERT_THAT(IsTrue(ElementField.GetValue<TArray<FUAFContainerElementStruct>>(&Instance) == SourceStruct.Elements));
			});
	}

	TEST_METHOD(Container_ScalarObjectSubProperty_FallsBackToConstant)
	{
		TestCommandBuilder
			.Do(TEXT("A scalar object leaf is rejected for an array container instead of being copied over it"), [&]()
			{
				const FName VariableName(TEXT("SourceStructVar"));
				UUAFSystem* Asset = CreateAssetWithVariable(FAnimNextParamType::GetType<FUAFArrayBindingSourceStruct>(), VariableName);
				FUAFAssetInstance Instance;
				FFixture::InitInstanceFromAsset(Instance, Asset);

				FUAFArrayBindingSourceStruct SourceStruct;
				SourceStruct.SingleObject = UUAFSystem::StaticClass();
				ASSERT_THAT(IsTrue(Instance.SetVariable(FAnimNextVariableReference::FromName(VariableName, Asset), SourceStruct) == EPropertyBagResult::Success));

				const TArray<TObjectPtr<UObject>> Constant = { UPackage::StaticClass() };
				FBindableContainer Field = FBindableContainer::Make<TArray<TObjectPtr<UObject>>>();
				Field.SetConstantValue(Constant);
				Field.SetBinding(MakeVariableSourceBinding(EUAFBindingSourceType::SubProperty, VariableName, Asset, TEXT("SingleObject")));

				ASSERT_THAT(IsTrue(Field.GetValue<TArray<TObjectPtr<UObject>>>(&Instance) == Constant));
			});
	}
	TEST_METHOD(Container_FunctionBinding_ResolvesFloatArray)
	{
		TestCommandBuilder
			.Do(TEXT("A function returning TArray<float> resolves as the whole container"), [&]()
			{
				UUAFSystem* Asset = CreateAssetWithParameterlessFunction(TEXT("GetFloats"), TEXT("TArray<float>"), TEXT("(1.000000,2.000000)"));
				ASSERT_THAT(IsNotNull(Asset));
				FUAFAssetInstance Instance;
				FFixture::InitInstanceFromAsset(Instance, Asset);

				FBindableContainer Field = FBindableContainer::Make<TArray<float>>();
				Field.SetConstantValue(TArray<float>{ 99.f });
				Field.SetBinding(MakeFunctionBinding(TEXT("GetFloats"), Asset));

				ASSERT_THAT(IsTrue(Field.GetValue<TArray<float>>(&Instance) == TArray<float>{ 1.f, 2.f }));
			});
	}
	TEST_METHOD(Container_TextRoundTrip_RestoresTypeValuesAndBinding)
	{
		TestCommandBuilder
			.Do(TEXT("Pin text round-trips into an untyped container: declared type, element values and binding survive"), [&]()
			{
				FBindableContainer Source = FBindableContainer::Make<TArray<FUAFContainerElementStruct>>();
				const TArray<FUAFContainerElementStruct> Elements = {
					{ TEXT("A (quoted, with parens)"), UUAFSystem::StaticClass(), 0.5f },
					{ TEXT("B"), nullptr, 2.f } };
				Source.SetConstantValue(Elements);
				UUAFSystem* BindingAsset = CreateAssetWithVariable(FAnimNextParamType::GetType<TArray<FUAFContainerElementStruct>>(), TEXT("SomeVar"));
				Source.SetBinding(MakeVariableSourceBinding(EUAFBindingSourceType::Variable, TEXT("SomeVar"), BindingAsset));

				FString Text;
				FBindableContainer::StaticStruct()->ExportText(Text, &Source, &Source, nullptr, PPF_None, nullptr, /*bAllowNativeOverride*/ true);

				FBindableContainer Imported;
				const TCHAR* Buffer = *Text;
				ASSERT_THAT(IsNotNull(FBindableContainer::StaticStruct()->ImportText(Buffer, &Imported, nullptr, PPF_None, GLog, TEXT("FBindableContainer"), /*bAllowNativeOverride*/ true)));

				ASSERT_THAT(IsTrue(Imported.GetValueType() == Source.GetValueType()));
				const TArray<FUAFContainerElementStruct>* ImportedElements = Imported.GetConstantValuePtr<TArray<FUAFContainerElementStruct>>();
				ASSERT_THAT(IsNotNull(ImportedElements));
				ASSERT_THAT(IsTrue(*ImportedElements == Elements));
				ASSERT_THAT(IsTrue(Imported.HasBinding()));
				ASSERT_THAT(IsTrue(Imported.GetBinding()->SourceVariable.GetName() == FName(TEXT("SomeVar"))));
				ASSERT_THAT(IsTrue(FBindableContainer::StaticStruct()->CompareScriptStruct(&Imported, &Source, PPF_None)));
			});
	}

	TEST_METHOD(Container_TextRoundTrip_ElementBindingsStayWithElements)
	{
		TestCommandBuilder
			.Do(TEXT("Elements that hold bindables keep their own bindings, and the container keeps its binding"), [&]()
			{
				UUAFSystem* BindingAsset = CreateAssetWithVariable(FAnimNextParamType::GetType<float>(), TEXT("ElementVar"));

				FUAFBindableElementStruct Element;
				Element.Weight.SetConstantValue(0.5f);
				Element.Weight.SetBinding(MakeVariableSourceBinding(EUAFBindingSourceType::Variable, TEXT("ElementVar"), BindingAsset));

				FBindableContainer Source = FBindableContainer::Make<TArray<FUAFBindableElementStruct>>();
				Source.SetConstantValue(TArray<FUAFBindableElementStruct>{ Element });
				Source.SetBinding(MakeVariableSourceBinding(EUAFBindingSourceType::Variable, TEXT("ContainerVar"), BindingAsset));

				FString Text;
				FBindableContainer::StaticStruct()->ExportText(Text, &Source, &Source, nullptr, PPF_None, nullptr, /*bAllowNativeOverride*/ true);

				FBindableContainer Imported;
				const TCHAR* Buffer = *Text;
				ASSERT_THAT(IsNotNull(FBindableContainer::StaticStruct()->ImportText(Buffer, &Imported, nullptr, PPF_None, GLog, TEXT("FBindableContainer"), /*bAllowNativeOverride*/ true)));

				ASSERT_THAT(IsTrue(Imported.HasBinding()));
				ASSERT_THAT(IsTrue(Imported.GetBinding()->SourceVariable.GetName() == FName(TEXT("ContainerVar"))));
				const TArray<FUAFBindableElementStruct>* ImportedElements = Imported.GetConstantValuePtr<TArray<FUAFBindableElementStruct>>();
				ASSERT_THAT(IsNotNull(ImportedElements));
				ASSERT_THAT(AreEqual(1, ImportedElements->Num()));
				ASSERT_THAT(IsTrue((*ImportedElements)[0].Weight.HasBinding()));
				ASSERT_THAT(IsTrue((*ImportedElements)[0].Weight.GetBinding()->SourceVariable.GetName() == FName(TEXT("ElementVar"))));
			});
	}

	TEST_METHOD(Container_TextRoundTrip_StringsWithUnbalancedParens)
	{
		TestCommandBuilder
			.Do(TEXT("A ')' inside a string element doesn't end the struct text early"), [&]()
			{
				const TArray<FString> Strings = { TEXT("x)"), TEXT("y") };
				FBindableContainer Source = FBindableContainer::Make<TArray<FString>>();
				Source.SetConstantValue(Strings);
				UUAFSystem* BindingAsset = CreateAssetWithVariable(FAnimNextParamType::GetType<TArray<FString>>(), TEXT("SomeVar"));
				Source.SetBinding(MakeVariableSourceBinding(EUAFBindingSourceType::Variable, TEXT("SomeVar"), BindingAsset));

				FString Text;
				FBindableContainer::StaticStruct()->ExportText(Text, &Source, &Source, nullptr, PPF_None, nullptr, /*bAllowNativeOverride*/ true);

				FBindableContainer Imported;
				const TCHAR* Buffer = *Text;
				ASSERT_THAT(IsNotNull(FBindableContainer::StaticStruct()->ImportText(Buffer, &Imported, nullptr, PPF_None, GLog, TEXT("FBindableContainer"), /*bAllowNativeOverride*/ true)));

				const TArray<FString>* ImportedStrings = Imported.GetConstantValuePtr<TArray<FString>>();
				ASSERT_THAT(IsNotNull(ImportedStrings));
				ASSERT_THAT(IsTrue(*ImportedStrings == Strings));
				ASSERT_THAT(IsTrue(Imported.HasBinding()));
				ASSERT_THAT(IsTrue(Imported.GetBinding()->SourceVariable.GetName() == FName(TEXT("SomeVar"))));
			});
	}

	TEST_METHOD(Container_NestedObjectReferences_AreReportedToGC)
	{
		TestCommandBuilder
			.Do(TEXT("Object pointers inside struct elements of the constant are collected as references"), [&]()
			{
				UObject* Target = NewObject<UUAFSystemFactory>(GetTransientPackage());
				FBindableContainer Container = FBindableContainer::Make<TArray<FUAFContainerElementStruct>>();
				Container.SetConstantValue(TArray<FUAFContainerElementStruct>{ { TEXT("Held"), Target, 1.f } });

				TArray<UObject*> Found;
				FReferenceFinder Finder(Found);
				Finder.AddPropertyReferencesWithStructARO(FBindableContainer::StaticStruct(), &Container);

				ASSERT_THAT(IsTrue(Found.Contains(Target)));
			});
	}

	TEST_METHOD(Container_TypedAccess_ChecksElementType)
	{
		TestCommandBuilder
			.Do(TEXT("Typed access refuses a different element type and allows reading object elements as a base class"), [&]()
			{
				const FBindableContainer Floats = FBindableContainer::Make<TArray<float>>();
				ASSERT_THAT(IsNotNull(Floats.GetConstantValuePtr<TArray<float>>()));
				ASSERT_THAT(IsNull(Floats.GetConstantValuePtr<TArray<int32>>()));
				ASSERT_THAT(IsNull(Floats.GetConstantValuePtr<TArray<double>>()));

				const FBindableContainer Systems = FBindableContainer::Make<TArray<TObjectPtr<UUAFSystem>>>();
				ASSERT_THAT(IsTrue(Systems.IsReadCompatibleType(FAnimNextParamType::GetType<TArray<TObjectPtr<UObject>>>())));
				const FBindableContainer Objects = FBindableContainer::Make<TArray<TObjectPtr<UObject>>>();
				ASSERT_THAT(IsFalse(Objects.IsReadCompatibleType(FAnimNextParamType::GetType<TArray<TObjectPtr<UUAFSystem>>>())));
			});
	}


	TEST_METHOD(Container_SetConstantValue_OnlyAcceptsElementsOfTheDeclaredClass)
	{
		TestCommandBuilder
			.Do(TEXT("Writes refuse base-class elements (a downcast) and accept derived-class elements (an upcast)"), [&]()
			{
				// A UUAFSystem container must not take TArray<UObject*> writes (SetConstantValue ensures on them, so only the check is
				// exercised here), and may still be read as TArray<UObject*>
				const FBindableContainer SystemsField = FBindableContainer::Make<TArray<TObjectPtr<UUAFSystem>>>();
				ASSERT_THAT(IsFalse(SystemsField.IsWriteCompatibleType(FAnimNextParamType::GetType<TArray<TObjectPtr<UObject>>>())));
				ASSERT_THAT(IsTrue(SystemsField.IsReadCompatibleType(FAnimNextParamType::GetType<TArray<TObjectPtr<UObject>>>())));

				// A UObject container accepts UUAFSystem elements
				const TArray<TObjectPtr<UUAFSystem>> Systems = { GetMutableDefault<UUAFSystem>() };
				FBindableContainer ObjectsField = FBindableContainer::Make<TArray<TObjectPtr<UObject>>>();
				ASSERT_THAT(IsTrue(ObjectsField.IsWriteCompatibleType(FAnimNextParamType::GetType<TArray<TObjectPtr<UUAFSystem>>>())));
				ObjectsField.SetConstantValue(Systems);
				const TArray<TObjectPtr<UObject>> Expected = { GetMutableDefault<UUAFSystem>() };
				const TArray<TObjectPtr<UObject>>* StoredObjects = ObjectsField.GetConstantValuePtr<TArray<TObjectPtr<UObject>>>();
				ASSERT_THAT(IsTrue(StoredObjects && *StoredObjects == Expected));
			});
	}
	TEST_METHOD(LegacyArrayLayouts_Load_IntoContainerConstants)
	{
		TestCommandBuilder
			.Do(TEXT("Plain object/float/struct arrays and TArray<FBindableObject> saved earlier load into container constants"), [&]()
			{
				FUAFLegacyArrayLayoutStruct Legacy;
				Legacy.Databases = MakeTestObjectList();
				Legacy.Floats = { 7.f, 8.f };
				Legacy.Elements = { { TEXT("Saved"), UPackage::StaticClass(), 3.f } };
				for (const TObjectPtr<UObject>& Object : Legacy.Databases)
				{
					FBindableObject& Element = Legacy.BindableDatabases.AddDefaulted_GetRef();
					Element.SetConstantValue(Object);
				}

				TArray<uint8> Bytes;
				{
					FMemoryWriter Writer(Bytes);
					FObjectAndNameAsStringProxyArchive WriterProxy(Writer, /*bInLoadIfFindFails*/ false);
					FUAFLegacyArrayLayoutStruct::StaticStruct()->SerializeTaggedProperties(WriterProxy, reinterpret_cast<uint8*>(&Legacy), FUAFLegacyArrayLayoutStruct::StaticStruct(), nullptr);
				}

				FUAFBindableArrayLayoutStruct Loaded;
				{
					FMemoryReader Reader(Bytes);
					FObjectAndNameAsStringProxyArchive ReaderProxy(Reader, /*bInLoadIfFindFails*/ false);
					FUAFBindableArrayLayoutStruct::StaticStruct()->SerializeTaggedProperties(ReaderProxy, reinterpret_cast<uint8*>(&Loaded), FUAFBindableArrayLayoutStruct::StaticStruct(), nullptr);
				}

				const TArray<TObjectPtr<UObject>>* Databases = Loaded.Databases.GetConstantValuePtr<TArray<TObjectPtr<UObject>>>();
				const TArray<TObjectPtr<UObject>>* BindableDatabases = Loaded.BindableDatabases.GetConstantValuePtr<TArray<TObjectPtr<UObject>>>();
				const TArray<float>* Floats = Loaded.Floats.GetConstantValuePtr<TArray<float>>();
				const TArray<FUAFContainerElementStruct>* Elements = Loaded.Elements.GetConstantValuePtr<TArray<FUAFContainerElementStruct>>();
				ASSERT_THAT(IsTrue(Databases && *Databases == Legacy.Databases));
				ASSERT_THAT(IsTrue(BindableDatabases && *BindableDatabases == Legacy.Databases));
				ASSERT_THAT(IsTrue(Floats && *Floats == Legacy.Floats));
				ASSERT_THAT(IsTrue(Elements && *Elements == Legacy.Elements));
			});
	}

	TEST_METHOD(DeclaredType_DeltaLoad_ConvertsSavedValues)
	{
		TestCommandBuilder
			.Do(TEXT("Delta-saved data from an older declared type converts into the new declared type on load"), [&]()
			{
				// The type fields equal the saved owner's default, so only the bag is saved
				FUAFFloatContainerOwner Saved;
				Saved.Values.SetConstantValue(TArray<float>{ 1.f, 2.f });
				const FUAFFloatContainerOwner SavedDefaults;
				TArray<uint8> Bytes;
				{
					FMemoryWriter Writer(Bytes);
					FObjectAndNameAsStringProxyArchive WriterProxy(Writer, /*bInLoadIfFindFails*/ false);
					FUAFFloatContainerOwner::StaticStruct()->SerializeTaggedProperties(WriterProxy, reinterpret_cast<uint8*>(&Saved),
						FUAFFloatContainerOwner::StaticStruct(), reinterpret_cast<const uint8*>(&SavedDefaults));
				}

				FUAFDoubleContainerOwner Loaded;
				const FUAFDoubleContainerOwner LoadedDefaults;
				{
					FMemoryReader Reader(Bytes);
					FObjectAndNameAsStringProxyArchive ReaderProxy(Reader, /*bInLoadIfFindFails*/ false);
					FUAFDoubleContainerOwner::StaticStruct()->SerializeTaggedProperties(ReaderProxy, reinterpret_cast<uint8*>(&Loaded),
						FUAFDoubleContainerOwner::StaticStruct(), reinterpret_cast<const uint8*>(&LoadedDefaults));
				}

				// Checked before any read, so a bag left in the old layout fails here instead of being read as the wrong type
				ASSERT_THAT(IsTrue(FAnimNextParamType::FromProperty(Loaded.Values.GetValueProperty()) == FAnimNextParamType::GetType<TArray<double>>()));
				ASSERT_THAT(IsTrue(Loaded.Values.GetValueType() == FAnimNextParamType::GetType<TArray<double>>()));
				const TArray<double>* Values = Loaded.Values.GetConstantValuePtr<TArray<double>>();
				ASSERT_THAT(IsTrue(Values && *Values == TArray<double>{ 1.0, 2.0 }));
			});
	}

	TEST_METHOD(DeclaredType_FullLoad_KeepsDeclaredType)
	{
		TestCommandBuilder
			.Do(TEXT("Data saved with its type fields (no defaults, as in an instanced struct) keeps the declared type on load"), [&]()
			{
				FUAFFloatContainerOwner Saved;
				Saved.Values.SetConstantValue(TArray<float>{ 1.f, 2.f });
				TArray<uint8> Bytes;
				{
					FMemoryWriter Writer(Bytes);
					FObjectAndNameAsStringProxyArchive WriterProxy(Writer, /*bInLoadIfFindFails*/ false);
					FUAFFloatContainerOwner::StaticStruct()->SerializeTaggedProperties(WriterProxy, reinterpret_cast<uint8*>(&Saved),
						FUAFFloatContainerOwner::StaticStruct(), nullptr);
				}

				FUAFDoubleContainerOwner Loaded;
				{
					FMemoryReader Reader(Bytes);
					FObjectAndNameAsStringProxyArchive ReaderProxy(Reader, /*bInLoadIfFindFails*/ false);
					FUAFDoubleContainerOwner::StaticStruct()->SerializeTaggedProperties(ReaderProxy, reinterpret_cast<uint8*>(&Loaded),
						FUAFDoubleContainerOwner::StaticStruct(), nullptr);
				}

				ASSERT_THAT(IsTrue(Loaded.Values.GetValueType() == FAnimNextParamType::GetType<TArray<double>>()));
				ASSERT_THAT(IsTrue(FAnimNextParamType::FromProperty(Loaded.Values.GetValueProperty()) == FAnimNextParamType::GetType<TArray<double>>()));
				const TArray<double>* Values = Loaded.Values.GetConstantValuePtr<TArray<double>>();
				ASSERT_THAT(IsTrue(Values && *Values == TArray<double>{ 1.0, 2.0 }));
			});
	}

	TEST_METHOD(DeclaredType_Paste_ConvertsIntoDeclaredType)
	{
		TestCommandBuilder
			.Do(TEXT("Pasting another container's text keeps the declared type and converts the pasted values into it"), [&]()
			{
				FBindableContainer Source = FBindableContainer::Make<TArray<float>>();
				Source.SetConstantValue(TArray<float>{ 1.f, 2.f });
				FString Text;
				FBindableContainer::StaticStruct()->ExportText(Text, &Source, &Source, nullptr, PPF_None, nullptr, /*bAllowNativeOverride*/ true);

				FBindableContainer Target = FBindableContainer::Make<TArray<double>>();
				const TCHAR* Buffer = *Text;
				ASSERT_THAT(IsNotNull(FBindableContainer::StaticStruct()->ImportText(Buffer, &Target, nullptr, PPF_None, GLog, TEXT("FBindableContainer"), /*bAllowNativeOverride*/ true)));

				ASSERT_THAT(IsTrue(Target.GetValueType() == FAnimNextParamType::GetType<TArray<double>>()));
				const TArray<double>* Values = Target.GetConstantValuePtr<TArray<double>>();
				ASSERT_THAT(IsTrue(Values && *Values == TArray<double>{ 1.0, 2.0 }));
			});
	}
};

// FBindableStruct: a function's struct return value is copied as its struct type, a binding that fails gives the constant,
// and falling back to an empty constant destroys the old value.
// The source structs hold arrays, so a raw copy would share their allocations.
TEST_CLASS(FBindableStructTests, "Animation.UAF.Functional")
{
	TEST_METHOD(EmptyConstant_ResetsValueWithoutLeaking)
	{
		TestCommandBuilder
			.Do(TEXT("Falling back to an empty constant destroys the old value before resetting it"), [this]()
			{
				FUAFLiveCountTestStruct Value;
				Value.Value = 5;
				const int32 NumLiveBefore = FUAFLiveCountTestStruct::NumLive;

				FBindableStruct Unbound(FUAFLiveCountTestStruct::StaticStruct());
				Unbound.GetValue(nullptr, Value);
				ASSERT_THAT(AreEqual(0, Value.Value));
				ASSERT_THAT(AreEqual(NumLiveBefore, FUAFLiveCountTestStruct::NumLive));

				// A binding without a source falls back the same way
				Value.Value = 5;
				FBindableStruct Bound(FUAFLiveCountTestStruct::StaticStruct());
				Bound.SetBinding(FUAFPropertyBinding());
				FUAFAssetInstance Instance;
				Bound.GetValue(&Instance, Value);
				ASSERT_THAT(AreEqual(0, Value.Value));
				ASSERT_THAT(AreEqual(NumLiveBefore, FUAFLiveCountTestStruct::NumLive));
			});
	}

	TEST_METHOD(FunctionReturningAnotherStruct_FallsBackToConstant)
	{
		TestCommandBuilder
			.Do(TEXT("A function returning a different struct of the same size gives the constant"), [this]()
			{
				const UScriptStruct* ReturnStruct = FUAFLiveCountTestStruct::StaticStruct();
				UUAFSystem* Asset = CreateAssetWithParameterlessFunction(TEXT("GetSource"), ReturnStruct->GetStructCPPName(),
					TEXT("(Value=7)"), FName(ReturnStruct->GetPathName()));
				ASSERT_THAT(IsNotNull(Asset));
				FUAFAssetInstance Instance;
				FFixture::InitInstanceFromAsset(Instance, Asset);

				// Both are four bytes, so only the type tells them apart
				const FColor Constant(1, 2, 3, 4);
				FBindableStruct Field(Constant);
				Field.SetBinding(MakeFunctionBinding(TEXT("GetSource"), Asset));

				TestRunner->AddExpectedError(TEXT("single-output copy-out failed for 'GetSource'"), EAutomationExpectedErrorFlags::Contains, 1);
				FColor Value;
				Field.GetValue(&Instance, Value);
				ASSERT_THAT(IsTrue(Value == Constant));
			});
	}

	TEST_METHOD(RawReturnIntoStructOwningMemory_IsRefused)
	{
		TestCommandBuilder
			.Do(TEXT("An untyped return value is not byte-copied out of a struct that owns memory"), [this]()
			{
				const UScriptStruct* ReturnStruct = FUAFArrayBindingSourceStruct::StaticStruct();
				UUAFSystem* Asset = CreateAssetWithParameterlessFunction(TEXT("GetSource"), ReturnStruct->GetStructCPPName(),
					TEXT("(Floats=(1.000000,2.000000))"), FName(ReturnStruct->GetPathName()));
				ASSERT_THAT(IsNotNull(Asset));
				FUAFAssetInstance Instance;
				FFixture::InitInstanceFromAsset(Instance, Asset);
				FUAFRigVMComponent* Component = Instance.TryGetComponent<FUAFRigVMComponent>();
				ASSERT_THAT(IsNotNull(Component));

				FUAFArrayBindingSourceStruct Value;
				Value.Floats = { 99.f };
				UE::UAF::FFunctionArg ReturnValue = UE::UAF::FFunctionArg::ReturnValue(&Value, sizeof(Value));

				TestRunner->AddExpectedError(TEXT("single-output copy-out failed for 'GetSource'"), EAutomationExpectedErrorFlags::Contains, 1);
				const bool bCalled = Component->CallFunction(
					UE::UAF::FFunctionCall::ReturnValueFunctionCall(MakeFunctionBinding(TEXT("GetSource"), Asset).FunctionCall.GetFunction(), ReturnValue));
				ASSERT_THAT(IsFalse(bCalled));
				ASSERT_THAT(IsTrue(Value.Floats == TArray<float>{ 99.f }));
			});
	}

	TEST_METHOD(FunctionBinding_CopiesReturnValueAsStruct)
	{
		TestCommandBuilder
			.Do(TEXT("Each resolve of a function returning a struct gets its own copy of the struct's array"), [this]()
			{
				// RigVM finds basic types such as bool by object name, so the struct's sub-pins must not be named after them
				const UScriptStruct* ReturnStruct = FUAFArrayBindingSourceStruct::StaticStruct();
				UUAFSystem* Asset = CreateAssetWithParameterlessFunction(TEXT("GetSource"), ReturnStruct->GetStructCPPName(),
					TEXT("(Floats=(1.000000,2.000000))"), FName(ReturnStruct->GetPathName()));
				ASSERT_THAT(IsNotNull(Asset));
				FUAFAssetInstance Instance;
				FFixture::InitInstanceFromAsset(Instance, Asset);

				FUAFArrayBindingSourceStruct Constant;
				Constant.Floats = { 99.f };
				FBindableStruct Field(Constant);
				Field.SetBinding(MakeFunctionBinding(TEXT("GetSource"), Asset));

				FUAFArrayBindingSourceStruct First;
				Field.GetValue(&Instance, First);
				FUAFArrayBindingSourceStruct Second;
				Field.GetValue(&Instance, Second);

				ASSERT_THAT(IsTrue(First.Floats == TArray<float>{ 1.f, 2.f }));
				ASSERT_THAT(IsTrue(Second.Floats == TArray<float>{ 1.f, 2.f }));
				ASSERT_THAT(IsTrue(First.Floats.GetData() != Second.Floats.GetData()));
			});
	}

	TEST_METHOD(VariableOfAnotherStruct_FallsBackToConstant)
	{
		TestCommandBuilder
			.Do(TEXT("A variable holding a different struct type gives the constant"), [this]()
			{
				const FName VariableName(TEXT("Source"));
				UUAFSystem* Asset = CreateAssetWithVariable(FAnimNextParamType::GetType<FUAFConversionSourceStruct>(), VariableName);
				FUAFAssetInstance Instance;
				FFixture::InitInstanceFromAsset(Instance, Asset);

				FUAFArrayBindingSourceStruct Constant;
				Constant.Floats = { 99.f };
				FBindableStruct Field(Constant);
				Field.SetBinding(MakeVariableSourceBinding(EUAFBindingSourceType::Variable, VariableName, Asset));

				FUAFArrayBindingSourceStruct Value;
				Field.GetValue(&Instance, Value);
				ASSERT_THAT(IsTrue(Value.Floats == TArray<float>{ 99.f }));
			});
	}

	TEST_METHOD(UnresolvedSubProperty_FallsBackToConstant)
	{
		TestCommandBuilder
			.Do(TEXT("A sub-property path that does not resolve gives the constant"), [this]()
			{
				const FName VariableName(TEXT("Source"));
				UUAFSystem* Asset = CreateAssetWithVariable(FAnimNextParamType::GetType<FUAFConversionSourceStruct>(), VariableName);
				FUAFAssetInstance Instance;
				FFixture::InitInstanceFromAsset(Instance, Asset);

				FUAFArrayBindingSourceStruct Constant;
				Constant.Floats = { 99.f };
				FBindableStruct Field(Constant);
				Field.SetBinding(MakeVariableSourceBinding(EUAFBindingSourceType::SubProperty, VariableName, Asset, TEXT("Missing")));

				FUAFArrayBindingSourceStruct Value;
				Field.GetValue(&Instance, Value);
				ASSERT_THAT(IsTrue(Value.Floats == TArray<float>{ 99.f }));
			});
	}
};

#endif // WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS
