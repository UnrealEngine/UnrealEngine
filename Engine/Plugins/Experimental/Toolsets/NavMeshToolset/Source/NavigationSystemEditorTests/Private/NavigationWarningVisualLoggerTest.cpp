// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EngineDefines.h"
#include "Misc/AutomationTest.h"
#include "VisualLogger/VisualLoggerDefines.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR && WITH_RECAST && ENABLE_VISUAL_LOG && UE_DEBUG_RECORDING_USING_VLOG && !UE_BUILD_SHIPPING

#include "AI/Navigation/NavigationElement.h"
#include "AI/NavigationSystemBase.h"
#include "ActorFactories/ActorFactory.h"
#include "Builders/CubeBuilder.h"
#include "Components/BoxComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopeExit.h"
#include "NavMesh/NavigationBakingVolume.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavMesh/RecastNavMeshGenerator.h"
#include "Engine/CollisionProfile.h"
#include "NavigationDirtyAreasController.h"
#include "NavigationEditorTestEnvironment.h"
#include "NavigationOctree.h"
#include "NavigationScriptingTestUtils.h"
#include "NavigationSystem.h"
#include "VisualLogger/VisualLogger.h"

using UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment;

namespace UE::Navigation::NavigationWarningVisualLoggerTests
{

// Counts the log lines on Owner's row that carry Category, Verbosity and Text.
class FWarningLineDevice : public FVisualLogDevice
{
public:
	FWarningLineDevice(const UObject* InOwner, const FName InCategory, const ELogVerbosity::Type InVerbosity, const TCHAR* InText)
		: Owner(InOwner)
		, Category(InCategory)
		, Verbosity(InVerbosity)
		, Text(InText)
	{
	}

	virtual void Serialize(const UObject* LogOwner, const FName& OwnerName, const FName& OwnerDisplayName, const FName& OwnerClassName
		, const FVisualLogEntry& LogEntry) override
	{
		if (LogOwner != Owner)
		{
			return;
		}
		for (const FVisualLogLine& LogLine : LogEntry.LogLines)
		{
			NumMatches += (LogLine.Category == Category && LogLine.Verbosity == Verbosity && LogLine.Line.Contains(Text)) ? 1 : 0;
		}
	}

	const UObject* Owner = nullptr;
	FName Category;
	ELogVerbosity::Type Verbosity = ELogVerbosity::NoLogging;
	FString Text;
	int32 NumMatches = 0;
};

// Visual Logger recording with AI logging on, block-all and the verbosity filter off and Category recorded with labels, and Devices registered;
// restores those flags, the recording and Category's filter state. A filter state that did not exist before stays registered, with
// recording verbosity All. The class and object allow lists are left as they are.
class FScopedWarningRecording
{
public:
	AUTORTFM_DISABLE FScopedWarningRecording(const FName InCategory, const TConstArrayView<FVisualLogDevice*> InDevices)
		: Category(InCategory)
		, Devices(InDevices)
	{
		FVisualLogger& Logger = FVisualLogger::Get();
		bWasRecording = FVisualLogger::IsRecording();
		bWasLoggingDisabled = GEngine->bDisableAILogging;
		bWasBlockingAllCategories = Logger.IsBlockedForAllCategories();
		bWasUsingVerbosityFilter = FVisualLogger::IsUsingVerbosityFilterWhenRecording();
		bHadCategoryState = FVisualLogger::ReadCategoryFilterPackedState(Category, SavedCategoryState);

		GEngine->bDisableAILogging = false;
		Logger.BlockAllCategories(false);
		FVisualLogger::SetUseVerbosityFilterWhenRecordingState(false);
		FVisualLogger::SetCategoryShouldRecord(Category, true);
		FVisualLogger::SetCategoryRecordLabel(Category, true);
		// SetIsRecording ends a file recording whatever the new value
		if (!bWasRecording)
		{
			Logger.SetIsRecording(true);
		}
		for (FVisualLogDevice* Device : Devices)
		{
			Logger.AddDevice(Device);
		}
	}

	AUTORTFM_DISABLE ~FScopedWarningRecording()
	{
		FVisualLogger& Logger = FVisualLogger::Get();
		Logger.Flush();
		for (FVisualLogDevice* Device : Devices)
		{
			Logger.RemoveDevice(Device);
		}
		if (FVisualLogger::IsRecording() != bWasRecording)
		{
			Logger.SetIsRecording(bWasRecording);
		}
		GEngine->bDisableAILogging = bWasLoggingDisabled;
		Logger.BlockAllCategories(bWasBlockingAllCategories);
		FVisualLogger::SetUseVerbosityFilterWhenRecordingState(bWasUsingVerbosityFilter);
		if (bHadCategoryState)
		{
			FVisualLogger::ApplyFilterToCategory(Category, SavedCategoryState, static_cast<uint16>(UE::VisualLogger::EFilterField::All));
		}
	}

	FScopedWarningRecording(const FScopedWarningRecording&) = delete;
	FScopedWarningRecording& operator=(const FScopedWarningRecording&) = delete;

private:
	FName Category;
	TArray<FVisualLogDevice*, TInlineAllocator<2>> Devices;
	uint32 SavedCategoryState = 0;
	bool bWasRecording = false;
	bool bWasLoggingDisabled = false;
	bool bWasBlockingAllCategories = false;
	bool bWasUsingVerbosityFilter = false;
	bool bHadCategoryState = false;
};

// AddExpectedMessagePlain reads 0 occurrences as one or more.
constexpr int32 OneOrMoreOccurrences = 0;

// Sets a reflected property of Object from its text form: a raw import, without the edit-change notifications the details panel sends.
bool SetPropertyFromText(FAutomationTestBase& Test, UObject& Object, const TCHAR* PropertyName, const TCHAR* Value)
{
	const FProperty* Property = Object.GetClass()->FindPropertyByName(PropertyName);
	return Test.TestNotNull(*FString::Printf(TEXT("%s is a reflected property"), PropertyName), Property)
		&& Test.TestNotNull(*FString::Printf(TEXT("%s takes %s"), PropertyName, Value)
			, Property->ImportText_InContainer(Value, &Object, &Object, PPF_None));
}

// Never instantiated: names the navigation system's protected dirty-area controller, which only reports oversized areas in game mode.
struct UNavigationSystemDirtyAreasAccess : public UNavigationSystemV1
{
	static FNavigationDirtyAreasController UNavigationSystemV1::* Member()
	{
		return &UNavigationSystemDirtyAreasAccess::DefaultDirtyAreasController;
	}
};

} // namespace UE::Navigation::NavigationWarningVisualLoggerTests

using UE::Navigation::NavigationWarningVisualLoggerTests::UNavigationSystemDirtyAreasAccess;
using UE::Navigation::NavigationWarningVisualLoggerTests::FScopedWarningRecording;
using UE::Navigation::NavigationWarningVisualLoggerTests::FWarningLineDevice;
using UE::Navigation::NavigationWarningVisualLoggerTests::OneOrMoreOccurrences;
using UE::Navigation::NavigationWarningVisualLoggerTests::SetPropertyFromText;

//----------------------------------------------------------------------//
// Tile limit reached while adding generated tiles
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationWarningVisualLogger_TileLimit,
	"System.Navigation.Scripting.Diagnostics.TileLimitIsVisualLogged",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationWarningVisualLogger_TileLimit::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	ARecastNavMesh* const NavMesh = Environment.NavMesh;

	// the floor spans several tiles, so a pool of one tile cannot hold them
	if (!SetPropertyFromText(*this, *NavMesh, TEXT("bFixedTilePoolSize"), TEXT("True"))
		|| !SetPropertyFromText(*this, *NavMesh, TEXT("TilePoolSize"), TEXT("1")))
	{
		return false;
	}

	const TCHAR* const Text = TEXT("tile limit reached");
	AddExpectedMessagePlain(Text, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, OneOrMoreOccurrences);
	// the generator recreated for the smaller pool computes tile bits that differ from the saved navmesh's
	const TCHAR* const RecreateText = TEXT("Recreating dtNavMesh instance");
	AddExpectedMessagePlain(RecreateText, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, OneOrMoreOccurrences);
	FWarningLineDevice Device(NavMesh, LogNavigation.GetCategoryName(), ELogVerbosity::Warning, Text);
	FWarningLineDevice RecreateDevice(NavMesh, LogNavigation.GetCategoryName(), ELogVerbosity::Warning, RecreateText);
	{
		const FScopedWarningRecording Recording(LogNavigation.GetCategoryName(), { &Device, &RecreateDevice });
		Environment.NavSys->Build();
	}
	TestTrue(TEXT("The tile limit warning is on the navmesh's Visual Logger row"), Device.NumMatches > 0);
	TestTrue(TEXT("The recreated navmesh warning is on the navmesh's Visual Logger row"), RecreateDevice.NumMatches > 0);

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// Jump-down links without area classes
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationWarningVisualLogger_JumpDownLinks,
	"System.Navigation.Scripting.Diagnostics.JumpDownLinksWithoutAreaAreVisualLogged",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationWarningVisualLogger_JumpDownLinks::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	ARecastNavMesh* const NavMesh = Environment.NavMesh;

	if (!SetPropertyFromText(*this, *NavMesh, TEXT("bGenerateNavLinks"), TEXT("True"))
		|| !SetPropertyFromText(*this, *NavMesh, TEXT("NavLinkJumpConfigs"), TEXT("((DownDirectionAreaClass=None,UpDirectionAreaClass=None))")))
	{
		return false;
	}
	const TCHAR* const Text = TEXT("no area class has been defined for the jump down links");
	AddExpectedMessagePlain(Text, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, OneOrMoreOccurrences);
	// with link generation on, the generator compares the link border to a tile size it has not set yet
	AddExpectedMessagePlain(TEXT("BorderForLinks"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, OneOrMoreOccurrences);
	FWarningLineDevice Device(NavMesh, LogNavigation.GetCategoryName(), ELogVerbosity::Warning, Text);
	{
		const FScopedWarningRecording Recording(LogNavigation.GetCategoryName(), { &Device });
		// a new generator resolves the link areas in its Init
		NavMesh->ConditionalConstructGenerator();
	}
	TestTrue(TEXT("The disabled jump-down links warning is on the navmesh's Visual Logger row"), Device.NumMatches > 0);

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// Mis-scaled baking volume ignored
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationWarningVisualLogger_BakingVolume,
	"System.Navigation.Scripting.Diagnostics.IgnoredBakingVolumeIsVisualLogged",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationWarningVisualLogger_BakingVolume::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	ARecastNavMesh* const NavMesh = Environment.NavMesh;
	FRecastNavMeshGenerator* const Generator = static_cast<FRecastNavMeshGenerator*>(NavMesh->GetGenerator());
	if (!TestNotNull(TEXT("The navmesh has a generator"), Generator))
	{
		return false;
	}

	// 200 x 200 tiles, past the 128 x 128 a baking volume may cover
	constexpr float BrushTilesPerSide = 200.f;
	const float BrushSize = BrushTilesPerSide * static_cast<float>(Generator->GetConfig().GetTileSizeUU());
	UCubeBuilder* const CubeBuilder = NewObject<UCubeBuilder>();
	CubeBuilder->X = BrushSize;
	CubeBuilder->Y = BrushSize;
	CubeBuilder->Z = 400.f;
	ANavigationBakingVolume* const BakingVolume = Environment.World->SpawnActor<ANavigationBakingVolume>();
	if (!TestNotNull(TEXT("Baking volume spawned"), BakingVolume))
	{
		return false;
	}
	UActorFactory::CreateBrushForVolumeActor(BakingVolume, CubeBuilder);

	// the override is protected on ARecastNavMesh
	ANavigationData* const NavData = NavMesh;
	ON_SCOPE_EXIT
	{
		NavData->RestrictBuildingToActiveTiles(false);
	};

	const TCHAR* const Text = TEXT("ignoring baking volume");
	AddExpectedMessagePlain(Text, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, OneOrMoreOccurrences);
	FWarningLineDevice Device(NavMesh, LogNavigation.GetCategoryName(), ELogVerbosity::Warning, Text);
	{
		const FScopedWarningRecording Recording(LogNavigation.GetCategoryName(), { &Device });
		// baking volumes are only read while building is restricted to active tiles, and turning the restriction on reads them
		NavData->RestrictBuildingToActiveTiles(true);
	}
	TestTrue(TEXT("The ignored baking volume warning is on the navmesh's Visual Logger row"), Device.NumMatches > 0);
	TestFalse(TEXT("The ignored volume opens no tile"), Generator->HasBakingVolumeTiles());

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// Oversized dirty area
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationWarningVisualLogger_OversizedDirtyArea,
	"System.Navigation.Scripting.Diagnostics.OversizedDirtyAreaIsVisualLogged",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationWarningVisualLogger_OversizedDirtyArea::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	UNavigationSystemV1* const NavSys = Environment.NavSys;

	AActor* const SourceActor = Environment.World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("Source actor spawned"), SourceActor))
	{
		return false;
	}
	UBoxComponent* const SourceBox = NewObject<UBoxComponent>(SourceActor, TEXT("OversizedSource"));
	SourceActor->SetRootComponent(SourceBox);
	SourceBox->RegisterComponent();

	FNavigationDirtyAreasController& Controller = NavSys->*UNavigationSystemDirtyAreasAccess::Member();
	constexpr float WarningSizeThreshold = 100.f;
	Controller.SetDirtyAreaWarningSizeThreshold(WarningSizeThreshold);
	Controller.SetCanReportOversizedDirtyArea(true);
	ON_SCOPE_EXIT
	{
		// an editor-mode navigation system does not report oversized areas
		Controller.SetCanReportOversizedDirtyArea(false);
		Controller.SetDirtyAreaWarningSizeThreshold(NavSys->GetDirtyAreaWarningSizeThreshold());
	};

	const TCHAR* const Text = TEXT("Adding an oversized dirty area");
	AddExpectedMessagePlain(Text, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, OneOrMoreOccurrences);
	// the warning goes to the row of the source element's outer, where its Visual Logger box is drawn
	FWarningLineDevice Device(SourceActor, LogNavigationDirtyArea.GetCategoryName(), ELogVerbosity::Warning, Text);
	{
		const FScopedWarningRecording Recording(LogNavigationDirtyArea.GetCategoryName(), { &Device });
		const TSharedRef<const FNavigationElement> Element = MakeShared<const FNavigationElement>(static_cast<const UObject&>(*SourceBox));
		const FBox OversizedArea(FVector(-1000.), FVector(1000.));
		NavSys->AddDirtyArea(OversizedArea, ENavigationDirtyFlag::All
			, [Element]() -> const TSharedPtr<const FNavigationElement> { return Element; }, TEXT("OversizedDirtyAreaTest"));
	}
	TestTrue(TEXT("The oversized dirty area warning is on the source actor's Visual Logger row"), Device.NumMatches > 0);

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// Navmesh bounds too large for the tile number limit
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationWarningVisualLogger_BoundsTooLarge,
	"System.Navigation.Scripting.Diagnostics.BoundsTooLargeIsVisualLogged",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationWarningVisualLogger_BoundsTooLarge::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	ARecastNavMesh* const NavMesh = Environment.NavMesh;

	// the floor spans several tiles, more than a limit of one allows
	if (!SetPropertyFromText(*this, *NavMesh, TEXT("TileNumberHardLimit"), TEXT("1")))
	{
		return false;
	}

	const TCHAR* const Text = TEXT("Navmesh bounds are too large!");
	AddExpectedErrorPlain(Text, EAutomationExpectedErrorFlags::Contains, OneOrMoreOccurrences);
	// the limited tile count gives tile bits that differ from the saved navmesh's
	AddExpectedMessagePlain(TEXT("Recreating dtNavMesh instance"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains
		, OneOrMoreOccurrences);
	FWarningLineDevice Device(NavMesh, LogNavigation.GetCategoryName(), ELogVerbosity::Error, Text);
	{
		const FScopedWarningRecording Recording(LogNavigation.GetCategoryName(), { &Device });
		// a new generator sizes the navmesh in its Init
		NavMesh->ConditionalConstructGenerator();
	}
	TestTrue(TEXT("The bounds too large error is on the navmesh's Visual Logger row"), Device.NumMatches > 0);

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// Slow instant modifier gathering
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationWarningVisualLogger_SlowModifierGathering,
	"System.Navigation.Scripting.Diagnostics.SlowModifierGatheringIsVisualLogged",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationWarningVisualLogger_SlowModifierGathering::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	UNavigationSystemV1* const NavSys = Environment.NavSys;
	FNavigationOctree* const NavOctree = NavSys->GetMutableNavOctree();
	const FFloatProperty* const LimitProperty = CastField<FFloatProperty>(
		UNavigationSystemV1::StaticClass()->FindPropertyByName(TEXT("GatheringNavModifiersWarningLimitTime")));
	const FProperty* const ModeProperty = UNavigationSystemV1::StaticClass()->FindPropertyByName(TEXT("DataGatheringMode"));
	if (!TestNotNull(TEXT("The navigation system has an octree"), NavOctree)
		|| !TestNotNull(TEXT("GatheringNavModifiersWarningLimitTime is a reflected float"), LimitProperty)
		|| !TestNotNull(TEXT("DataGatheringMode is a reflected property"), ModeProperty))
	{
		return false;
	}

	// the warning fires only for instant gathering, which a project may have turned off
	ENavDataGatheringModeConfig SavedMode = ENavDataGatheringModeConfig::Instant;
	ModeProperty->CopyCompleteValue(&SavedMode, ModeProperty->ContainerPtrToValuePtr<void>(NavSys));
	NavSys->SetGeometryGatheringMode(ENavDataGatheringModeConfig::Instant);
	// a limit of zero warns on any gathering the clock measures as taking time; FPlatformTime::Seconds resolves far below a gathering call
	NavOctree->SetGatheringNavModifiersTimeLimitWarning(0.f);
	ON_SCOPE_EXIT
	{
		NavOctree->SetGatheringNavModifiersTimeLimitWarning(LimitProperty->GetPropertyValue_InContainer(NavSys));
		NavSys->SetGeometryGatheringMode(SavedMode);
	};

	AActor* const SourceActor = Environment.World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("Source actor spawned"), SourceActor))
	{
		return false;
	}
	UBoxComponent* const SourceBox = NewObject<UBoxComponent>(SourceActor, TEXT("GatheredSource"));
	SourceBox->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
	SourceActor->SetRootComponent(SourceBox);
	if (!TestFalse(TEXT("The source is gathered instantly")
		, NavOctree->IsLazyGathering(FNavigationElement(static_cast<const UObject&>(*SourceBox)))))
	{
		return false;
	}

	const TCHAR* const Text = TEXT("for gathering navigation data on a navigation element exceeded the time limit");
	AddExpectedMessagePlain(Text, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, OneOrMoreOccurrences);
	FWarningLineDevice Device(SourceBox, LogNavigation.GetCategoryName(), ELogVerbosity::Warning, Text);
	{
		const FScopedWarningRecording Recording(LogNavigation.GetCategoryName(), { &Device });
		SourceBox->RegisterComponent();
		// registration reaches the octree on the navigation system's tick
		GFrameCounter++;
		NavSys->Tick(UE::Navigation::ScriptingTestUtils::TickDeltaSeconds);
	}
	TestTrue(TEXT("The slow gathering warning is on the gathered component's Visual Logger row"), Device.NumMatches > 0);

	return !HasAnyErrors();
}

#endif // WITH_AUTOMATION_TESTS && WITH_EDITOR && WITH_RECAST && ENABLE_VISUAL_LOG && UE_DEBUG_RECORDING_USING_VLOG && !UE_BUILD_SHIPPING
