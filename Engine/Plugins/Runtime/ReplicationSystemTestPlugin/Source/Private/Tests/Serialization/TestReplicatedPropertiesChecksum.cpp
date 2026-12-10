// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/Serialization/TestReplicatedPropertiesChecksum.h"

#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "Containers/StringView.h"
#include "Iris/Core/IrisLog.h"
#include "Iris/Serialization/ReplicatedPropertiesChecksum.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Misc/StringBuilder.h"
#include "UObject/Class.h"

namespace UE::Net::Private
{

static const FProperty* GetProperty(const UStruct* Struct, FName PropertyName)
{
	return Struct->FindPropertyByName(PropertyName);
}

/** Checksums one named property, without folding the owning struct's name. */
static uint64 ChecksumProperty(const UStruct* Struct, FName PropertyName, EReplicatedPropertiesChecksumFlags Flags = EReplicatedPropertiesChecksumFlags::None)
{
	const FProperty* Properties[] = { GetProperty(Struct, PropertyName) };
	return ComputeReplicatedPropertiesChecksum(MakeArrayView(Properties, 1), Flags);
}

UE_NET_TEST(TestReplicatedPropertiesChecksum, DetectsPropertyTypeChangeOfSameSize)
{
	const UStruct* BaseStruct = FTestPropChecksum_Base::StaticStruct();
	const UStruct* TypeSwapStruct = FTestPropChecksum_TypeSwap::StaticStruct();

	// Documents why the aggregate size guards this replaces could not catch a type swap.
	UE_NET_ASSERT_EQ(BaseStruct->GetStructureSize(), TypeSwapStruct->GetStructureSize());

	const FProperty* BaseProperties[] = { GetProperty(BaseStruct, "A"), GetProperty(BaseStruct, "B") };
	const FProperty* TypeSwapProperties[] = { GetProperty(TypeSwapStruct, "A"), GetProperty(TypeSwapStruct, "B") };

	UE_NET_ASSERT_NE(
		ComputeReplicatedPropertiesChecksum(MakeArrayView(BaseProperties, 2)),
		ComputeReplicatedPropertiesChecksum(MakeArrayView(TypeSwapProperties, 2)));
}

UE_NET_TEST(TestReplicatedPropertiesChecksum, DetectsAddOneRemoveOne)
{
	const UStruct* BeforeStruct = FTestPropChecksum_AddRemoveBefore::StaticStruct();
	const UStruct* AfterStruct = FTestPropChecksum_AddRemoveAfter::StaticStruct();

	// Neither size nor alignment moves, so only a property aware checksum can tell these apart.
	UE_NET_ASSERT_EQ(BeforeStruct->GetStructureSize(), AfterStruct->GetStructureSize());
	UE_NET_ASSERT_EQ(BeforeStruct->GetMinAlignment(), AfterStruct->GetMinAlignment());

	const FProperty* BeforeProperties[] = { GetProperty(BeforeStruct, "A"), GetProperty(BeforeStruct, "B"), GetProperty(BeforeStruct, "Removed") };
	const FProperty* AfterProperties[] = { GetProperty(AfterStruct, "A"), GetProperty(AfterStruct, "B"), GetProperty(AfterStruct, "Added") };

	UE_NET_ASSERT_NE(
		ComputeReplicatedPropertiesChecksum(MakeArrayView(BeforeProperties, 3)),
		ComputeReplicatedPropertiesChecksum(MakeArrayView(AfterProperties, 3)));
}

UE_NET_TEST(TestReplicatedPropertiesChecksum, DetectsPropertyRename)
{
	const UStruct* BaseStruct = FTestPropChecksum_Base::StaticStruct();
	const UStruct* RenamedStruct = FTestPropChecksum_Renamed::StaticStruct();

	UE_NET_ASSERT_NE(ChecksumProperty(BaseStruct, "B"), ChecksumProperty(RenamedStruct, "C"));
}

UE_NET_TEST(TestReplicatedPropertiesChecksum, DetectsPropertyReorder)
{
	const UStruct* BaseStruct = FTestPropChecksum_Base::StaticStruct();
	const FProperty* PropertyA = GetProperty(BaseStruct, "A");
	const FProperty* PropertyB = GetProperty(BaseStruct, "B");

	const FProperty* InOrder[] = { PropertyA, PropertyB };
	const FProperty* Reversed[] = { PropertyB, PropertyA };

	UE_NET_ASSERT_NE(ComputeReplicatedPropertiesChecksum(MakeArrayView(InOrder, 2)), ComputeReplicatedPropertiesChecksum(MakeArrayView(Reversed, 2)));
}

UE_NET_TEST(TestReplicatedPropertiesChecksum, DistinguishesIdenticallyShapedStructTypes)
{
	UE_NET_ASSERT_NE(
		ComputeReplicatedPropertiesChecksum(FTestPropChecksum_Base::StaticStruct()),
		ComputeReplicatedPropertiesChecksum(FTestPropChecksum_BaseCopy::StaticStruct()));
}

UE_NET_TEST(TestReplicatedPropertiesChecksum, DetectsNativeBoolVersusBitfield)
{
	UE_NET_ASSERT_NE(
		ChecksumProperty(FTestPropChecksum_NativeBool::StaticStruct(), "bFlag"),
		ChecksumProperty(FTestPropChecksum_BitfieldBool::StaticStruct(), "bFlag"));
}

UE_NET_TEST(TestReplicatedPropertiesChecksum, DetectsStaticArrayDimensionChange)
{
	UE_NET_ASSERT_NE(ChecksumProperty(FTestPropChecksum_CArray2::StaticStruct(), "A"), ChecksumProperty(FTestPropChecksum_CArray4::StaticStruct(), "A"));
}

UE_NET_TEST(TestReplicatedPropertiesChecksum, DetectsContainerInnerTypeChange)
{
	const uint64 ArrayOfInt32Checksum = ChecksumProperty(FTestPropChecksum_TArrayInt32::StaticStruct(), "A");
	const uint64 ArrayOfFloatChecksum = ChecksumProperty(FTestPropChecksum_TArrayFloat::StaticStruct(), "A");

	UE_NET_ASSERT_NE(ArrayOfInt32Checksum, ArrayOfFloatChecksum);
}

UE_NET_TEST(TestReplicatedPropertiesChecksum, DetectsNestedStructChangeThroughContainer)
{
	UE_NET_ASSERT_NE(
		ChecksumProperty(FTestPropChecksum_TArrayOfBase::StaticStruct(), "A"),
		ChecksumProperty(FTestPropChecksum_TArrayOfTypeSwap::StaticStruct(), "A"));
}

UE_NET_TEST(TestReplicatedPropertiesChecksum, DetectsEnumTypeChange)
{
	// Same property class, size and offset, so only folding the enum's name catches this.
	UE_NET_ASSERT_NE(ChecksumProperty(FTestPropChecksum_EnumA::StaticStruct(), "A"), ChecksumProperty(FTestPropChecksum_EnumB::StaticStruct(), "A"));
}

UE_NET_TEST(TestReplicatedPropertiesChecksum, DetectsObjectPropertyClassChange)
{
	UE_NET_ASSERT_NE(
		ChecksumProperty(FTestPropChecksum_ObjectPtr::StaticStruct(), "A"),
		ChecksumProperty(FTestPropChecksum_ObjectPtrDerived::StaticStruct(), "A"));
}

UE_NET_TEST(TestReplicatedPropertiesChecksum, DetectsInterfacePropertyClassChange)
{
	UE_NET_ASSERT_NE(
		ChecksumProperty(FTestPropChecksum_Interface::StaticStruct(), "A"),
		ChecksumProperty(FTestPropChecksum_InterfaceOther::StaticStruct(), "A"));
}

UE_NET_TEST(TestReplicatedPropertiesChecksum, DetectsNestedStructTypeChangeWithIdenticalMemberName)
{
	UE_NET_ASSERT_NE(
		ChecksumProperty(FTestPropChecksum_StructMember::StaticStruct(), "A"),
		ChecksumProperty(FTestPropChecksum_StructMemberSwapped::StaticStruct(), "A"));
}

UE_NET_TEST(TestReplicatedPropertiesChecksum, SuperStructMembersAreFoldedBaseFirst)
{
	// The breakdown comes from the same traversal as the hash, so it shows both that inherited members are
	// folded and that they come before the derived struct's own members.
	TUtf8StringBuilder<1024> DetailsText;
	AppendReplicatedPropertiesChecksumDetails(DetailsText, FTestPropChecksum_Derived::StaticStruct());
	const FUtf8StringView DetailsView = DetailsText.ToView();

	const int32 InheritedIndex = DetailsView.Find(UTF8TEXTVIEW("IntProperty A"));
	const int32 OwnIndex = DetailsView.Find(UTF8TEXTVIEW("IntProperty C"));

	UE_NET_ASSERT_NE(InheritedIndex, INDEX_NONE);
	UE_NET_ASSERT_NE(DetailsView.Find(UTF8TEXTVIEW("FloatProperty B")), INDEX_NONE);
	UE_NET_ASSERT_TRUE(InheritedIndex < OwnIndex);
}

UE_NET_TEST(TestReplicatedPropertiesChecksum, SkipsNotReplicatedMembersByDefault)
{
	const UStruct* Struct = FTestPropChecksum_WithNotReplicated::StaticStruct();
	const FProperty* AllProperties[] =
	{
		GetProperty(Struct, "A"),
		GetProperty(Struct, "B"),
		GetProperty(Struct, "Skipped"),
	};
	const FProperty* ReplicatedProperties[] = { AllProperties[0], AllProperties[1] };

	UE_NET_ASSERT_EQ(
		ComputeReplicatedPropertiesChecksum(MakeArrayView(AllProperties, 3)),
		ComputeReplicatedPropertiesChecksum(MakeArrayView(ReplicatedProperties, 2)));

	UE_NET_ASSERT_NE(
		ComputeReplicatedPropertiesChecksum(MakeArrayView(AllProperties, 3), EReplicatedPropertiesChecksumFlags::IncludeNotReplicatedProperties),
		ComputeReplicatedPropertiesChecksum(MakeArrayView(ReplicatedProperties, 2), EReplicatedPropertiesChecksumFlags::IncludeNotReplicatedProperties));
}

UE_NET_TEST(TestReplicatedPropertiesChecksum, FlagsAreFoldedIntoTheValue)
{
	// Base has no NotReplicated members and no struct members, so neither flag changes which members get walked.
	// A difference can then only come from the flags being folded, not from a different traversal.
	const UStruct* Struct = FTestPropChecksum_Base::StaticStruct();
	const uint64 PlainChecksum = ComputeReplicatedPropertiesChecksum(Struct);

	UE_NET_ASSERT_NE(PlainChecksum, ComputeReplicatedPropertiesChecksum(Struct, EReplicatedPropertiesChecksumFlags::IncludeNotReplicatedProperties));
	UE_NET_ASSERT_NE(PlainChecksum, ComputeReplicatedPropertiesChecksum(Struct, EReplicatedPropertiesChecksumFlags::SkipNestedStructMembers));

	// The flag bits themselves are folded, not just whether any flag is set.
	UE_NET_ASSERT_NE(
		ComputeReplicatedPropertiesChecksum(Struct, EReplicatedPropertiesChecksumFlags::IncludeNotReplicatedProperties),
		ComputeReplicatedPropertiesChecksum(Struct, EReplicatedPropertiesChecksumFlags::SkipNestedStructMembers));
}

UE_NET_TEST(TestReplicatedPropertiesChecksum, TraversesDeeplyNestedStructs)
{
	const UStruct* DeepStruct = FTestPropChecksum_DeepNested::StaticStruct();
	const uint64 DeepChecksum = ComputeReplicatedPropertiesChecksum(DeepStruct);

	UE_NET_ASSERT_NE(DeepChecksum, uint64(0));
	UE_NET_ASSERT_EQ(DeepChecksum, ComputeReplicatedPropertiesChecksum(DeepStruct));

	// Comparing checksums cannot show what the traversal did, since the flags are folded in either way.
	// The breakdown lists only what was actually walked, so the deepest type name is the proof in both directions.
	TUtf8StringBuilder<1024> DefaultText;
	AppendReplicatedPropertiesChecksumDetails(DefaultText, DeepStruct);
	UE_NET_ASSERT_TRUE(DefaultText.ToView().Contains(UTF8TEXTVIEW("TestPropChecksum_Base")));

	TUtf8StringBuilder<1024> SkippedText;
	AppendReplicatedPropertiesChecksumDetails(SkippedText, DeepStruct, EReplicatedPropertiesChecksumFlags::SkipNestedStructMembers);
	const FUtf8StringView SkippedView = SkippedText.ToView();

	UE_NET_ASSERT_TRUE(SkippedView.Contains(UTF8TEXTVIEW("TestPropChecksum_StructMember (reference)")));
	UE_NET_ASSERT_FALSE(SkippedView.Contains(UTF8TEXTVIEW("TestPropChecksum_Base")));
}

UE_NET_TEST(TestReplicatedPropertiesChecksum, HandlesEmptyStructAndNull)
{
	const uint64 EmptyChecksum = ComputeReplicatedPropertiesChecksum(FTestPropChecksum_Empty::StaticStruct());

	// Non-zero because the version and the struct's type name are folded even with no members.
	UE_NET_ASSERT_NE(EmptyChecksum, uint64(0));
	UE_NET_ASSERT_EQ(EmptyChecksum, ComputeReplicatedPropertiesChecksum(FTestPropChecksum_Empty::StaticStruct()));

	UE_NET_ASSERT_EQ(ComputeReplicatedPropertiesChecksum(static_cast<const UStruct*>(nullptr)), uint64(0));
}

UE_NET_TEST(TestReplicatedPropertiesChecksum, IsStableAcrossCalls)
{
	const UStruct* Structs[] =
	{
		FTestPropChecksum_Base::StaticStruct(),
		FTestPropChecksum_TypeSwap::StaticStruct(),
		FTestPropChecksum_Derived::StaticStruct(),
		FTestPropChecksum_Canary::StaticStruct(),
	};

	for (const UStruct* Struct : Structs)
	{
		const uint64 FirstChecksum = ComputeReplicatedPropertiesChecksum(Struct);
		UE_NET_ASSERT_NE(FirstChecksum, uint64(0));
		UE_NET_ASSERT_EQ_MSG(FirstChecksum, ComputeReplicatedPropertiesChecksum(Struct), FString::Printf(TEXT("Unstable checksum for %s"), *Struct->GetName()));
	}
}

UE_NET_TEST(TestReplicatedPropertiesChecksum, DetailsBreakdownMatchesTheComputedChecksum)
{
	const UStruct* Struct = FTestPropChecksum_DeepNested::StaticStruct();

	TUtf8StringBuilder<4096> DetailsText;
	AppendReplicatedPropertiesChecksumDetails(DetailsText, Struct);
	const FUtf8StringView DetailsView = DetailsText.ToView();

	UE_NET_ASSERT_FALSE(DetailsView.IsEmpty());

	// The outer struct, the struct two levels down, and the indentation the nesting produces.
	UE_NET_ASSERT_TRUE(DetailsView.Contains(UTF8TEXTVIEW("TestPropChecksum_DeepNested")));
	UE_NET_ASSERT_TRUE(DetailsView.Contains(UTF8TEXTVIEW("TestPropChecksum_Base")));
	UE_NET_ASSERT_TRUE(DetailsView.Contains(UTF8TEXTVIEW("\n    ")));

	// The breakdown must report the same value the hashing entry point returns, which is the whole reason
	// both are produced by one traversal.
	TUtf8StringBuilder<32> ExpectedChecksumText;
	ExpectedChecksumText.Appendf(UTF8TEXT("0x%016llxULL"), ComputeReplicatedPropertiesChecksum(Struct));
	UE_NET_ASSERT_TRUE(DetailsView.Contains(ExpectedChecksumText.ToView()));
}

UE_NET_TEST(TestReplicatedPropertiesChecksum, BreakdownDescribesWhatThePerTypeBranchesFold)
{
	// A value that moves the checksum has to move the breakdown too. Without this the text can stay identical
	// across a change, and the breakdown cannot do the one job it exists for, naming the member that changed.
	TUtf8StringBuilder<512> NativeBoolText;
	AppendReplicatedPropertiesChecksumDetails(NativeBoolText, FTestPropChecksum_NativeBool::StaticStruct());
	UE_NET_ASSERT_TRUE(NativeBoolText.ToView().Contains(UTF8TEXTVIEW("(native bool)")));

	TUtf8StringBuilder<512> BitfieldText;
	AppendReplicatedPropertiesChecksumDetails(BitfieldText, FTestPropChecksum_BitfieldBool::StaticStruct());
	UE_NET_ASSERT_TRUE(BitfieldText.ToView().Contains(UTF8TEXTVIEW("(bitfield)")));

	TUtf8StringBuilder<512> EnumText;
	AppendReplicatedPropertiesChecksumDetails(EnumText, FTestPropChecksum_EnumA::StaticStruct());
	UE_NET_ASSERT_TRUE(EnumText.ToView().Contains(UTF8TEXTVIEW("(enum ETestPropChecksumEnumA)")));

	TUtf8StringBuilder<512> ObjectText;
	AppendReplicatedPropertiesChecksumDetails(ObjectText, FTestPropChecksum_ObjectPtrDerived::StaticStruct());
	UE_NET_ASSERT_TRUE(ObjectText.ToView().Contains(UTF8TEXTVIEW("(class TestPropChecksumObject)")));

	TUtf8StringBuilder<512> InterfaceText;
	AppendReplicatedPropertiesChecksumDetails(InterfaceText, FTestPropChecksum_Interface::StaticStruct());
	UE_NET_ASSERT_TRUE(InterfaceText.ToView().Contains(UTF8TEXTVIEW("(interface TestPropChecksumInterfaceA)")));

	// The canary is the only fixture carrying a class and a soft class member.
	TUtf8StringBuilder<2048> CanaryText;
	AppendReplicatedPropertiesChecksumDetails(CanaryText, FTestPropChecksum_Canary::StaticStruct());
	UE_NET_ASSERT_TRUE(CanaryText.ToView().Contains(UTF8TEXTVIEW("(meta class TestPropChecksumObject)")));
}

UE_NET_TEST(TestReplicatedPropertiesChecksum, ValidateReportsMatchAndMismatch)
{
	const UStruct* Struct = FTestPropChecksum_Base::StaticStruct();
	const uint64 ExpectedChecksum = ComputeReplicatedPropertiesChecksum(Struct);

	uint64 ActualChecksum = 0;
	UE_NET_ASSERT_TRUE(ValidateReplicatedPropertiesChecksum(
		Struct, ExpectedChecksum, UTF8TEXT("TestReplicatedPropertiesChecksum"), EReplicatedPropertiesChecksumFlags::None, &ActualChecksum));
	UE_NET_ASSERT_EQ(ActualChecksum, ExpectedChecksum);

	// The mismatch path is the one the serializer guards act on, so it needs the return value and the reported
	// actual checksum covered. The mismatch is expected here, so keep its error out of the log.
	{
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogIris, ELogVerbosity::Fatal);

		uint64 MismatchChecksum = 0;
		UE_NET_ASSERT_FALSE(ValidateReplicatedPropertiesChecksum(
			Struct, ExpectedChecksum + 1, UTF8TEXT("TestReplicatedPropertiesChecksum"), EReplicatedPropertiesChecksumFlags::None, &MismatchChecksum));
		UE_NET_ASSERT_EQ(MismatchChecksum, ExpectedChecksum);

		// Callers that only want the boolean pass no out parameter.
		UE_NET_ASSERT_FALSE(ValidateReplicatedPropertiesChecksum(Struct, ExpectedChecksum + 1, UTF8TEXT("TestReplicatedPropertiesChecksum")));
	}
}

UE_NET_TEST(TestReplicatedPropertiesChecksum, GoldenValueForCanaryStructIsStable)
{
	// Catches an unintended change to the checksum format. Do not update without bumping the version.
	constexpr uint64 ExpectedCanaryChecksum = 0x17e91dc796a5bba1ULL;

	UE_NET_ASSERT_EQ(ReplicatedPropertiesChecksumVersion, 1U);
	UE_NET_ASSERT_EQ(ComputeReplicatedPropertiesChecksum(FTestPropChecksum_Canary::StaticStruct()), ExpectedCanaryChecksum);
}

}
