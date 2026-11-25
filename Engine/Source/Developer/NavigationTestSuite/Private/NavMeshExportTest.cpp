// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "NavMesh/RecastNavMeshGenerator.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR && ALLOW_DEBUG_FILES && ENABLE_VISUAL_LOG && !(UE_BUILD_SHIPPING || UE_BUILD_TEST)

#include "ActorFactories/ActorFactory.h"
#include "Builders/CubeBuilder.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/NotNull.h"
#include "Misc/Optional.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavMesh/RecastHelpers.h"
#include "NavMeshTestWorld.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace UE::NavigationTestSuite::Private::NavMeshExport
{

/** Agent served by the volume SpawnTestGeometry makes, which covers the whole floor. */
constexpr int32 FullAgentIndex = 0;
const FName FullAgentName = TEXT("Default");
constexpr float FullAgentRadius = 35.f;
constexpr float FullAgentHeight = 144.f;

/** Agent served by a volume over a floor corner no obstacle of SpawnTestGeometry reaches. */
constexpr int32 CornerAgentIndex = 1;
const FName CornerAgentName = TEXT("Large");
constexpr float CornerAgentRadius = 70.f;
constexpr float CornerAgentHeight = 200.f;
const FVector CornerVolumeCenter(-1600.f, 1600.f, 0.f);
const FVector CornerVolumeSize(400.f, 400.f, 400.f);

/** Agent no volume serves, so its navmesh's generator has no valid bounds. */
constexpr int32 UnboundedAgentIndex = 2;
const FName UnboundedAgentName = TEXT("Small");
constexpr float UnboundedAgentRadius = 20.f;
constexpr float UnboundedAgentHeight = 100.f;

constexpr int32 AgentCount = 3;
/** The full and corner agents' navmeshes; the unbounded one is skipped. */
constexpr int32 ExpectedFileCount = 2;

constexpr float TickDeltaSeconds = 0.01f;

struct FExportedFile
{
	int32 VertexCount = 0;
	FString BoundsLine;
};

/** Unset when the file cannot be read. */
TOptional<FExportedFile> ReadExportedFile(const FString& FileName)
{
	TArray<FString> Lines;
	if (!FFileHelper::LoadFileToStringArray(Lines, *FileName))
	{
		return {};
	}
	FExportedFile File;
	for (const FString& Line : Lines)
	{
		if (Line.StartsWith(TEXT("v ")))
		{
			++File.VertexCount;
		}
		else if (Line.StartsWith(TEXT("rd_bbox ")))
		{
			File.BoundsLine = Line;
		}
	}
	return File;
}

/** The rd_bbox line the export writes for a generator with these bounds. */
FString ExpectedBoundsLine(const FBox& TotalNavBounds)
{
	const FBox RecastBounds = Unreal2RecastBox(TotalNavBounds);
	const FBox Box = FBox::BuildAABB(RecastBounds.GetCenter(), RecastBounds.GetExtent());
	return FString::Printf(TEXT("rd_bbox %7.7f %7.7f %7.7f %7.7f %7.7f %7.7f")
		, Box.Min.X, Box.Min.Y, Box.Min.Z, Box.Max.X, Box.Max.Y, Box.Max.Z);
}

FNavDataConfig MakeAgent(const FName Name, const float Radius, const float Height)
{
	FNavDataConfig Agent(Radius, Height);
	Agent.Name = Name;
	Agent.SetNavDataClass(ARecastNavMesh::StaticClass());
	return Agent;
}

void ServeOnlyAgent(TNotNull<ANavMeshBoundsVolume*> Volume, const int32 AgentIndex)
{
	Volume->SupportedAgents.Empty();
	Volume->SupportedAgents.Set(AgentIndex);
	Volume->SupportedAgents.MarkInitialized();
}

bool SpawnBoundsVolume(FAutomationTestBase& Test, TNotNull<UWorld*> World, const FVector& Center, const FVector& Size
	, const int32 AgentIndex)
{
	ANavMeshBoundsVolume* Volume = World->SpawnActor<ANavMeshBoundsVolume>(Center, FRotator::ZeroRotator);
	if (!Test.TestNotNull(TEXT("Spawned bounds volume"), Volume))
	{
		return false;
	}
	UCubeBuilder* CubeBuilder = NewObject<UCubeBuilder>();
	CubeBuilder->X = static_cast<float>(Size.X);
	CubeBuilder->Y = static_cast<float>(Size.Y);
	CubeBuilder->Z = static_cast<float>(Size.Z);
	UActorFactory::CreateBrushForVolumeActor(Volume, CubeBuilder);
	ServeOnlyAgent(Volume, AgentIndex);
	return true;
}

/** Keeps every line a console command writes to its output device. */
struct FCapturedOutput : FOutputDevice
{
	TArray<FString> Lines;

	virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		Lines.Emplace(V);
	}
};


} // namespace UE::NavigationTestSuite::Private::NavMeshExport

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshExport_PerNavMeshBounds,
	"System.Navigation.NavMesh.Export.PerNavMeshBounds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/**
 * Three agents: one served by a volume over the whole floor, one by a volume over an obstacle-free corner, one by no volume.
 * The ExportNavigation console command runs on the world; each file it lists has to carry its own navmesh's bounds and the geometry inside them,
 * and the unbounded navmesh is skipped without failing the export.
 */
bool FNavMeshExport_PerNavMeshBounds::RunTest(const FString& Parameters)
{
	using namespace UE::NavigationTestSuite::Private::NavMeshExport;
	using UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment;

	// a navigation system copies its supported agents from its own class's default object, and the project may configure any subclass,
	// so the agents go into every navigation system class's default object for the duration of the test.
	// SupportedAgents is protected, which rules out GET_MEMBER_NAME_CHECKED from here
	const FArrayProperty* AgentsProperty = FindFProperty<FArrayProperty>(UNavigationSystemV1::StaticClass(), TEXT("SupportedAgents"));
	if (!TestNotNull(TEXT("UNavigationSystemV1::SupportedAgents property"), AgentsProperty))
	{
		return false;
	}
	TArray<FNavDataConfig> TestAgents;
	TestAgents.SetNum(AgentCount);
	TestAgents[FullAgentIndex] = MakeAgent(FullAgentName, FullAgentRadius, FullAgentHeight);
	TestAgents[CornerAgentIndex] = MakeAgent(CornerAgentName, CornerAgentRadius, CornerAgentHeight);
	TestAgents[UnboundedAgentIndex] = MakeAgent(UnboundedAgentName, UnboundedAgentRadius, UnboundedAgentHeight);
	// declared ahead of the agent restore so it runs after it: the test map and its navmeshes give way to a map built with the
	// project's own agents
	ON_SCOPE_EXIT
	{
		FAutomationEditorCommonUtils::CreateNewMap();
	};
	// classes are held weakly: CreateNewMap collects garbage, which can take a non-native class and its default object with it
	TArray<TPair<TWeakObjectPtr<UClass>, TArray<FNavDataConfig>>> SavedAgents;
	ON_SCOPE_EXIT
	{
		for (TPair<TWeakObjectPtr<UClass>, TArray<FNavDataConfig>>& Saved : SavedAgents)
		{
			const UClass* Class = Saved.Key.Get();
			UObject* DefaultObject = Class != nullptr ? Class->GetDefaultObject(/*bCreateIfNeeded*/false) : nullptr;
			if (DefaultObject != nullptr)
			{
				*AgentsProperty->ContainerPtrToValuePtr<TArray<FNavDataConfig>>(DefaultObject) = MoveTemp(Saved.Value);
			}
		}
	};
	for (TObjectIterator<UClass> It; It; ++It)
	{
		if (It->IsChildOf(UNavigationSystemV1::StaticClass()))
		{
			TArray<FNavDataConfig>* Agents = AgentsProperty->ContainerPtrToValuePtr<TArray<FNavDataConfig>>(It->GetDefaultObject());
			SavedAgents.Emplace(*It, *Agents);
			*Agents = TestAgents;
		}
	}

	FNavMeshTestEnvironment Environment;
	Environment.World = FAutomationEditorCommonUtils::CreateNewMap();
	if (!TestNotNull(TEXT("CreateNewMap() world"), Environment.World))
	{
		return false;
	}
	Environment.NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(Environment.World);
	if (!TestNotNull(TEXT("Navigation system"), Environment.NavSys))
	{
		return false;
	}
	if (!TestEqual(TEXT("Supported agents"), Environment.NavSys->GetSupportedAgents().Num(), TestAgents.Num()))
	{
		return false;
	}
	if (!Environment.SpawnTestGeometry(*this))
	{
		return false;
	}

	for (TActorIterator<ANavMeshBoundsVolume> It(Environment.World); It; ++It)
	{
		ServeOnlyAgent(*It, FullAgentIndex);
	}
	if (!SpawnBoundsVolume(*this, Environment.World, CornerVolumeCenter, CornerVolumeSize, CornerAgentIndex))
	{
		return false;
	}
	for (TActorIterator<ANavMeshBoundsVolume> It(Environment.World); It; ++It)
	{
		Environment.NavSys->OnNavigationBoundsUpdated(*It);
	}

	Environment.NavSys->RemoveNavigationBuildLock(ENavigationBuildLock::NoUpdateInEditor | ENavigationBuildLock::NoUpdateInPIE
		| ENavigationBuildLock::InitialLock | ENavigationBuildLock::Custom | ENavigationBuildLock::AsyncLoadLock
		, UNavigationSystemV1::ELockRemovalRebuildAction::NoRebuild);
	// deferred component registration flushes during the tick
	Environment.NavSys->Tick(TickDeltaSeconds);
	Environment.NavSys->Build();

	// the export names each file after the navmesh's index in NavDataSet, which is registration order, not agent order
	auto FindNavDataSetIndex = [&Environment](const FName AgentName) -> int32
	{
		return Environment.NavSys->NavDataSet.IndexOfByPredicate([AgentName](const ANavigationData* NavData)
			{
				return NavData != nullptr && NavData->IsA<ARecastNavMesh>() && NavData->GetConfig().Name == AgentName;
			});
	};
	auto NavMeshAt = [&Environment](const int32 NavDataSetIndex) -> const ARecastNavMesh*
	{
		return NavDataSetIndex != INDEX_NONE ? Cast<ARecastNavMesh>(Environment.NavSys->NavDataSet[NavDataSetIndex]) : nullptr;
	};
	const int32 FullIndex = FindNavDataSetIndex(FullAgentName);
	const int32 CornerIndex = FindNavDataSetIndex(CornerAgentName);
	const int32 UnboundedIndex = FindNavDataSetIndex(UnboundedAgentName);
	const ARecastNavMesh* FullNavMesh = NavMeshAt(FullIndex);
	const ARecastNavMesh* CornerNavMesh = NavMeshAt(CornerIndex);
	const ARecastNavMesh* UnboundedNavMesh = NavMeshAt(UnboundedIndex);
	if (!TestNotNull(TEXT("Full agent's navmesh"), FullNavMesh)
		|| !TestNotNull(TEXT("Corner agent's navmesh"), CornerNavMesh)
		|| !TestNotNull(TEXT("Unbounded agent's navmesh"), UnboundedNavMesh))
	{
		return false;
	}
	// ARecastNavMesh::CreateGeneratorInstance only ever makes an FRecastNavMeshGenerator
	const FRecastNavMeshGenerator* FullGenerator = static_cast<const FRecastNavMeshGenerator*>(FullNavMesh->GetGenerator());
	const FRecastNavMeshGenerator* CornerGenerator = static_cast<const FRecastNavMeshGenerator*>(CornerNavMesh->GetGenerator());
	const FRecastNavMeshGenerator* UnboundedGenerator = static_cast<const FRecastNavMeshGenerator*>(UnboundedNavMesh->GetGenerator());
	if (!TestNotNull(TEXT("Full navmesh's generator"), FullGenerator)
		|| !TestNotNull(TEXT("Corner navmesh's generator"), CornerGenerator)
		|| !TestNotNull(TEXT("Unbounded navmesh's generator"), UnboundedGenerator))
	{
		return false;
	}
	if (!TestFalse(TEXT("The full and corner generators' bounds differ")
			, FullGenerator->GetTotalBounds().Equals(CornerGenerator->GetTotalBounds()))
		|| !TestFalse(TEXT("The unbounded generator has no valid bounds"), bool(UnboundedGenerator->GetTotalBounds().IsValid)))
	{
		return false;
	}

	const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("NavMeshExport")));
	IFileManager::Get().DeleteDirectory(*Directory, /*RequireExists*/false, /*Tree*/true);
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Directory, /*RequireExists*/false, /*Tree*/true);
	};
	AddExpectedMessagePlain(TEXT("its generator has no valid navigation bounds"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains
		, /*Occurrences*/1);
	FCapturedOutput Output;
	TestTrue(TEXT("ExportNavigation is a registered console command")
		, IConsoleManager::Get().ProcessUserConsoleInput(*FString::Printf(TEXT("ExportNavigation %s"), *Directory), Output, Environment.World));

	const FString ExportedPrefix = TEXT("Exported navigation data to ");
	TArray<FString> WrittenFiles;
	for (const FString& Line : Output.Lines)
	{
		if (Line.StartsWith(ExportedPrefix))
		{
			WrittenFiles.Add(Line.RightChop(ExportedPrefix.Len()));
		}
		else
		{
			AddError(FString::Printf(TEXT("ExportNavigation printed more than the written files: '%s'"), *Line));
		}
	}
	auto FindFile = [&WrittenFiles](const int32 NavDataSetIndex) -> const FString*
	{
		const FString Tag = FString::Printf(TEXT("_NavDataSet%d_"), NavDataSetIndex);
		return WrittenFiles.FindByPredicate([&Tag](const FString& File) { return File.Contains(Tag); });
	};
	TestEqual(TEXT("Files written, one per bounded navmesh"), WrittenFiles.Num(), ExpectedFileCount);
	TestNull(TEXT("No file for the unbounded navmesh"), FindFile(UnboundedIndex));
	const FString* FullFileName = FindFile(FullIndex);
	const FString* CornerFileName = FindFile(CornerIndex);
	if (!TestNotNull(TEXT("File for the full navmesh"), FullFileName) || !TestNotNull(TEXT("File for the corner navmesh"), CornerFileName))
	{
		return false;
	}
	const FString ExpectedStem = FPaths::Combine(Directory, Environment.World->GetName());
	TestTrue(FString::Printf(TEXT("'%s' is in the given directory and named after the world"), **FullFileName), FullFileName->StartsWith(ExpectedStem));

	const TOptional<FExportedFile> ReadFullFile = ReadExportedFile(*FullFileName);
	const TOptional<FExportedFile> ReadCornerFile = ReadExportedFile(*CornerFileName);
	if (!TestTrue(TEXT("Full navmesh's file reads back"), ReadFullFile.IsSet())
		|| !TestTrue(TEXT("Corner navmesh's file reads back"), ReadCornerFile.IsSet()))
	{
		return false;
	}
	const FExportedFile& FullFile = ReadFullFile.GetValue();
	const FExportedFile& CornerFile = ReadCornerFile.GetValue();
	TestEqual(TEXT("Full navmesh's file has its own generator's bounds")
		, FullFile.BoundsLine, ExpectedBoundsLine(FullGenerator->GetTotalBounds()));
	TestEqual(TEXT("Corner navmesh's file has its own generator's bounds")
		, CornerFile.BoundsLine, ExpectedBoundsLine(CornerGenerator->GetTotalBounds()));
	TestTrue(TEXT("Corner navmesh's file has geometry"), CornerFile.VertexCount > 0);
	TestTrue(FString::Printf(TEXT("Corner navmesh's file has fewer vertices than the full navmesh's (%d vs %d)")
		, CornerFile.VertexCount, FullFile.VertexCount), CornerFile.VertexCount < FullFile.VertexCount);

	return !HasAnyErrors();
}

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR && ALLOW_DEBUG_FILES && ENABLE_VISUAL_LOG && !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
