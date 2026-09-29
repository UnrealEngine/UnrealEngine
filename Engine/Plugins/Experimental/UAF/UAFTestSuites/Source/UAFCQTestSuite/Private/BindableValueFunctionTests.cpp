// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

#include "UAFTestsUtilities.h"
#include "UAFTestBlueprintLibrary.h"
#include "FunctionReferenceTestTypes.h"
#include "CQTest.h"

#include "AnimNextFunctionReference.h"
#include "AnimNextRigVMAsset.h"
#include "BindingPropertyUtils.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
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
#include "UncookedOnlyUtils.h"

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
	const FString& InDefaultValue)
{
	UUAFSystem* Asset = CastChecked<UUAFSystem>(
		UAFTestsUtilities::CreateFactoryObject(
			NewObject<UUAFSystemFactory>(GetTransientPackage()),
			UUAFSystem::StaticClass()));

	URigVMLibraryNode* FuncNode = UAFTestsUtilities::AddFunctionNode(Asset, InFunctionName);
	UAFTestsUtilities::AddPin(Asset, FuncNode, ERigVMPinDirection::Output,
		TEXT("ReturnValue"), InReturnCPPType, NAME_None, InDefaultValue);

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
	Binding.SourceFunction = FAnimNextFunctionReference::FromEventName(UE::UAF::UncookedOnly::FUtils::MakeFunctionWrapperEventFName(InFunctionName), InAsset);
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
	Binding.SourceFunction = FAnimNextFunctionReference::FromHeader(TempHeader, InAsset);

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
				Binding.SourceFunction = FAnimNextFunctionReference::FromEventName(UE::UAF::UncookedOnly::FUtils::MakeFunctionWrapperEventFName(TEXT("NonExistentFunction")), Asset);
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
				Binding.SourceFunction = FAnimNextFunctionReference::FromHeader(HeaderWithStaleEvent, Asset);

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
				Binding.SourceFunction = MakeStaleVariantGuidReference(Header, Asset);

				FBindableFloat Field;
				Field.SetConstantValue(0.0f);
				Field.SetBinding(MoveTemp(Binding));

				const int32 NumReStamped = UE::UAF::UncookedOnly::BindingPropertyUtils::ReStampStaleFunctionReferences(
					FBindableFloat::StaticStruct(), &Field);
				ASSERT_THAT(AreEqual(1, NumReStamped));
				ASSERT_THAT(IsNotNull(Field.GetBinding()));
				ASSERT_THAT(AreEqual(Header.LibraryPointer.GetGuid(), Field.GetBinding()->SourceFunction.GetFunctionGuid()));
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
				Binding.SourceFunction = MakeStaleVariantGuidReference(Header, Asset);

				const int32 NumReStamped = UE::UAF::UncookedOnly::BindingPropertyUtils::ReStampStaleFunctionReferences(
					FUAFPropertyBinding::StaticStruct(), &Binding);
				ASSERT_THAT(AreEqual(1, NumReStamped));
				ASSERT_THAT(AreEqual(Header.LibraryPointer.GetGuid(), Binding.SourceFunction.GetFunctionGuid()));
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
				Binding.SourceFunction = MakeStaleVariantGuidReference(Header, Asset);

				TInstancedStruct<UE::UAF::FUAFAnimNodeDesc> Base;
				Base.InitializeAs<UE::UAF::FUAFTwoWayBlendDesc>();
				Base.GetMutable<UE::UAF::FUAFTwoWayBlendDesc>().Alpha.SetBinding(MoveTemp(Binding));

				UE::UAF::FUAFAnimNodeDescEx DescEx;
				DescEx.SetBase(Base);

				// SetBase bakes a copy of the desc tree; both copies carry the stale Guid at this point
				const UE::UAF::FUAFTwoWayBlendDesc* BakedDesc = DescEx.Get().GetPtr<UE::UAF::FUAFTwoWayBlendDesc>();
				ASSERT_THAT(IsNotNull(BakedDesc));
				ASSERT_THAT(IsNotNull(BakedDesc->Alpha.GetBinding()));
				ASSERT_THAT(AreEqual(Header.Variant.Guid, BakedDesc->Alpha.GetBinding()->SourceFunction.GetFunctionGuid()));

				const int32 NumReStamped = UE::UAF::UncookedOnly::BindingPropertyUtils::ReStampStaleFunctionReferences(
					UE::UAF::FUAFAnimNodeDescEx::StaticStruct(), &DescEx);
				ASSERT_THAT(AreEqual(2, NumReStamped));

				const UE::UAF::FUAFTwoWayBlendDesc* BaseDesc = DescEx.GetBase().GetPtr<UE::UAF::FUAFTwoWayBlendDesc>();
				ASSERT_THAT(IsNotNull(BaseDesc));
				ASSERT_THAT(IsNotNull(BaseDesc->Alpha.GetBinding()));
				ASSERT_THAT(AreEqual(Header.LibraryPointer.GetGuid(), BaseDesc->Alpha.GetBinding()->SourceFunction.GetFunctionGuid()));

				BakedDesc = DescEx.Get().GetPtr<UE::UAF::FUAFTwoWayBlendDesc>();
				ASSERT_THAT(IsNotNull(BakedDesc));
				ASSERT_THAT(AreEqual(Header.LibraryPointer.GetGuid(), BakedDesc->Alpha.GetBinding()->SourceFunction.GetFunctionGuid()));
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
};

#endif // WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS
