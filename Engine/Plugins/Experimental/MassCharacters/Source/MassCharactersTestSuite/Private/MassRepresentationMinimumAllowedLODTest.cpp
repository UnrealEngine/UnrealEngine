// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassCharactersTestFixtures.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "Components/InstancedSkinnedMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/CriticalSection.h"
#include "MassCharacterSubsystem.h"
#include "MassRepresentationSubsystem.h"
#include "MassSkinnedMeshRepresentationTypes.h"
#include "MassVisualizationComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeLock.h"
#include "Misc/ScopedCVar.h"
#include "WorldPartition/HLOD/HLODInstancedSkinnedMeshComponent.h"
#include <atomic>

UE_DISABLE_OPTIMIZATION_SHIP

/**
 * The ISKM MinimumAllowedLOD floor UMassVisualizationComponent applies to the components it constructs, and its
 * re-application through RefreshInstancedSkinnedMeshMinimumAllowedLOD and mass.representation.ISKM.ForceMinimumAllowedLOD.
 */
namespace UE::MassCharacters::Tests::RepresentationMinimumAllowedLOD
{

const TCHAR* const ForceFloorCVarName = TEXT("mass.representation.ISKM.ForceMinimumAllowedLOD");

/** Counts the refresh summaries UMassVisualizationComponent logs while alive, and keeps the last one. */
struct FRefreshSummaryCounter : public FOutputDevice
{
	FRefreshSummaryCounter()
	{
		GLog->AddOutputDevice(this);
	}

	virtual ~FRefreshSummaryCounter() override
	{
		GLog->RemoveOutputDevice(this);
	}

	virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		if (FCString::Strstr(Message, TEXT("ISKM MinimumAllowedLOD refresh marked")) != nullptr)
		{
			FScopeLock Lock(&LastSummaryLock);
			LastSummary = Message;
			++Count;
		}
	}

	/** GLog buffers game thread lines until a flush. */
	int32 GetCount()
	{
		GLog->FlushThreadedLogs();
		return Count.load();
	}

	/** Whether the last summary reports ComponentNum changed components. */
	bool LastSummaryReports(const int32 ComponentNum)
	{
		GLog->FlushThreadedLogs();
		FScopeLock Lock(&LastSummaryLock);
		return LastSummary.Contains(FString::Printf(TEXT("marked %d component(s)"), ComponentNum));
	}

private:
	std::atomic<int32> Count = 0;
	FCriticalSection LastSummaryLock;
	FString LastSummary;
};

/**
 * Authors a MinLodModel floor on the class default of UHLODInstancedSkinnedMeshComponent for its lifetime, standing in
 * for a project subclass that authors one. Components of that class created meanwhile start from the authored values.
 */
struct FScopedAuthoredClassFloor
{
	explicit FScopedAuthoredClassFloor(const int32 AuthoredMinLodModel)
		: Defaults(*GetMutableDefault<UHLODInstancedSkinnedMeshComponent>())
		, SavedMinLodModel(Defaults.MinLodModel)
		, bSavedOverrideMinLod(Defaults.bOverrideMinLod)
	{
		Defaults.MinLodModel = AuthoredMinLodModel;
		Defaults.bOverrideMinLod = true;
	}

	~FScopedAuthoredClassFloor()
	{
		Defaults.MinLodModel = SavedMinLodModel;
		Defaults.bOverrideMinLod = bSavedOverrideMinLod;
	}

	FScopedAuthoredClassFloor(const FScopedAuthoredClassFloor&) = delete;
	FScopedAuthoredClassFloor& operator=(const FScopedAuthoredClassFloor&) = delete;

private:
	UInstancedSkinnedMeshComponent& Defaults;
	int32 SavedMinLodModel = 0;
	bool bSavedOverrideMinLod = false;
};

struct FMinimumAllowedLODTestBase : FCharacterTestBase
{
protected:
	struct FFloorState
	{
		int32 MinLodModel = 0;
		bool bOverrideMinLod = false;
	};

	/** The floor a component of ComponentClass starts with. */
	static FFloorState GetClassFloor(const TSubclassOf<UInstancedSkinnedMeshComponent> ComponentClass)
	{
		const UInstancedSkinnedMeshComponent& Defaults = *GetDefault<UInstancedSkinnedMeshComponent>(ComponentClass);
		return { Defaults.MinLodModel, static_cast<bool>(Defaults.bOverrideMinLod) };
	}

	/**
	 * Registers a one-mesh desc of a fresh mesh with DescMinimumAllowedLOD and returns the component built for it, after a
	 * frame so a deferred build has run too. Null, with a test error, when no component was built.
	 */
	UInstancedSkinnedMeshComponent* BuildComponent(const int32 DescMinimumAllowedLOD
		, const TSubclassOf<UInstancedSkinnedMeshComponent> ComponentClass = UInstancedSkinnedMeshComponent::StaticClass())
	{
		FSkinnedMeshInstanceVisualizationDesc Desc;
		FMassSkinnedMeshInstanceVisualizationMeshDesc& MeshDesc = Desc.Meshes.AddDefaulted_GetRef();
		MeshDesc.Asset = NewAutoDestroyObject<USkeletalMesh>();
		MeshDesc.MinimumAllowedLOD = DescMinimumAllowedLOD;
		MeshDesc.InstancedSkinnedMeshComponentClass = ComponentClass;

		UMassRepresentationSubsystem& RepresentationSubsystem = *CharacterSubsystem;
		const FSkinnedMeshInstanceVisualizationDescHandle Handle = RepresentationSubsystem.FindOrAddSkinnedMeshVisualizationDesc(Desc);
		UMassVisualizationComponent* const VisualizationComponent = RepresentationSubsystem.GetVisualizationComponent();
		if (!Handle.IsValid() || VisualizationComponent == nullptr)
		{
			GetTestRunner().AddError(TEXT("The desc is expected to register on a visualization component"));
			return nullptr;
		}
		VisualizationComponent->BeginVisualChanges();
		VisualizationComponent->EndVisualChanges();

		constexpr int32 MeshIndex = 0;
		FMassInstancedSkinnedMeshComponentSharedData* const SharedData = FindDescMeshSharedData(Handle, MeshIndex);
		UInstancedSkinnedMeshComponent* const Component = SharedData ? SharedData->GetMutableInstancedSkinnedMeshComponent() : nullptr;
		if (Component == nullptr)
		{
			GetTestRunner().AddError(TEXT("The desc is expected to have a component built"));
		}
		return Component;
	}

	void RefreshFloors()
	{
		UMassRepresentationSubsystem& RepresentationSubsystem = *CharacterSubsystem;
		RepresentationSubsystem.GetVisualizationComponent()->RefreshInstancedSkinnedMeshMinimumAllowedLOD();
	}

	static bool HasFloor(const UInstancedSkinnedMeshComponent& Component, const FFloorState Expected)
	{
		return Component.MinLodModel == Expected.MinLodModel && static_cast<bool>(Component.bOverrideMinLod) == Expected.bOverrideMinLod;
	}
};


struct FMinimumAllowedLODZeroFloorKeepsClassDefaultTest : FMinimumAllowedLODTestBase
{
	virtual bool InstantTest() override
	{
		constexpr int32 ZeroFloor = 0;
		constexpr int32 NegativeFloor = -1;
		const FFloorState ClassFloor = GetClassFloor(UInstancedSkinnedMeshComponent::StaticClass());
		const UInstancedSkinnedMeshComponent* const ZeroComponent = BuildComponent(ZeroFloor);
		AITEST_NOT_NULL("Setup: the zero floor desc is expected to have a component", ZeroComponent);
		AITEST_TRUE("A zero floor is expected to leave the class default in place", HasFloor(*ZeroComponent, ClassFloor));
		const UInstancedSkinnedMeshComponent* const NegativeComponent = BuildComponent(NegativeFloor);
		AITEST_NOT_NULL("Setup: the negative floor desc is expected to have a component", NegativeComponent);
		AITEST_TRUE("A negative floor is expected to leave the class default in place", HasFloor(*NegativeComponent, ClassFloor));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FMinimumAllowedLODZeroFloorKeepsClassDefaultTest
	, "System.Mass.Representation.MinimumAllowedLOD.ZeroFloorKeepsClassDefault", WorldTestFlags);


struct FMinimumAllowedLODDescFloorSetsOverrideTest : FMinimumAllowedLODTestBase
{
	virtual bool InstantTest() override
	{
		constexpr int32 DescFloor = 2;
		const FFloorState ClassFloor = GetClassFloor(UInstancedSkinnedMeshComponent::StaticClass());
		AITEST_FALSE("Setup: the engine component class is expected to author no floor", ClassFloor.bOverrideMinLod);
		const UInstancedSkinnedMeshComponent* const Component = BuildComponent(DescFloor);
		AITEST_NOT_NULL("Setup: the desc is expected to have a component", Component);
		AITEST_TRUE("A desc floor is expected to set the floor and turn the override on", HasFloor(*Component, { DescFloor, true }));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FMinimumAllowedLODDescFloorSetsOverrideTest
	, "System.Mass.Representation.MinimumAllowedLOD.DescFloorSetsOverride", WorldTestFlags);


struct FMinimumAllowedLODAuthoredClassFloorIsNeverLoweredTest : FMinimumAllowedLODTestBase
{
	virtual bool InstantTest() override
	{
		constexpr int32 AuthoredFloor = 3;
		constexpr int32 ZeroFloor = 0;
		constexpr int32 LowerFloor = 1;
		constexpr int32 HigherFloor = 5;
		const FScopedAuthoredClassFloor AuthoredClassFloor(AuthoredFloor);
		const TSubclassOf<UInstancedSkinnedMeshComponent> AuthoredClass = UHLODInstancedSkinnedMeshComponent::StaticClass();

		const UInstancedSkinnedMeshComponent* const ZeroComponent = BuildComponent(ZeroFloor, AuthoredClass);
		AITEST_NOT_NULL("Setup: the zero floor desc is expected to have a component", ZeroComponent);
		AITEST_TRUE("A zero desc floor is expected to keep the authored floor and override", HasFloor(*ZeroComponent, { AuthoredFloor, true }));

		const UInstancedSkinnedMeshComponent* const LowerComponent = BuildComponent(LowerFloor, AuthoredClass);
		AITEST_NOT_NULL("Setup: the lower floor desc is expected to have a component", LowerComponent);
		AITEST_TRUE("A desc floor below the authored one is expected to leave the authored floor", HasFloor(*LowerComponent, { AuthoredFloor, true }));

		const UInstancedSkinnedMeshComponent* const HigherComponent = BuildComponent(HigherFloor, AuthoredClass);
		AITEST_NOT_NULL("Setup: the higher floor desc is expected to have a component", HigherComponent);
		AITEST_TRUE("A desc floor above the authored one is expected to raise it", HasFloor(*HigherComponent, { HigherFloor, true }));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FMinimumAllowedLODAuthoredClassFloorIsNeverLoweredTest
	, "System.Mass.Representation.MinimumAllowedLOD.AuthoredClassFloorIsNeverLowered", WorldTestFlags);


struct FMinimumAllowedLODRefreshWithoutChangeMarksNothingTest : FMinimumAllowedLODTestBase
{
	virtual bool InstantTest() override
	{
		constexpr int32 ZeroFloor = 0;
		constexpr int32 DescFloor = 2;
		AITEST_NOT_NULL("Setup: the zero floor desc is expected to have a component", BuildComponent(ZeroFloor));
		AITEST_NOT_NULL("Setup: the raised desc is expected to have a component", BuildComponent(DescFloor));

		FRefreshSummaryCounter RefreshSummaries;
		RefreshFloors();
		AITEST_EQUAL("A refresh with every floor already applied is expected to change no component", RefreshSummaries.GetCount(), 0);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FMinimumAllowedLODRefreshWithoutChangeMarksNothingTest
	, "System.Mass.Representation.MinimumAllowedLOD.RefreshWithoutChangeMarksNothing", WorldTestFlags);


struct FMinimumAllowedLODForceFloorMarksOnlyChangedComponentsTest : FMinimumAllowedLODTestBase
{
	virtual bool InstantTest() override
	{
		constexpr int32 ZeroFloor = 0;
		constexpr int32 HighDescFloor = 3;
		constexpr int32 ForcedFloor = 2;
		constexpr int32 ExpectedOnce = 1;
		UInstancedSkinnedMeshComponent* const RaisedComponent = BuildComponent(ZeroFloor);
		UInstancedSkinnedMeshComponent* const KeptComponent = BuildComponent(HighDescFloor);
		AITEST_NOT_NULL("Setup: the zero floor desc is expected to have a component", RaisedComponent);
		AITEST_NOT_NULL("Setup: the raised desc is expected to have a component", KeptComponent);
		AITEST_TRUE("Setup: both descs are expected to have their own component", RaisedComponent != KeptComponent);

		FRefreshSummaryCounter RefreshSummaries;
		const FScopedCVar<int32> ForceFloor(ForceFloorCVarName, ForcedFloor);
		AITEST_EQUAL("Setting the cvar is expected to refresh the test world once", RefreshSummaries.GetCount(), ExpectedOnce);
		AITEST_TRUE("Only the component below the forced floor is expected to change", RefreshSummaries.LastSummaryReports(ExpectedOnce));
		AITEST_TRUE("The component below the forced floor is expected to take it", HasFloor(*RaisedComponent, { ForcedFloor, true }));
		AITEST_TRUE("The component above the forced floor is expected to keep its desc floor", HasFloor(*KeptComponent, { HighDescFloor, true }));

		RefreshFloors();
		AITEST_EQUAL("Refreshing again is expected to change no component", RefreshSummaries.GetCount(), ExpectedOnce);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FMinimumAllowedLODForceFloorMarksOnlyChangedComponentsTest
	, "System.Mass.Representation.MinimumAllowedLOD.ForceFloorMarksOnlyChangedComponents", WorldTestFlags);


struct FMinimumAllowedLODForceFloorDropRestoresAuthoredFloorTest : FMinimumAllowedLODTestBase
{
	virtual bool InstantTest() override
	{
		constexpr int32 ZeroFloor = 0;
		constexpr int32 DescFloor = 1;
		constexpr int32 AuthoredFloor = 3;
		constexpr int32 ForcedFloor = 4;
		const FScopedAuthoredClassFloor AuthoredClassFloor(AuthoredFloor);
		const TSubclassOf<UInstancedSkinnedMeshComponent> AuthoredClass = UHLODInstancedSkinnedMeshComponent::StaticClass();
		const FFloorState EngineClassFloor = GetClassFloor(UInstancedSkinnedMeshComponent::StaticClass());

		UInstancedSkinnedMeshComponent* const ZeroComponent = BuildComponent(ZeroFloor);
		UInstancedSkinnedMeshComponent* const DescFloorComponent = BuildComponent(DescFloor);
		UInstancedSkinnedMeshComponent* const AuthoredComponent = BuildComponent(ZeroFloor, AuthoredClass);
		AITEST_NOT_NULL("Setup: the zero floor desc is expected to have a component", ZeroComponent);
		AITEST_NOT_NULL("Setup: the desc floor desc is expected to have a component", DescFloorComponent);
		AITEST_NOT_NULL("Setup: the authored class desc is expected to have a component", AuthoredComponent);

		{
			const FScopedCVar<int32> ForceFloor(ForceFloorCVarName, ForcedFloor);
			AITEST_TRUE("The zero floor component is expected to take the forced floor", HasFloor(*ZeroComponent, { ForcedFloor, true }));
			AITEST_TRUE("The desc floor component is expected to take the forced floor", HasFloor(*DescFloorComponent, { ForcedFloor, true }));
			AITEST_TRUE("The authored floor component is expected to take the forced floor", HasFloor(*AuthoredComponent, { ForcedFloor, true }));
		}

		AITEST_TRUE("Dropping the cvar is expected to return the zero floor component to the class default"
			, HasFloor(*ZeroComponent, EngineClassFloor));
		AITEST_TRUE("Dropping the cvar is expected to return the desc floor component to its desc floor"
			, HasFloor(*DescFloorComponent, { DescFloor, true }));
		AITEST_TRUE("Dropping the cvar is expected to return the authored floor component to its authored floor"
			, HasFloor(*AuthoredComponent, { AuthoredFloor, true }));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FMinimumAllowedLODForceFloorDropRestoresAuthoredFloorTest
	, "System.Mass.Representation.MinimumAllowedLOD.ForceFloorDropRestoresAuthoredFloor", WorldTestFlags);


struct FMinimumAllowedLODForceFloorAtZeroIsOffTest : FMinimumAllowedLODTestBase
{
	virtual bool InstantTest() override
	{
		constexpr int32 ZeroFloor = 0;
		constexpr int32 DescFloor = 2;
		const FFloorState ClassFloor = GetClassFloor(UInstancedSkinnedMeshComponent::StaticClass());
		const UInstancedSkinnedMeshComponent* const ZeroComponent = BuildComponent(ZeroFloor);
		const UInstancedSkinnedMeshComponent* const DescFloorComponent = BuildComponent(DescFloor);
		AITEST_NOT_NULL("Setup: the zero floor desc is expected to have a component", ZeroComponent);
		AITEST_NOT_NULL("Setup: the desc floor desc is expected to have a component", DescFloorComponent);

		FRefreshSummaryCounter RefreshSummaries;
		const FScopedCVar<int32> ForceFloor(ForceFloorCVarName, ZeroFloor);
		AITEST_EQUAL("A forced floor of 0 is expected to change no component", RefreshSummaries.GetCount(), 0);
		AITEST_TRUE("The zero floor component is expected to keep the class default", HasFloor(*ZeroComponent, ClassFloor));
		AITEST_TRUE("The desc floor component is expected to keep its desc floor", HasFloor(*DescFloorComponent, { DescFloor, true }));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FMinimumAllowedLODForceFloorAtZeroIsOffTest
	, "System.Mass.Representation.MinimumAllowedLOD.ForceFloorAtZeroIsOff", WorldTestFlags);

} // namespace UE::MassCharacters::Tests::RepresentationMinimumAllowedLOD

UE_ENABLE_OPTIMIZATION_SHIP

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
