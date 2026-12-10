// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckSceneTests.h"
#include "Camera/CameraActor.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/PointLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "ModularTestSuite.h"
#include "Modules/ModuleManager.h"
#include "PlayCheckSceneSnapshot.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "StaticMeshCompiler.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PlayCheckSceneTests)

IMPLEMENT_MODULE(FDefaultModuleImpl, PlayCheckSceneTests)

TSubclassOf<UModularTestSuite> UPlayCheckSceneTestBase::GetTestSuite_Implementation() const
{
	// The default suite returns the engine play world, which is null in a bare editor or commandlet.
	return UTransientWorldTestSuite::StaticClass();
}

FString UPlayCheckSceneTestBase::GetTags_Implementation() const
{
	return TEXT("[PlayCheck][PlayCheckScene]");
}

void UPlayCheckSceneTestBase::Teardown_Implementation(UModularTestSuite* Suite)
{
	// The suite's world outlives the test. Rename before destroying so the next test can reuse the names while these
	// wait for garbage collection.
	for (AActor* const Actor : SpawnedActors)
	{
		if (IsValid(Actor))
		{
			Actor->Rename(nullptr, nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
			Actor->Destroy();
		}
	}
	SpawnedActors.Reset();
}

AActor* UPlayCheckSceneTestBase::Spawn(UModularTestSuite* Suite, const TCHAR* Name, const FVector& Location, const TArray<FName>& Tags, UClass* ActorClass)
{
	FActorSpawnParameters Parameters;
	Parameters.Name = FName(Name);
	AActor* const Actor = Suite->GetTestWorld()->SpawnActor(ActorClass != nullptr ? ActorClass : AStaticMeshActor::StaticClass(), &Location, &FRotator::ZeroRotator, Parameters);
	if (Actor == nullptr)
	{
		AddError(FString::Printf(TEXT("could not spawn %s"), Name));
		return nullptr;
	}
	Actor->Tags = Tags;
	SpawnedActors.Add(Actor);
	return Actor;
}

void UPlayCheckSceneTestBase::GiveCube(AActor* const Actor)
{
	AStaticMeshActor* const MeshActor = Cast<AStaticMeshActor>(Actor);
	UStaticMesh* const CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (MeshActor == nullptr || CubeMesh == nullptr)
	{
		AddError(TEXT("could not give the actor the engine cube"));
		return;
	}
#if WITH_EDITOR
	// A mesh still compiling has no render data yet, and its bounds would be empty.
	FStaticMeshCompilingManager::Get().FinishCompilation({ CubeMesh });
#endif
	MeshActor->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
	MeshActor->GetStaticMeshComponent()->SetStaticMesh(CubeMesh);
}

FPlayCheckSceneSnapshot UPlayCheckSceneTestBase::Snap(UModularTestSuite* Suite, const FPlayCheckSceneQuery& Query)
{
	TValueOrError<FPlayCheckSceneSnapshot, FString> Snapshot = UE::PlayCheckScene::TakeSnapshot(*Suite->GetTestWorld(), Query);
	if (Snapshot.HasError())
	{
		AddError(FString::Printf(TEXT("snapshot failed: %s"), *Snapshot.GetError()));
		return FPlayCheckSceneSnapshot();
	}
	return Snapshot.StealValue();
}

FString UPlayCheckSceneTestBase::SnapError(UModularTestSuite* Suite, const FPlayCheckSceneQuery& Query)
{
	TValueOrError<FPlayCheckSceneSnapshot, FString> Snapshot = UE::PlayCheckScene::TakeSnapshot(*Suite->GetTestWorld(), Query);
	return Snapshot.HasError() ? Snapshot.GetError() : FString();
}

FPlayCheckSceneQuery UPlayCheckSceneTestBase::MakeQuery(const TCHAR* Subject, const EPlayCheckSceneDetail Detail)
{
	FPlayCheckSceneQuery Query;
	Query.Subject = Subject;
	Query.Detail = Detail;
	return Query;
}

FString UPlayCheckSceneTestBase::ActorNames(const FPlayCheckSceneSnapshot& Snapshot)
{
	TArray<FString> Names;
	for (const FPlayCheckSceneActor& Actor : Snapshot.Actors)
	{
		Names.Add(Actor.Name);
	}
	return FString::Join(Names, TEXT(","));
}

const FPlayCheckSceneActor* UPlayCheckSceneTestBase::FindActor(const FPlayCheckSceneSnapshot& Snapshot, const FString& Name)
{
	return Snapshot.Actors.FindByPredicate([&Name](const FPlayCheckSceneActor& Actor) { return Actor.Name == Name; });
}

void UPlayCheckSceneTest_WritesVersionedHeader::RunTest_Implementation(UModularTestSuite* Suite)
{
	const FPlayCheckSceneSnapshot Snapshot = Snap(Suite, MakeQuery(TEXT("point:0,0,0"), EPlayCheckSceneDetail::Summary));
	TEST_ASSERT_EQUAL_INT(TEXT("schemaVersion"), Snapshot.SchemaVersion, 3);
	TEST_ASSERT_TRUE(TEXT("detail"), Snapshot.Detail == EPlayCheckSceneDetail::Summary);
	TEST_ASSERT_EQUAL_STRING(TEXT("world name"), Snapshot.World.Name, Suite->GetTestWorld()->GetName());
	TEST_ASSERT_TRUE(TEXT("world type"), Snapshot.World.Type == EWorldType::Game);
	TEST_ASSERT_EQUAL_STRING(TEXT("net mode, as the engine names it"), Snapshot.World.NetMode, TEXT("Standalone"));
	TEST_ASSERT_TRUE(TEXT("has a frame number"), Snapshot.Time.Frame > 0);
	TEST_ASSERT_EQUAL_INT(TEXT("the query echoes the MaxActors used"), Snapshot.Query.MaxActors, 10);
}

void UPlayCheckSceneTest_MeasuresFromPointSubject::RunTest_Implementation(UModularTestSuite* Suite)
{
	Spawn(Suite, TEXT("Ahead"), FVector(500.0, 0.0, 0.0));
	Spawn(Suite, TEXT("Right"), FVector(0.0, 600.0, 0.0));
	Spawn(Suite, TEXT("Behind"), FVector(-700.0, 0.0, 0.0));
	Spawn(Suite, TEXT("Left"), FVector(0.0, -800.0, 300.0));
	Spawn(Suite, TEXT("AheadRight"), FVector(900.0, 900.0, 0.0));

	const FPlayCheckSceneSnapshot Snapshot = Snap(Suite, MakeQuery(TEXT("point:0,0,0")));
	struct FExpected { const TCHAR* Name; double Distance; int32 Bearing; EPlayCheckSceneDirection Direction; int32 HeightDelta; };
	const FExpected Expected[] = {
		{ TEXT("Ahead"), 500.0, 0, EPlayCheckSceneDirection::Ahead, 0 },
		{ TEXT("Right"), 600.0, 90, EPlayCheckSceneDirection::Right, 0 },
		{ TEXT("Behind"), 700.0, 180, EPlayCheckSceneDirection::Behind, 0 },
		{ TEXT("Left"), FMath::Sqrt(800.0 * 800.0 + 300.0 * 300.0), -90, EPlayCheckSceneDirection::Left, 300 },
		{ TEXT("AheadRight"), FMath::Sqrt(2.0) * 900.0, 45, EPlayCheckSceneDirection::AheadRight, 0 },
	};
	for (const FExpected& Each : Expected)
	{
		const FPlayCheckSceneActor* const Actor = FindActor(Snapshot, Each.Name);
		if (Actor == nullptr || !Actor->Distance.IsSet() || !Actor->Bearing.IsSet() || !Actor->Direction.IsSet() || !Actor->HeightDelta.IsSet())
		{
			AddError(FString::Printf(TEXT("%s is not listed with subject facts"), Each.Name));
			continue;
		}
		TEST_ASSERT_EQUAL_INT(*FString::Printf(TEXT("%s distance"), Each.Name), Actor->Distance.GetValue(), FMath::RoundToInt32(Each.Distance));
		// +180 and -180 are the same bearing.
		TEST_ASSERT_EQUAL_INT(*FString::Printf(TEXT("%s bearing"), Each.Name), FMath::Abs(Actor->Bearing.GetValue()), FMath::Abs(Each.Bearing));
		TEST_ASSERT_TRUE(*FString::Printf(TEXT("%s direction"), Each.Name), Actor->Direction.GetValue() == Each.Direction);
		TEST_ASSERT_EQUAL_INT(*FString::Printf(TEXT("%s heightDelta"), Each.Name), Actor->HeightDelta.GetValue(), Each.HeightDelta);
	}
	const FPlayCheckSceneActor* const Left = FindActor(Snapshot, TEXT("Left"));
	TEST_ASSERT_TRUE(TEXT("left is a negative bearing"), Left != nullptr && Left->Bearing.Get(0) < 0);
}

void UPlayCheckSceneTest_TurnsBearingsWithYaw::RunTest_Implementation(UModularTestSuite* Suite)
{
	Spawn(Suite, TEXT("PlusY"), FVector(0.0, 500.0, 0.0));
	Spawn(Suite, TEXT("PlusX"), FVector(500.0, 0.0, 0.0));
	const FPlayCheckSceneSnapshot Snapshot = Snap(Suite, MakeQuery(TEXT("point:0,0,0,90")));
	const FPlayCheckSceneActor* const PlusY = FindActor(Snapshot, TEXT("PlusY"));
	const FPlayCheckSceneActor* const PlusX = FindActor(Snapshot, TEXT("PlusX"));
	TEST_REQUIRE_TRUE(TEXT("both listed"), PlusY != nullptr && PlusX != nullptr);
	TEST_ASSERT_TRUE(TEXT("+Y is ahead when facing yaw 90"), PlusY->Direction.Get(EPlayCheckSceneDirection::Behind) == EPlayCheckSceneDirection::Ahead);
	TEST_ASSERT_TRUE(TEXT("+X is to the left when facing yaw 90"), PlusX->Direction.Get(EPlayCheckSceneDirection::Behind) == EPlayCheckSceneDirection::Left);
	TEST_ASSERT_EQUAL_INT(TEXT("the subject reports the yaw it measured from"), Snapshot.Subject.FacingYaw, 90);

	// A point's yaw is given, not a view, whatever BearingFromView says.
	FPlayCheckSceneQuery FromView = MakeQuery(TEXT("point:0,0,0,90"));
	FromView.bBearingFromView = true;
	TEST_ASSERT_FALSE(TEXT("a point's yaw is not from a view"), Snap(Suite, FromView).Subject.bFacingFromView);
}

void UPlayCheckSceneTest_SortsAndHonoursRadius::RunTest_Implementation(UModularTestSuite* Suite)
{
	Spawn(Suite, TEXT("Far"), FVector(5000.0, 0.0, 0.0));
	Spawn(Suite, TEXT("Near"), FVector(100.0, 0.0, 0.0));
	Spawn(Suite, TEXT("Mid"), FVector(1000.0, 0.0, 0.0));
	// Pivot 1540 cm away, but its 100 cm cube reaches to 1490: inside a 1500 radius.
	GiveCube(Spawn(Suite, TEXT("BigEdge"), FVector(1540.0, 0.0, 0.0)));

	TEST_ASSERT_EQUAL_STRING(TEXT("all, nearest first"), ActorNames(Snap(Suite, MakeQuery(TEXT("point:0,0,0")))), TEXT("Near,Mid,BigEdge,Far"));

	FPlayCheckSceneQuery Query = MakeQuery(TEXT("point:0,0,0"));
	Query.Radius = 1500.0;
	const FPlayCheckSceneSnapshot Snapshot = Snap(Suite, Query);
	TEST_ASSERT_EQUAL_STRING(TEXT("within 1500"), ActorNames(Snapshot), TEXT("Near,Mid,BigEdge"));
	const FPlayCheckSceneActor* const Edge = FindActor(Snapshot, TEXT("BigEdge"));
	TEST_REQUIRE_TRUE(TEXT("BigEdge listed at Standard"), Edge != nullptr && Edge->Standard.IsSet());
	TEST_ASSERT_EQUAL_INT(TEXT("bounds distance is to the cube's face"), Edge->Standard->BoundsDistance.Get(-1), 1490);
	TEST_ASSERT_EQUAL_INT(TEXT("distance is to the pivot"), Edge->Distance.Get(-1), 1540);
	TEST_ASSERT_TRUE(TEXT("the cube is 100 cm"), Edge->Standard->Size.Equals(FVector(100.0), 0.5));
}

void UPlayCheckSceneTest_FiltersByClassTagAndName::RunTest_Implementation(UModularTestSuite* Suite)
{
	Spawn(Suite, TEXT("Crate_A"), FVector(100.0, 0.0, 0.0), { TEXT("Loot") });
	Spawn(Suite, TEXT("Crate_B"), FVector(200.0, 0.0, 0.0));
	Spawn(Suite, TEXT("Barrel"), FVector(300.0, 0.0, 0.0), { TEXT("Loot"), TEXT("Explosive") });
	Spawn(Suite, TEXT("Overview"), FVector(400.0, 0.0, 0.0), {}, ACameraActor::StaticClass());

	FPlayCheckSceneQuery ByClass = MakeQuery(TEXT("point:0,0,0"));
	ByClass.Classes = { ACameraActor::StaticClass() };
	TEST_ASSERT_EQUAL_STRING(TEXT("class"), ActorNames(Snap(Suite, ByClass)), TEXT("Overview"));
	ByClass.Classes = { AActor::StaticClass() };
	TEST_ASSERT_EQUAL_STRING(TEXT("a parent class matches subclasses"), ActorNames(Snap(Suite, ByClass)), TEXT("Crate_A,Crate_B,Barrel,Overview"));

	FPlayCheckSceneQuery ByTag = MakeQuery(TEXT("point:0,0,0"));
	ByTag.Tags = { TEXT("loot") };
	TEST_ASSERT_EQUAL_STRING(TEXT("tag, ignoring case"), ActorNames(Snap(Suite, ByTag)), TEXT("Crate_A,Barrel"));

	FPlayCheckSceneQuery ByName = MakeQuery(TEXT("point:0,0,0"));
	ByName.NamePattern = TEXT("CRATE_");
	TEST_ASSERT_EQUAL_STRING(TEXT("substring, ignoring case"), ActorNames(Snap(Suite, ByName)), TEXT("Crate_A,Crate_B"));
	ByName.NamePattern = TEXT("/^Crate_B$|^Barrel$/");
	TEST_ASSERT_EQUAL_STRING(TEXT("regular expression between slashes"), ActorNames(Snap(Suite, ByName)), TEXT("Crate_B,Barrel"));
	ByName.NamePattern = TEXT("Crate_*");
	TEST_ASSERT_EQUAL_STRING(TEXT("no wildcards: * is a literal character"), ActorNames(Snap(Suite, ByName)), TEXT(""));

	FPlayCheckSceneQuery Combined = MakeQuery(TEXT("point:0,0,0"));
	Combined.Tags = { TEXT("Loot") };
	Combined.NamePattern = TEXT("Crate");
	TEST_ASSERT_EQUAL_STRING(TEXT("filters combine"), ActorNames(Snap(Suite, Combined)), TEXT("Crate_A"));
}

void UPlayCheckSceneTest_TruncatesAtMaxActors::RunTest_Implementation(UModularTestSuite* Suite)
{
	for (int32 Index = 0; Index < 5; ++Index)
	{
		Spawn(Suite, *FString::Printf(TEXT("Prop_%d"), Index), FVector(100.0 * (Index + 1), 0.0, 0.0));
	}
	FPlayCheckSceneQuery Query = MakeQuery(TEXT("point:0,0,0"));
	Query.MaxActors = 2;
	const FPlayCheckSceneSnapshot Snapshot = Snap(Suite, Query);
	TEST_ASSERT_EQUAL_STRING(TEXT("the two nearest"), ActorNames(Snapshot), TEXT("Prop_0,Prop_1"));
	TEST_ASSERT_EQUAL_INT(TEXT("matched"), Snapshot.Stats.Matched, 5);
	TEST_ASSERT_EQUAL_INT(TEXT("returned"), Snapshot.Stats.Returned, 2);
	TEST_ASSERT_TRUE(TEXT("truncated"), Snapshot.Stats.bTruncated);
	const int32* const StaticMeshes = Snapshot.Counts.ByKind.Find(TEXT("StaticMesh"));
	TEST_ASSERT_TRUE(TEXT("counts cover every match, not just the listed ones"), StaticMeshes != nullptr && *StaticMeshes == 5);
}

void UPlayCheckSceneTest_LeavesEnvironmentOut::RunTest_Implementation(UModularTestSuite* Suite)
{
	GiveCube(Spawn(Suite, TEXT("Box"), FVector(100.0, 0.0, 0.0)));
	Spawn(Suite, TEXT("Lamp"), FVector(200.0, 0.0, 0.0), {}, APointLight::StaticClass());

	const FPlayCheckSceneSnapshot Default = Snap(Suite, MakeQuery(TEXT("point:0,0,0")));
	TEST_ASSERT_EQUAL_STRING(TEXT("the default leaves the light out"), ActorNames(Default), TEXT("Box"));
	const FPlayCheckSceneActor* const Box = FindActor(Default, TEXT("Box"));
	TEST_ASSERT_TRUE(TEXT("a mesh actor is StaticMesh"), Box != nullptr && Box->Kind == EPlayCheckSceneKind::StaticMesh);
	TEST_ASSERT_GT_INT(TEXT("skipped count"), Default.Stats.SkippedEnvironment, 0);

	FPlayCheckSceneQuery Query = MakeQuery(TEXT("point:0,0,0"));
	Query.bIncludeEnvironment = true;
	const FPlayCheckSceneSnapshot WithEnvironment = Snap(Suite, Query);
	const FPlayCheckSceneActor* const Lamp = FindActor(WithEnvironment, TEXT("Lamp"));
	TEST_REQUIRE_TRUE(TEXT("included when asked"), Lamp != nullptr);
	TEST_ASSERT_TRUE(TEXT("kind"), Lamp->Kind == EPlayCheckSceneKind::Light);
}

void UPlayCheckSceneTest_DetailLevels::RunTest_Implementation(UModularTestSuite* Suite)
{
	GiveCube(Spawn(Suite, TEXT("Box"), FVector(100.0, 0.0, 0.0), { TEXT("Loot") }));

	const FPlayCheckSceneSnapshot SummarySnapshot = Snap(Suite, MakeQuery(TEXT("point:0,0,0"), EPlayCheckSceneDetail::Summary));
	const FPlayCheckSceneSnapshot StandardSnapshot = Snap(Suite, MakeQuery(TEXT("point:0,0,0")));
	const FPlayCheckSceneSnapshot FullSnapshot = Snap(Suite, MakeQuery(TEXT("point:0,0,0"), EPlayCheckSceneDetail::Full));
	const FPlayCheckSceneActor* const Summary = FindActor(SummarySnapshot, TEXT("Box"));
	const FPlayCheckSceneActor* const Standard = FindActor(StandardSnapshot, TEXT("Box"));
	const FPlayCheckSceneActor* const Full = FindActor(FullSnapshot, TEXT("Box"));
	TEST_REQUIRE_TRUE(TEXT("listed at every detail"), Summary != nullptr && Standard != nullptr && Full != nullptr);

	TEST_ASSERT_TRUE(TEXT("summary has direction"), Summary->Direction.IsSet());
	TEST_ASSERT_FALSE(TEXT("summary has no Standard block"), Summary->Standard.IsSet());

	TEST_REQUIRE_TRUE(TEXT("standard has a Standard block"), Standard->Standard.IsSet());
	TEST_ASSERT_TRUE(TEXT("standard has size"), Standard->Standard->Size.Equals(FVector(100.0), 0.5));
	TEST_ASSERT_TRUE(TEXT("standard has tags"), Standard->Standard->Tags.Contains(TEXT("Loot")));
	TEST_ASSERT_FALSE(TEXT("standard has no Full block"), Standard->Full.IsSet());

	TEST_REQUIRE_TRUE(TEXT("full has a Full block"), Full->Full.IsSet());
	TEST_ASSERT_GT_INT(TEXT("full lists components"), Full->Full->Components.Num(), 0);
	TEST_ASSERT_TRUE(TEXT("full has mobility"), Full->Full->Mobility == EComponentMobility::Movable);
}

void UPlayCheckSceneTest_ResolvesActorSubject::RunTest_Implementation(UModularTestSuite* Suite)
{
	AActor* const Hero = Spawn(Suite, TEXT("Hero"), FVector(1000.0, 0.0, 0.0));
	Spawn(Suite, TEXT("Sidekick"), FVector(1000.0, 300.0, 0.0));
	const FPlayCheckSceneSnapshot Snapshot = Snap(Suite, MakeQuery(TEXT("hero")));
	TEST_ASSERT_EQUAL_STRING(TEXT("subject name"), Snapshot.Subject.Name, TEXT("Hero"));
	TEST_ASSERT_TRUE(TEXT("subject kind"), Snapshot.Subject.Kind == EPlayCheckSceneSubjectKind::Actor);
	TEST_ASSERT_TRUE(TEXT("subject reference"), Snapshot.Subject.Actor == Hero);
	TEST_ASSERT_EQUAL_STRING(TEXT("only the other actor is listed"), ActorNames(Snapshot), TEXT("Sidekick"));
	const FPlayCheckSceneActor* const Sidekick = FindActor(Snapshot, TEXT("Sidekick"));
	TEST_REQUIRE_TRUE(TEXT("Sidekick listed"), Sidekick != nullptr);
	TEST_ASSERT_EQUAL_INT(TEXT("distance from the subject"), Sidekick->Distance.Get(-1), 300);
	TEST_ASSERT_TRUE(TEXT("to the subject's right"), Sidekick->Direction.Get(EPlayCheckSceneDirection::Behind) == EPlayCheckSceneDirection::Right);
}

void UPlayCheckSceneTest_RefusesWithReason::RunTest_Implementation(UModularTestSuite* Suite)
{
	Spawn(Suite, TEXT("Crate_A"), FVector(100.0, 0.0, 0.0));
	Spawn(Suite, TEXT("Crate_B"), FVector(200.0, 0.0, 0.0));
	TEST_ASSERT_TRUE(TEXT("unknown actor"), SnapError(Suite, MakeQuery(TEXT("NoSuchThing"))).Contains(TEXT("No actor")));
	TEST_ASSERT_TRUE(TEXT("ambiguous actor"), SnapError(Suite, MakeQuery(TEXT("Crate"))).Contains(TEXT("matches 2 actors")));
	TEST_ASSERT_TRUE(TEXT("no player in a world without one"), SnapError(Suite, MakeQuery(TEXT("player"))).Contains(TEXT("player controller")));
	TEST_ASSERT_TRUE(TEXT("a bad player number"), SnapError(Suite, MakeQuery(TEXT("player:x"))).Contains(TEXT("whole number")));
	TEST_ASSERT_TRUE(TEXT("malformed point"), SnapError(Suite, MakeQuery(TEXT("point:1,2"))).Contains(TEXT("point:X,Y,Z")));
	TEST_ASSERT_TRUE(TEXT("trailing junk in a point"), SnapError(Suite, MakeQuery(TEXT("point:1,2,3abc"))).Contains(TEXT("point:X,Y,Z")));

	FPlayCheckSceneQuery RadiusWithoutSubject = MakeQuery(TEXT("none"));
	RadiusWithoutSubject.Radius = 100.0;
	TEST_ASSERT_TRUE(TEXT("radius needs a subject"), SnapError(Suite, RadiusWithoutSubject).Contains(TEXT("Radius needs a subject")));

	FPlayCheckSceneQuery TooMany = MakeQuery(TEXT("none"));
	TooMany.MaxActors = UE::PlayCheckScene::MaxActorsCeiling + 1;
	TEST_ASSERT_TRUE(TEXT("MaxActors ceiling"), SnapError(Suite, TooMany).Contains(TEXT("MaxActors")));
}

void UPlayCheckSceneTest_NoSubjectSortsByName::RunTest_Implementation(UModularTestSuite* Suite)
{
	Spawn(Suite, TEXT("Zed"), FVector(100.0, 0.0, 0.0));
	Spawn(Suite, TEXT("Alpha"), FVector(900.0, 0.0, 0.0));
	const FPlayCheckSceneSnapshot Snapshot = Snap(Suite, MakeQuery(TEXT("none")));
	TEST_ASSERT_EQUAL_STRING(TEXT("by name"), ActorNames(Snapshot), TEXT("Alpha,Zed"));
	const FPlayCheckSceneActor* const Zed = FindActor(Snapshot, TEXT("Zed"));
	TEST_ASSERT_TRUE(TEXT("no bearing"), Zed != nullptr && !Zed->Bearing.IsSet());
	TEST_ASSERT_TRUE(TEXT("no direction counts"), Snapshot.Counts.ByDirection.IsEmpty());
	TEST_ASSERT_TRUE(TEXT("subject kind None"), Snapshot.Subject.Kind == EPlayCheckSceneSubjectKind::None);
}

void UPlayCheckSceneTest_WritesCompactJson::RunTest_Implementation(UModularTestSuite* Suite)
{
	for (int32 Index = 0; Index < 12; ++Index)
	{
		Spawn(Suite, *FString::Printf(TEXT("Prop_%d"), Index), FVector(100.3 * Index, 50.7 * Index, 0.0));
	}
	const FString Text = UE::PlayCheckScene::ToJson(Snap(Suite, MakeQuery(TEXT("point:0,0,0"), EPlayCheckSceneDetail::Summary)));
	TSharedPtr<FJsonObject> Parsed;
	TEST_REQUIRE_TRUE(TEXT("valid JSON"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Parsed) && Parsed.IsValid());
	TEST_ASSERT_FALSE(TEXT("numbers are whole, not 17-digit doubles"), Text.Contains(TEXT("00000")) || Text.Contains(TEXT("99999")));
	TEST_ASSERT_FALSE(TEXT("Summary carries no Standard blocks"), Text.Contains(TEXT("\"standard\":{")));
}

void UPlayCheckSceneTest_FindsWorlds::RunTest_Implementation(UModularTestSuite* Suite)
{
	const FString Name = Suite->GetTestWorld()->GetName();
	TValueOrError<UWorld*, FString> Resolved = UE::PlayCheckScene::ResolveWorld(Name);
	TEST_ASSERT_TRUE(TEXT("resolves by name"), !Resolved.HasError() && Resolved.GetValue() == Suite->GetTestWorld());
	TValueOrError<UWorld*, FString> Unknown = UE::PlayCheckScene::ResolveWorld(TEXT("pie:99"));
	TEST_ASSERT_TRUE(TEXT("an unknown world names the alternatives"), Unknown.HasError() && Unknown.GetError().Contains(TEXT("Worlds:")));
	TValueOrError<UWorld*, FString> BadNumber = UE::PlayCheckScene::ResolveWorld(TEXT("pie:x"));
	TEST_ASSERT_TRUE(TEXT("a bad PIE instance number"), BadNumber.HasError() && BadNumber.GetError().Contains(TEXT("whole number")));
	TEST_ASSERT_TRUE(TEXT("listed"), UE::PlayCheckScene::DescribeWorlds().ContainsByPredicate([&Name](const FPlayCheckSceneWorldInfo& Info) { return Info.Name == Name; }));
}

void UPlayCheckSceneTest_ReturnsActorReferences::RunTest_Implementation(UModularTestSuite* Suite)
{
	AActor* const Crate = Spawn(Suite, TEXT("Crate"), FVector(100.0, 0.0, 0.0));
	const FPlayCheckSceneSnapshot Snapshot = Snap(Suite, MakeQuery(TEXT("point:0,0,0")));
	const FPlayCheckSceneActor* const Entry = FindActor(Snapshot, TEXT("Crate"));
	TEST_REQUIRE_TRUE(TEXT("listed"), Entry != nullptr);
	TEST_ASSERT_TRUE(TEXT("the entry references the actor itself"), Entry->Actor == Crate);
	const FString Text = UE::PlayCheckScene::ToJson(Snapshot);
	TEST_ASSERT_TRUE(TEXT("JSON carries the actor's path"), Text.Contains(Crate->GetPathName()));
}

void UPlayCheckSceneTest_ReadsActorProperties::RunTest_Implementation(UModularTestSuite* Suite)
{
	AActor* const Tuned = Spawn(Suite, TEXT("Tuned"), FVector(100.0, 0.0, 0.0), { TEXT("Watch") });
	AActor* const Plain = Spawn(Suite, TEXT("Plain"), FVector(200.0, 0.0, 0.0));
	TEST_REQUIRE_TRUE(TEXT("actors spawned"), Tuned != nullptr && Plain != nullptr);
	Tuned->CustomTimeDilation = 0.5f;
	Tuned->SetOwner(Plain);
	// Zero, false and empty must still read as values, not as "".
	Plain->CustomTimeDilation = 0.0f;
	Plain->GetRootComponent()->SetVisibility(false);

	FPlayCheckSceneQuery Query = MakeQuery(TEXT("point:0,0,0"), EPlayCheckSceneDetail::Summary);
	Query.Properties = { TEXT("CustomTimeDilation"), TEXT("Owner"), TEXT("RootComponent.bVisible"), TEXT("NoSuchProperty"), TEXT(" CustomTimeDilation "), TEXT("Tags[0]") };
	const FPlayCheckSceneSnapshot Snapshot = Snap(Suite, Query);
	const FPlayCheckSceneActor* const TunedEntry = FindActor(Snapshot, TEXT("Tuned"));
	const FPlayCheckSceneActor* const PlainEntry = FindActor(Snapshot, TEXT("Plain"));
	TEST_REQUIRE_TRUE(TEXT("both listed, with properties"), TunedEntry != nullptr && PlainEntry != nullptr && TunedEntry->Properties.IsSet() && PlainEntry->Properties.IsSet());
	const TMap<FString, FString>& TunedValues = TunedEntry->Properties.GetValue();
	TEST_ASSERT_EQUAL_STRING(TEXT("a float in its text form"), TunedValues.FindRef(TEXT("CustomTimeDilation")), TEXT("0.500000"));
	TEST_ASSERT_EQUAL_STRING(TEXT("a zero float"), PlainEntry->Properties->FindRef(TEXT("CustomTimeDilation")), TEXT("0.000000"));
	TEST_ASSERT_EQUAL_STRING(TEXT("a false bool"), PlainEntry->Properties->FindRef(TEXT("RootComponent.bVisible")), TEXT("False"));
	TEST_ASSERT_TRUE(TEXT("an object property as the object's path"), TunedValues.FindRef(TEXT("Owner")).Contains(Plain->GetPathName()));
	TEST_ASSERT_EQUAL_STRING(TEXT("an empty object property"), PlainEntry->Properties->FindRef(TEXT("Owner")), TEXT("None"));
	TEST_ASSERT_EQUAL_STRING(TEXT("a bool through a component path"), TunedValues.FindRef(TEXT("RootComponent.bVisible")), TEXT("True"));
	TEST_ASSERT_EQUAL_STRING(TEXT("an indexed path, through PropertyPathHelpers"), TunedValues.FindRef(TEXT("Tags[0]")), TEXT("Watch"));
	TEST_ASSERT_FALSE(TEXT("an index past the end is left out"), PlainEntry->Properties->Contains(TEXT("Tags[0]")));
	TEST_ASSERT_EQUAL_INT(TEXT("a repeated path once, an unknown one left out"), TunedValues.Num(), 4);
	TEST_ASSERT_TRUE(TEXT("the unknown property is reported"), Snapshot.Stats.PropertiesNotFound.IsSet() && Snapshot.Stats.PropertiesNotFound.GetValue() == TArray<FString>({ TEXT("NoSuchProperty") }));
	TEST_ASSERT_TRUE(TEXT("the JSON carries the values"), UE::PlayCheckScene::ToJson(Snapshot).Contains(TEXT("\"properties\":{\"CustomTimeDilation\":\"0.500000\"")));

	// Without Properties, nothing extra.
	const FPlayCheckSceneSnapshot Bare = Snap(Suite, MakeQuery(TEXT("point:0,0,0"), EPlayCheckSceneDetail::Summary));
	const FPlayCheckSceneActor* const BareTuned = FindActor(Bare, TEXT("Tuned"));
	TEST_ASSERT_TRUE(TEXT("no properties unless asked"), BareTuned != nullptr && !BareTuned->Properties.IsSet() && !Bare.Stats.PropertiesNotFound.IsSet());
}

void UPlayCheckSceneTest_ReadsSubjectProperties::RunTest_Implementation(UModularTestSuite* Suite)
{
	AActor* const Hero = Spawn(Suite, TEXT("Hero"), FVector(1000.0, 0.0, 0.0));
	AActor* const Sidekick = Spawn(Suite, TEXT("Sidekick"), FVector(1000.0, 300.0, 0.0));
	TEST_REQUIRE_TRUE(TEXT("actors spawned"), Hero != nullptr && Sidekick != nullptr);
	Hero->CustomTimeDilation = 0.5f;

	FPlayCheckSceneQuery Query = MakeQuery(TEXT("hero"), EPlayCheckSceneDetail::Summary);
	Query.Properties = { TEXT("CustomTimeDilation") };
	const FPlayCheckSceneSnapshot Snapshot = Snap(Suite, Query);
	TEST_ASSERT_EQUAL_STRING(TEXT("the subject is still not listed"), ActorNames(Snapshot), TEXT("Sidekick"));
	TEST_REQUIRE_TRUE(TEXT("the subject carries its properties"), Snapshot.Subject.Properties.IsSet());
	TEST_ASSERT_EQUAL_STRING(TEXT("the subject's own value"), Snapshot.Subject.Properties->FindRef(TEXT("CustomTimeDilation")), TEXT("0.500000"));
	TEST_ASSERT_TRUE(TEXT("every property found: set and empty, not unset"), Snapshot.Stats.PropertiesNotFound.IsSet() && Snapshot.Stats.PropertiesNotFound->IsEmpty());
	TEST_ASSERT_TRUE(TEXT("the JSON says so"), UE::PlayCheckScene::ToJson(Snapshot).Contains(TEXT("\"propertiesNotFound\":[]")));

	// A property only the subject has counts as found.
	Hero->Tags = { TEXT("Leader") };
	Query.Properties = { TEXT("Tags[0]"), TEXT("NoSuchProperty") };
	const FPlayCheckSceneSnapshot OnlySubject = Snap(Suite, Query);
	TEST_ASSERT_EQUAL_STRING(TEXT("a value only the subject has"), OnlySubject.Subject.Properties.IsSet() ? OnlySubject.Subject.Properties->FindRef(TEXT("Tags[0]")) : FString(), TEXT("Leader"));
	TEST_ASSERT_TRUE(TEXT("only the unknown one is not found"), OnlySubject.Stats.PropertiesNotFound.IsSet() && OnlySubject.Stats.PropertiesNotFound.GetValue() == TArray<FString>({ TEXT("NoSuchProperty") }));

	// A point has no actor to read.
	FPlayCheckSceneQuery AtPoint = MakeQuery(TEXT("point:0,0,0"), EPlayCheckSceneDetail::Summary);
	AtPoint.Properties = { TEXT("CustomTimeDilation") };
	TEST_ASSERT_FALSE(TEXT("no subject properties for a point"), Snap(Suite, AtPoint).Subject.Properties.IsSet());
}

void UPlayCheckSceneTest_GivesObjectNameAsId::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_EDITOR
	AActor* const Marker = Spawn(Suite, TEXT("StaticMeshActor_IdTest"), FVector(100.0, 0.0, 0.0));
	AActor* const Plain = Spawn(Suite, TEXT("Plain"), FVector(200.0, 0.0, 0.0));
	TEST_REQUIRE_TRUE(TEXT("actors spawned"), Marker != nullptr && Plain != nullptr);
	Marker->SetActorLabel(TEXT("Marker_ImpactPoint"));

	for (const EPlayCheckSceneDetail Detail : { EPlayCheckSceneDetail::Summary, EPlayCheckSceneDetail::Standard })
	{
		const FPlayCheckSceneSnapshot Snapshot = Snap(Suite, MakeQuery(TEXT("point:0,0,0"), Detail));
		const FPlayCheckSceneActor* const MarkerEntry = FindActor(Snapshot, TEXT("Marker_ImpactPoint"));
		const FPlayCheckSceneActor* const PlainEntry = FindActor(Snapshot, TEXT("Plain"));
		TEST_REQUIRE_TRUE(TEXT("both listed by label"), MarkerEntry != nullptr && PlainEntry != nullptr);
		TEST_ASSERT_EQUAL_STRING(TEXT("Id is the object name"), MarkerEntry->Id, TEXT("StaticMeshActor_IdTest"));
		TEST_ASSERT_TRUE(TEXT("Id is empty when it matches the label"), PlainEntry->Id.IsEmpty());
	}
	const FString Json = UE::PlayCheckScene::ToJson(Snap(Suite, MakeQuery(TEXT("point:0,0,0"), EPlayCheckSceneDetail::Summary)));
	TEST_ASSERT_TRUE(TEXT("the JSON carries it at Summary"), Json.Contains(TEXT("\"id\":\"StaticMeshActor_IdTest\"")));

	const FPlayCheckSceneSnapshot FromMarker = Snap(Suite, MakeQuery(TEXT("Marker_ImpactPoint"), EPlayCheckSceneDetail::Summary));
	TEST_ASSERT_EQUAL_STRING(TEXT("the subject's Id too"), FromMarker.Subject.Id, TEXT("StaticMeshActor_IdTest"));
#else
	// Cooked builds have no labels: Name is already the object name.
	AddMessage(TEXT("labels are editor-only; nothing to check"));
#endif
}
