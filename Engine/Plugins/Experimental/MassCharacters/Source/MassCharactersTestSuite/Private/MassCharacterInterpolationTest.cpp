// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassCharactersTestFixtures.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Animation/MassCharacterFacingSinkProcessor.h"
#include "Animation/MassCharacterLocomotionFragments.h"
#include "Animation/MassCharacterLocomotionSelection.h"
#include "Example/MassSimpleMovementTrait.h"
#include "MassCharacterFragments.h"
#include "MassCharacterProcessors.h"
#include "MassCharacterTraits.h"
#include "MassCommonFragments.h"
#include "MassEntityConfigAsset.h"
#include "MassEntityTemplate.h"
#include "MassMovementFragments.h"
#include "MassNetFragmentSerializer.h"
#include "MassNetProfile.h"
#include "MassNetProfileBuilder.h"
#include "MassNetworkFragments.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::MassCharacters::Tests::Interpolation
{

constexpr float LocationTolerance = 0.01f;
constexpr float RotationTolerance = 1.e-4f;

struct FInterpolationTestBase : FCharacterTestBase
{
protected:
	/** The template of an entity config with a transform-supplying trait and InterpolationTraitClass. */
	const FMassEntityTemplate& BuildTemplate(TSubclassOf<UMassEntityTraitBase> InterpolationTraitClass)
	{
		UMassEntityConfigAsset* const ConfigAsset = NewAutoDestroyObject<UMassEntityConfigAsset>();
		ConfigAsset->AddTrait(UMassSimpleMovementTrait::StaticClass());
		ConfigAsset->AddTrait(InterpolationTraitClass);
		return ConfigAsset->GetOrCreateEntityTemplate(*World);
	}

	/** An entity built from the smooth interpolation trait's template, plus the net ID the processor requires and ExtraTypes. */
	FMassEntityHandle CreateSmoothInterpolationCharacter(TConstArrayView<const UScriptStruct*> ExtraTypes = {})
	{
		const FMassEntityTemplate& Template = BuildTemplate(UMassCharacterInterpolationTrait::StaticClass());
		TArray<const UScriptStruct*> Types;
		Template.GetCompositionDescriptor().GetElementsBitSet().GetFragmentsAndTags().ExportTypes(Types);
		Types.AddUnique(FMassNetworkIDFragment::StaticStruct());
		for (const UScriptStruct* const ExtraType : ExtraTypes)
		{
			Types.AddUnique(ExtraType);
		}
		return CreateEntity(Types, {}, Template.GetSharedFragmentValues());
	}

	/** Lists the fragments of the template InterpolationTraitClass builds, with their sizes, in the test log. */
	void LogTemplateFragments(const TCHAR* Label, TSubclassOf<UMassEntityTraitBase> InterpolationTraitClass)
	{
		TArray<const UScriptStruct*> ElementTypes;
		BuildTemplate(InterpolationTraitClass).GetCompositionDescriptor().GetElementsBitSet().GetFragmentsAndTags().ExportTypes(ElementTypes);
		TArray<const UScriptStruct*> FragmentTypes = ElementTypes.FilterByPredicate([](const UScriptStruct* ElementType)
		{
			return ElementType->IsChildOf(FMassFragment::StaticStruct());
		});
		int32 TotalBytes = 0;
		for (const UScriptStruct* const FragmentType : FragmentTypes)
		{
			AITEST_INFO(FString::Printf(TEXT("%s fragment %s: %d bytes"), Label, *FragmentType->GetName(), FragmentType->GetStructureSize()));
			TotalBytes += FragmentType->GetStructureSize();
		}
		AITEST_INFO(FString::Printf(TEXT("%s total: %d fragments, %d bytes"), Label, FragmentTypes.Num(), TotalBytes));
	}

	template <typename TFragment>
	bool TemplateHasFragment(TSubclassOf<UMassEntityTraitBase> InterpolationTraitClass)
	{
		return BuildTemplate(InterpolationTraitClass).GetCompositionDescriptor().GetElementsBitSet().template Contains<TFragment>();
	}
};

struct FInterpolationSmoothPathSnapsThenChasesTest : FInterpolationTestBase
{
	virtual bool InstantTest() override
	{
		const FMassEntityHandle Entity = CreateSmoothInterpolationCharacter();
		FMassCharacterReplicatedTransformFragment* const Replicated = GetFragment<FMassCharacterReplicatedTransformFragment>(Entity);
		AITEST_NOT_NULL("Setup: the character is expected to have a replicated transform", Replicated);
		const FVector ReplicatedLocation(100.0, 0.0, 0.0);
		const float ReplicatedYaw = 90.f;
		Replicated->ReplicatedLocation = ReplicatedLocation;
		Replicated->ReplicatedYaw = ReplicatedYaw;
		const FQuat ReplicatedRotation = FQuat::MakeFromEuler(FVector(0.0, 0.0, ReplicatedYaw));

		const float DeltaSeconds = 0.1f;
		AITEST_TRUE("The processor is expected to run", RunProcessor<UMassCharacterSmoothReplicationTransformProcessor>(DeltaSeconds));
		const FTransform SnappedTransform = GetFragment<FTransformFragment>(Entity)->GetTransform();
		AITEST_TRUE("The first run is expected to snap to the replicated location", SnappedTransform.GetLocation().Equals(ReplicatedLocation, LocationTolerance));
		AITEST_TRUE("The first run is expected to snap to the replicated yaw", SnappedTransform.GetRotation().Equals(ReplicatedRotation, RotationTolerance));

		// Trait defaults: lerp speed 6, chase multiplier 1.1. The chase target starts at the origin and moves at 100 cm/s,
		// so the transform closes on it at 110 cm/s for 0.1 s.
		GetFragment<FMassVelocityFragment>(Entity)->Value = FVector(100.0, 0.0, 0.0);
		AITEST_TRUE("The processor is expected to run", RunProcessor<UMassCharacterSmoothReplicationTransformProcessor>(DeltaSeconds));
		const FTransform ChasedTransform = GetFragment<FTransformFragment>(Entity)->GetTransform();
		const FVector ExpectedChasedLocation(89.0, 0.0, 0.0);
		AITEST_TRUE(*FString::Printf(TEXT("The second run is expected to chase to %s (got %s)"), *ExpectedChasedLocation.ToString(),
			*ChasedTransform.GetLocation().ToString()), ChasedTransform.GetLocation().Equals(ExpectedChasedLocation, LocationTolerance));
		AITEST_TRUE("The second run is expected to keep the replicated yaw", ChasedTransform.GetRotation().Equals(ReplicatedRotation, RotationTolerance));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FInterpolationSmoothPathSnapsThenChasesTest,
	"System.Mass.Characters.Interpolation.SmoothPathSnapsThenChases", WorldTestFlags);

struct FInterpolationFacingSinkUsesSmoothRotationTest : FInterpolationTestBase
{
	virtual bool InstantTest() override
	{
		const UScriptStruct* const ExtraTypes[] = { FMassCharacterFacingFragment::StaticStruct() };
		const FMassEntityHandle Entity = CreateSmoothInterpolationCharacter(ExtraTypes);
		FMassCharacterReplicatedTransformFragment* const Replicated = GetFragment<FMassCharacterReplicatedTransformFragment>(Entity);
		AITEST_NOT_NULL("Setup: the character is expected to have a replicated transform", Replicated);
		Replicated->ReplicatedLocation = FVector(100.0, 0.0, 0.0);
		Replicated->ReplicatedYaw = 90.f;
		const FQuat InterpolatedRotation = FQuat::MakeFromEuler(FVector(0.0, 0.0, 90.0));
		AITEST_TRUE("The smooth processor is expected to run", RunProcessor<UMassCharacterSmoothReplicationTransformProcessor>());

		// The sink starts from the interpolation state, so a rotation left in the transform must not leak through.
		GetFragment<FTransformFragment>(Entity)->GetMutableTransform().SetRotation(FQuat::Identity);
		AITEST_TRUE("The facing sink is expected to run", RunProcessor<UMassCharacterFacingSinkProcessor>());
		AITEST_TRUE("Without a facing angle, the rotation is expected to be the interpolated one"
			, GetFragment<FTransformFragment>(Entity)->GetTransform().GetRotation().Equals(InterpolatedRotation, RotationTolerance));

		const float FacingAngle = 30.f;
		GetFragment<FMassCharacterFacingFragment>(Entity)->FacingAngle = FacingAngle;
		AITEST_TRUE("The facing sink is expected to run", RunProcessor<UMassCharacterFacingSinkProcessor>());
		const FQuat ExpectedRotation = InterpolatedRotation * UE::MassCharacters::Locomotion::MakeFacingRotation(FacingAngle);
		AITEST_TRUE("The facing angle is expected to apply on top of the interpolated rotation"
			, GetFragment<FTransformFragment>(Entity)->GetTransform().GetRotation().Equals(ExpectedRotation, RotationTolerance));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FInterpolationFacingSinkUsesSmoothRotationTest,
	"System.Mass.Characters.Interpolation.FacingSinkUsesSmoothRotation", WorldTestFlags);

struct FInterpolationFacingSinkBeforeFirstRunTest : FInterpolationTestBase
{
	virtual bool InstantTest() override
	{
		const UScriptStruct* const ExtraTypes[] = { FMassCharacterFacingFragment::StaticStruct() };
		const FMassEntityHandle Entity = CreateSmoothInterpolationCharacter(ExtraTypes);
		GetFragment<FTransformFragment>(Entity)->GetMutableTransform().SetRotation(FQuat::MakeFromEuler(FVector(0.0, 0.0, 45.0)));
		AITEST_TRUE("The facing sink is expected to run", RunProcessor<UMassCharacterFacingSinkProcessor>());
		AITEST_TRUE("Before interpolation has run, the sink is expected to write the identity rotation"
			, GetFragment<FTransformFragment>(Entity)->GetTransform().GetRotation().Equals(FQuat::Identity, RotationTolerance));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FInterpolationFacingSinkBeforeFirstRunTest,
	"System.Mass.Characters.Interpolation.FacingSinkBeforeFirstRun", WorldTestFlags);

struct FInterpolationTemplateCompositionOnClientTest : FInterpolationTestBase
{
	virtual bool InstantTest() override
	{
		LogTemplateFragments(TEXT("Client smooth"), UMassCharacterInterpolationTrait::StaticClass());
		LogTemplateFragments(TEXT("Client buffered"), UMassCharacterBufferedInterpTrait::StaticClass());
		AITEST_TRUE("The smooth template is expected to carry the replicated transform"
			, TemplateHasFragment<FMassCharacterReplicatedTransformFragment>(UMassCharacterInterpolationTrait::StaticClass()));
		AITEST_TRUE("The buffered template is expected to carry the replicated transform"
			, TemplateHasFragment<FMassCharacterReplicatedTransformFragment>(UMassCharacterBufferedInterpTrait::StaticClass()));
		AITEST_TRUE("The buffered template is expected to carry the buffered interpolation state"
			, TemplateHasFragment<FMassCharacterBufferedInterpTransformFragment>(UMassCharacterBufferedInterpTrait::StaticClass()));
		AITEST_TRUE("The smooth template is expected to carry the smooth interpolation state"
			, TemplateHasFragment<FMassCharacterSmoothInterpTransformFragment>(UMassCharacterInterpolationTrait::StaticClass()));
		AITEST_FALSE("The buffered template is expected to leave out the smooth interpolation state"
			, TemplateHasFragment<FMassCharacterSmoothInterpTransformFragment>(UMassCharacterBufferedInterpTrait::StaticClass()));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FInterpolationTemplateCompositionOnClientTest,
	"System.Mass.Characters.Interpolation.TemplateCompositionOnClient", WorldTestFlags);

struct FInterpolationTemplateCompositionOnServerTest : FInterpolationTestBase
{
	FInterpolationTemplateCompositionOnServerTest()
	{
		WorldNetMode = NM_DedicatedServer;
	}

	virtual bool InstantTest() override
	{
		LogTemplateFragments(TEXT("Server smooth"), UMassCharacterInterpolationTrait::StaticClass());
		LogTemplateFragments(TEXT("Server buffered"), UMassCharacterBufferedInterpTrait::StaticClass());
		AITEST_TRUE("The smooth template is expected to carry the replicated transform"
			, TemplateHasFragment<FMassCharacterReplicatedTransformFragment>(UMassCharacterInterpolationTrait::StaticClass()));
		AITEST_TRUE("The buffered template is expected to carry the replicated transform"
			, TemplateHasFragment<FMassCharacterReplicatedTransformFragment>(UMassCharacterBufferedInterpTrait::StaticClass()));
		AITEST_FALSE("The smooth template is expected to leave out the smooth interpolation state, which only clients use"
			, TemplateHasFragment<FMassCharacterSmoothInterpTransformFragment>(UMassCharacterInterpolationTrait::StaticClass()));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FInterpolationTemplateCompositionOnServerTest,
	"System.Mass.Characters.Interpolation.TemplateCompositionOnServer", WorldTestFlags);

struct FInterpolationReplicatedTransformWireProfileTest : FAITestBase
{
	virtual bool InstantTest() override
	{
		const UScriptStruct& FragmentType = *FMassCharacterReplicatedTransformFragment::StaticStruct();
		const FMassNetResolvedExclusions NoExclusions;
		const FMassNetFragmentFieldDesc FieldDesc = FMassNetProfileBuilder::ScanFragment(FragmentType, NoExclusions, EMassNetScanLogging::Silent);
		AITEST_NOT_NULL("The replicated transform is expected to use its custom serializer", FieldDesc.Serializer);
		AITEST_TRUE("The custom serializer is expected to own the whole payload", FieldDesc.Properties.IsEmpty());
		AITEST_INFO(FString::Printf(TEXT("FMassCharacterReplicatedTransformFragment: %d bytes in memory, %u byte slot, serializer %s, SchemaId 0x%08X"),
			FragmentType.GetStructureSize(), FieldDesc.TotalFieldSize, *FieldDesc.Serializer->GetVersionTag().ToString(),
			FMassNetProfileBuilder::ComputeSchemaId({ FieldDesc })));

		const FMassNetFragmentFieldDesc SmoothFieldDesc = FMassNetProfileBuilder::ScanFragment(*FMassCharacterSmoothInterpTransformFragment::StaticStruct(),
			NoExclusions, EMassNetScanLogging::Silent);
		AITEST_FALSE("The smooth interpolation state is expected to stay off the wire", SmoothFieldDesc.HasPayload());
		AITEST_INFO(FString::Printf(TEXT("FMassCharacterSmoothInterpTransformFragment: %d bytes in memory"),
			FMassCharacterSmoothInterpTransformFragment::StaticStruct()->GetStructureSize()));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FInterpolationReplicatedTransformWireProfileTest, "System.Mass.Characters.Interpolation.ReplicatedTransformWireProfile");

} // namespace UE::MassCharacters::Tests::Interpolation

UE_ENABLE_OPTIMIZATION_SHIP

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
