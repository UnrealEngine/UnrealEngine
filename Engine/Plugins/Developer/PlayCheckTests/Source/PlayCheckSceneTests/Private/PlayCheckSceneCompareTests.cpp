// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckSceneCompareTests.h"
#include "Camera/CameraActor.h"
#include "Components/MaterialBillboardComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/DefaultPawn.h"
#include "GameFramework/WorldSettings.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ModularTestSuite.h"
#include "PlayCheckSceneCompare.h"
#include "PlayCheckSceneRecorder.h"
#include "PlayCheckSceneSnapshot.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PlayCheckSceneCompareTests)

namespace
{
	const TCHAR* const ColorPath = TEXT("StaticMeshComponent.Materials[0].Color");

	const FPlayCheckSceneCompareActor* FindCompared(const FPlayCheckSceneComparison& Comparison, const FString& KeyEnd)
	{
		return Comparison.Actors.FindByPredicate([&KeyEnd](const FPlayCheckSceneCompareActor& Actor) { return Actor.Key.EndsWith(KeyEnd); });
	}

	void MoveLevelCollection(ULevel& Level, UWorld& From, UWorld& To)
	{
		if (FLevelCollection* const Source = From.FindCollectionByType(ELevelCollectionType::DynamicSourceLevels))
		{
			Source->RemoveLevel(&Level);
		}
		if (FLevelCollection* const Target = To.FindCollectionByType(ELevelCollectionType::DynamicSourceLevels))
		{
			Target->AddLevel(&Level);
		}
	}

	int32 CountOccurrences(const FString& Text, const TCHAR* Needle)
	{
		int32 Count = 0;
		for (int32 At = Text.Find(Needle, ESearchCase::CaseSensitive); At != INDEX_NONE; At = Text.Find(Needle, ESearchCase::CaseSensitive, ESearchDir::FromStart, At + 1))
		{
			++Count;
		}
		return Count;
	}
}

FString UPlayCheckSceneCompareTestBase::GetTags_Implementation() const
{
	return TEXT("[PlayCheck][PlayCheckScene][Compare]");
}

void UPlayCheckSceneCompareTestBase::Teardown_Implementation(UModularTestSuite* Suite)
{
	for (UFXSystemComponent* const Effect : Effects)
	{
		if (IsValid(Effect))
		{
			Effect->DestroyComponent();
		}
	}
	Effects.Reset();
	for (UWorld* const Streamed : StreamedWorlds)
	{
		if (IsValid(Streamed) && Streamed->PersistentLevel != nullptr)
		{
			if (UWorld* const Owning = Streamed->PersistentLevel->OwningWorld; Owning != nullptr && Owning != Streamed)
			{
				MoveLevelCollection(*Streamed->PersistentLevel, *Owning, *Streamed);
				Owning->RemoveLevel(Streamed->PersistentLevel);
			}
			Streamed->PersistentLevel->OwningWorld = Streamed;
			Streamed->DestroyWorld(/*bInformEngineOfWorld=*/false);
		}
	}
	StreamedWorlds.Reset();
	for (UWorld* const World : Worlds)
	{
		if (IsValid(World))
		{
			if (UPlayCheckSceneRecorder* const Recorder = World->GetSubsystem<UPlayCheckSceneRecorder>(); Recorder != nullptr && Recorder->IsRecording())
			{
				(void)Recorder->StopRecording();
			}
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(/*bInformEngineOfWorld=*/false);
		}
	}
	Worlds.Reset();
	Super::Teardown_Implementation(Suite);
}

UFXSystemAsset* UPlayCheckSceneCompareTestBase::MakeEffectAsset(const TCHAR* Name, const TCHAR* const PackagePath)
{
	// Counts are keyed by asset name, so the name must be exactly this: reuse one a previous test made.
	UPackage* const Package = PackagePath != nullptr ? CreatePackage(PackagePath) : GetTransientPackage();
	if (UPlayCheckSceneTestEffectAsset* const Existing = FindObject<UPlayCheckSceneTestEffectAsset>(Package, Name))
	{
		return Existing;
	}
	return NewObject<UPlayCheckSceneTestEffectAsset>(Package, FName(Name));
}

UPlayCheckSceneTestEffect* UPlayCheckSceneCompareTestBase::MakeEffect(UWorld& World, UFXSystemAsset* const Asset, const FVector& Location, const bool bActive, AActor* const Owner,
	UObject* const OuterOverride)
{
	UObject* const Outer = OuterOverride != nullptr ? OuterOverride : Owner != nullptr ? static_cast<UObject*>(Owner) : static_cast<UObject*>(&World);
	UPlayCheckSceneTestEffect* const Effect = NewObject<UPlayCheckSceneTestEffect>(Outer);
	Effect->Asset = Asset;
	Effect->bAutoActivate = false;
	if (Owner != nullptr && Owner->GetRootComponent() != nullptr)
	{
		Effect->SetupAttachment(Owner->GetRootComponent());
	}
	Effect->RegisterComponentWithWorld(&World);
	Effect->SetWorldLocation(Location);
	if (bActive)
	{
		Effect->Activate(/*bReset=*/true);
	}
	Effects.Add(Effect);
	return Effect;
}

UWorld* UPlayCheckSceneCompareTestBase::MakeWorld(const TCHAR* Name, const int32 PIEInstance)
{
	// Under PIE every world's package is the map's with its own UEDPIE_<N>_ prefix, which is what lets level actors be
	// matched across worlds: the same here, with a fresh map name per run so no earlier test's world is in the way.
	static int32 Run = 0;
	if (PIEInstance == 1)
	{
		++Run;
	}
	UPackage* const Package = CreatePackage(*FString::Printf(TEXT("/Temp/UEDPIE_%d_PCSCompare%d"), PIEInstance, Run));
	UWorld* const World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false, FName(FString::Printf(TEXT("%s%d"), Name, Run)), Package);
	if (World == nullptr || GEngine == nullptr)
	{
		AddError(FString::Printf(TEXT("could not create world %s"), Name));
		return nullptr;
	}
	FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
	Context.SetCurrentWorld(World);
	Worlds.Add(World);
	return World;
}

ULevel* UPlayCheckSceneCompareTestBase::MakeStreamedLevel(UWorld& World, const TCHAR* Name)
{
	UPackage* const Package = CreatePackage(*(World.GetOutermost()->GetName() + TEXT("_") + Name));
	UWorld* const Streamed = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false, FName(Name), Package);
	if (Streamed == nullptr || Streamed->PersistentLevel == nullptr)
	{
		AddError(FString::Printf(TEXT("could not create level %s"), Name));
		return nullptr;
	}
	StreamedWorlds.Add(Streamed);
	ULevel* const Level = Streamed->PersistentLevel;
	// Actors are iterated only in levels of the world's playing collection.
	MoveLevelCollection(*Level, *Streamed, World);
	Level->OwningWorld = &World;
	Level->bIsVisible = true;
	Level->bAlreadyInitializedNetworkActors = true;
	World.AddLevel(Level);
	return Level;
}

AActor* UPlayCheckSceneCompareTestBase::SpawnIn(UWorld& World, const TCHAR* Name, const FVector& Location, UClass* const ActorClass)
{
	FActorSpawnParameters Parameters;
	Parameters.Name = FName(Name);
	AActor* const Actor = World.SpawnActor(ActorClass != nullptr ? ActorClass : AStaticMeshActor::StaticClass(), &Location, &FRotator::ZeroRotator, Parameters);
	if (Actor == nullptr)
	{
		AddError(FString::Printf(TEXT("could not spawn %s"), Name));
	}
	return Actor;
}

void UPlayCheckSceneTest_ReadsMaterialParameters::RunTest_Implementation(UModularTestSuite* Suite)
{
	UMaterialInterface* const Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	TEST_REQUIRE_TRUE(TEXT("the engine's basic shape material"), Base != nullptr);
	AStaticMeshActor* const Painted = Cast<AStaticMeshActor>(Spawn(Suite, TEXT("PCS_Painted"), FVector(100.0, 0.0, 0.0)));
	AStaticMeshActor* const Plain = Cast<AStaticMeshActor>(Spawn(Suite, TEXT("PCS_Plain"), FVector(200.0, 0.0, 0.0)));
	TEST_REQUIRE_TRUE(TEXT("two mesh actors"), Painted != nullptr && Plain != nullptr);
	GiveCube(Painted);
	GiveCube(Plain);
	// As a team colour is set: a dynamic instance of the slot's material with its colour parameter changed.
	UMaterialInstanceDynamic* const Dynamic = Painted->GetStaticMeshComponent()->CreateDynamicMaterialInstance(0, Base);
	TEST_REQUIRE_TRUE(TEXT("a dynamic instance"), Dynamic != nullptr);
	const FLinearColor Red(1.0f, 0.0f, 0.0f, 1.0f);
	Dynamic->SetVectorParameterValue(TEXT("Color"), Red);
	Plain->GetStaticMeshComponent()->SetMaterial(0, Base);

	FPlayCheckSceneQuery Query = MakeQuery(TEXT("point:0,0,0"), EPlayCheckSceneDetail::Summary);
	Query.NamePattern = TEXT("/^PCS_(Painted|Plain)$/");
	// An index past what an int32 holds is no slot: parsed with wrapping it would be a negative one.
	const TCHAR* const OverflowPath = TEXT("StaticMeshComponent.Materials[4294967295].Color");
	Query.Properties = { ColorPath, TEXT("StaticMeshComponent.Materials[0]"), TEXT("StaticMeshComponent.Materials[0].PCS_NoSuchParameter"), TEXT("StaticMeshComponent.Materials[7].Color"), OverflowPath };
	const FPlayCheckSceneSnapshot Snapshot = Snap(Suite, Query);
	const FPlayCheckSceneActor* const PaintedEntry = FindActor(Snapshot, TEXT("PCS_Painted"));
	const FPlayCheckSceneActor* const PlainEntry = FindActor(Snapshot, TEXT("PCS_Plain"));
	TEST_REQUIRE_TRUE(TEXT("both listed with properties"), PaintedEntry != nullptr && PlainEntry != nullptr && PaintedEntry->Properties.IsSet() && PlainEntry->Properties.IsSet());
	TEST_ASSERT_EQUAL_STRING(TEXT("the instance's own colour"), PaintedEntry->Properties->FindRef(ColorPath), Red.ToString());
	FLinearColor BaseColor;
	TEST_REQUIRE_TRUE(TEXT("the base material has a colour"), Base->GetVectorParameterValue(FHashedMaterialParameterInfo(TEXT("Color")), BaseColor) && BaseColor != Red);
	TEST_ASSERT_EQUAL_STRING(TEXT("an unchanged material reads its default colour"), PlainEntry->Properties->FindRef(ColorPath), BaseColor.ToString());
	TEST_ASSERT_EQUAL_STRING(TEXT("Materials[0] is the dynamic instance"), PaintedEntry->Properties->FindRef(TEXT("StaticMeshComponent.Materials[0]")), Dynamic->GetPathName());
	TEST_ASSERT_EQUAL_STRING(TEXT("or the asset"), PlainEntry->Properties->FindRef(TEXT("StaticMeshComponent.Materials[0]")), Base->GetPathName());
	TEST_REQUIRE_TRUE(TEXT("not-found is reported"), Snapshot.Stats.PropertiesNotFound.IsSet());
	const TArray<FString>& NotFound = Snapshot.Stats.PropertiesNotFound.GetValue();
	TEST_ASSERT_TRUE(TEXT("an unknown parameter, a slot past the last and an overflowing index are not found, and nothing else"), NotFound.Num() == 3
		&& NotFound.Contains(TEXT("StaticMeshComponent.Materials[0].PCS_NoSuchParameter")) && NotFound.Contains(TEXT("StaticMeshComponent.Materials[7].Color"))
		&& NotFound.Contains(OverflowPath));

	// A material billboard keeps its materials in Elements and reports no slots; Materials[0] still reads its first.
	AStaticMeshActor* const Sign = Cast<AStaticMeshActor>(Spawn(Suite, TEXT("PCS_Sign"), FVector(300.0, 0.0, 0.0)));
	TEST_REQUIRE_TRUE(TEXT("a sign"), Sign != nullptr);
	UMaterialBillboardComponent* const Billboard = NewObject<UMaterialBillboardComponent>(Sign, TEXT("PCS_Billboard"));
	Billboard->AddElement(Base, nullptr, /*bSizeIsInScreenSpace=*/false, 32.0f, 32.0f, nullptr);
	Billboard->SetupAttachment(Sign->GetRootComponent());
	Sign->AddInstanceComponent(Billboard);
	Billboard->RegisterComponent();
	FPlayCheckSceneQuery SignQuery = MakeQuery(TEXT("point:0,0,0"), EPlayCheckSceneDetail::Summary);
	SignQuery.NamePattern = TEXT("/^PCS_Sign$/");
	SignQuery.Properties = { TEXT("InstanceComponents[0].Materials[0]"), TEXT("InstanceComponents[0].Materials[0].Color") };
	const FPlayCheckSceneSnapshot SignSnapshot = Snap(Suite, SignQuery);
	const FPlayCheckSceneActor* const SignEntry = FindActor(SignSnapshot, TEXT("PCS_Sign"));
	TEST_REQUIRE_TRUE(TEXT("the sign listed with properties"), SignEntry != nullptr && SignEntry->Properties.IsSet());
	TEST_ASSERT_EQUAL_STRING(TEXT("a billboard's element is its slot"), SignEntry->Properties->FindRef(TEXT("InstanceComponents[0].Materials[0]")), Base->GetPathName());
	TEST_ASSERT_EQUAL_STRING(TEXT("with its material's parameters"), SignEntry->Properties->FindRef(TEXT("InstanceComponents[0].Materials[0].Color")), BaseColor.ToString());

	// Recorded, a colour change shows on the frame it happened.
	FPlayCheckSceneRecordOptions Options = InMemory();
	Options.NamePattern = TEXT("PCS_Painted");
	Options.Properties = { ColorPath };
	TEST_REQUIRE_TRUE(TEXT("recording started"), Start(Suite, Options));
	TickWorld(Suite, 1);
	const FLinearColor Green(0.0f, 1.0f, 0.0f, 1.0f);
	Dynamic->SetVectorParameterValue(TEXT("Color"), Green);
	TickWorld(Suite, 1);
	Stop(Suite);
	const FPlayCheckSceneFrames Recorded = Frames(Suite);
	TEST_REQUIRE_TRUE(TEXT("two frames"), Recorded.Frames.Num() == 2);
	const FPlayCheckSceneFrameActor* const Before = FrameActor(Recorded.Frames[0], TEXT("PCS_Painted"));
	const FPlayCheckSceneFrameActor* const After = FrameActor(Recorded.Frames[1], TEXT("PCS_Painted"));
	TEST_REQUIRE_TRUE(TEXT("the actor in both, with its colour"), Before != nullptr && After != nullptr && Before->Properties.IsSet() && After->Properties.IsSet());
	TEST_ASSERT_EQUAL_STRING(TEXT("red first"), Before->Properties->FindRef(ColorPath), Red.ToString());
	TEST_ASSERT_EQUAL_STRING(TEXT("green after"), After->Properties->FindRef(ColorPath), Green.ToString());
}

void UPlayCheckSceneTest_ListsEffectsWithoutActors::RunTest_Implementation(UModularTestSuite* Suite)
{
	UWorld& World = *Suite->GetTestWorld();
	UFXSystemAsset* const Blast = MakeEffectAsset(TEXT("PCS_Blast"));
	UFXSystemAsset* const Smoke = MakeEffectAsset(TEXT("PCS_Smoke"));
	AActor* const Launcher = Spawn(Suite, TEXT("PCS_Launcher"), FVector(100.0, 0.0, 0.0));
	// One spawned at a location (outered to the world, no actor), one on an actor, one not playing.
	MakeEffect(World, Blast, FVector(300.0, 0.0, 0.0));
	MakeEffect(World, Blast, FVector(100.0, 0.0, 0.0), /*bActive=*/true, Launcher);
	MakeEffect(World, Smoke, FVector(50.0, 0.0, 0.0), /*bActive=*/false);

	FPlayCheckSceneQuery Query = MakeQuery(TEXT("point:0,0,0"), EPlayCheckSceneDetail::Summary);
	TEST_ASSERT_TRUE(TEXT("no effects unless asked"), !Snap(Suite, Query).Effects.IsSet());
	Query.bIncludeEffects = true;
	const FPlayCheckSceneSnapshot Snapshot = Snap(Suite, Query);
	TEST_REQUIRE_TRUE(TEXT("effects listed"), Snapshot.Effects.IsSet());
	const FPlayCheckSceneEffects& Playing = Snapshot.Effects.GetValue();
	TEST_ASSERT_EQUAL_INT(TEXT("the two playing, not the stopped one"), Playing.Playing, 2);
	TEST_ASSERT_TRUE(TEXT("counted per asset"), Playing.CountsByAsset.Num() == 1 && Playing.CountsByAsset.FindRef(TEXT("PCS_Blast")) == 2);
	TEST_REQUIRE_TRUE(TEXT("both described"), Playing.List.Num() == 2);
	TEST_ASSERT_TRUE(TEXT("nearest first, with its owner"), Playing.List[0].Owner.Get(FString()) == TEXT("PCS_Launcher") && Playing.List[0].Distance.Get(-1) == 100);
	TEST_ASSERT_TRUE(TEXT("the one spawned at a location has no owner"), !Playing.List[1].Owner.IsSet() && Playing.List[1].Distance.Get(-1) == 300
		&& Playing.List[1].Location.Equals(FVector(300.0, 0.0, 0.0)) && Playing.List[1].AssetName == TEXT("PCS_Blast") && Playing.List[1].Asset == Blast->GetPathName());
	Query.EffectPattern = TEXT("Smoke");
	TEST_ASSERT_EQUAL_INT(TEXT("EffectPattern filters by asset name"), Snap(Suite, Query).Effects.Get(FPlayCheckSceneEffects()).Playing, 0);

	// A pooled effect is outered to WorldSettings for life; attached to the launcher, the launcher is whose it is.
	MakeEffect(World, Smoke, FVector(100.0, 0.0, 0.0), /*bActive=*/true, Launcher, World.GetWorldSettings());
	const FPlayCheckSceneSnapshot Pooled = Snap(Suite, Query);
	TEST_ASSERT_TRUE(TEXT("a pooled effect's owner is what it is attached to"), Pooled.Effects.IsSet() && Pooled.Effects->List.Num() == 1
		&& Pooled.Effects->List[0].Owner.Get(FString()) == TEXT("PCS_Launcher"));

	// Two different assets with one name are counted apart, by path.
	UFXSystemAsset* const OtherBlast = MakeEffectAsset(TEXT("PCS_Blast"), TEXT("/Temp/PCSOtherEffects"));
	MakeEffect(World, OtherBlast, FVector(400.0, 0.0, 0.0));
	Query.EffectPattern = TEXT("Blast");
	const FPlayCheckSceneSnapshot Both = Snap(Suite, Query);
	TEST_ASSERT_TRUE(TEXT("assets that share a name are counted by path"), Both.Effects.IsSet() && Both.Effects->CountsByAsset.Num() == 2
		&& Both.Effects->CountsByAsset.FindRef(Blast->GetPathName()) == 2 && Both.Effects->CountsByAsset.FindRef(OtherBlast->GetPathName()) == 1);
}

void UPlayCheckSceneTest_RecordsEffects::RunTest_Implementation(UModularTestSuite* Suite)
{
	UWorld& World = *Suite->GetTestWorld();
	UFXSystemAsset* const Blast = MakeEffectAsset(TEXT("PCS_Blast"));
	UPlayCheckSceneTestEffect* const Shot = MakeEffect(World, Blast, FVector(0.0, 0.0, 0.0), /*bActive=*/false);
	FPlayCheckSceneRecordOptions Options = InMemory();
	Options.Name = TEXT("MTF_PlayCheckScene_Effects");
	Options.bWriteBinaryFile = true;
	Options.bWriteJsonLines = true;
	TEST_REQUIRE_TRUE(TEXT("recording started"), Start(Suite, Options));
	TickWorld(Suite, 2);
	// Two blasts for one shot, as a client that plays its own and the replicated one does.
	Shot->Activate(/*bReset=*/true);
	UPlayCheckSceneTestEffect* const Twin = MakeEffect(World, Blast, FVector(100.0, 0.0, 0.0));
	TickWorld(Suite, 1);
	Shot->Deactivate();
	Twin->Deactivate();
	TickWorld(Suite, 1);
	// Played again, as a pooled component is: a new effect.
	Shot->Activate(/*bReset=*/true);
	TickWorld(Suite, 1);
	const FPlayCheckSceneRecordingStatus Status = Stop(Suite);
	TEST_ASSERT_EQUAL_INT(TEXT("the status counts every start"), static_cast<int32>(Status.EffectsStarted), 3);

	const TValueOrError<FPlayCheckSceneRecordedEffects, FString> All = GetRecorder(Suite)->GetEffects({}, {}, TEXT(""), 200);
	TEST_REQUIRE_TRUE(TEXT("effects read"), All.HasValue());
	const TArray<FPlayCheckSceneRecordedEffect>& Started = All.GetValue().Effects;
	TEST_REQUIRE_TRUE(TEXT("three starts"), Started.Num() == 3);
	TEST_ASSERT_TRUE(TEXT("counted per asset"), All.GetValue().CountsByAsset.FindRef(TEXT("PCS_Blast")) == 3);
	TEST_ASSERT_TRUE(TEXT("the twins started on one frame and ended on the next"), Started[0].StartFrame == Started[1].StartFrame
		&& Started[0].EndFrame.Get(-1) == Started[0].StartFrame + 1 && Started[1].EndFrame.Get(-1) == Started[0].StartFrame + 1);
	TEST_ASSERT_TRUE(TEXT("the replay started after, and was still playing at the end"), Started[2].StartFrame == Started[0].StartFrame + 2 && !Started[2].EndFrame.IsSet());
	// The twins started in one tick, in whichever order the effects were found.
	const int32 TwinIndex = Started[0].Location.Equals(FVector(100.0, 0.0, 0.0)) ? 0 : 1;
	TEST_ASSERT_TRUE(TEXT("each with its place and no owner"), Started[TwinIndex].Location.Equals(FVector(100.0, 0.0, 0.0))
		&& Started[1 - TwinIndex].Location.Equals(FVector::ZeroVector) && !Started[0].Owner.IsSet() && !Started[1].Owner.IsSet());

	const TValueOrError<FPlayCheckSceneRecordedEffects, FString> Shot1 = GetRecorder(Suite)->GetEffects(Started[0].StartFrame, Started[0].StartFrame, TEXT(""), 200);
	TEST_ASSERT_TRUE(TEXT("a frame range counts that moment's effects"), Shot1.HasValue() && Shot1.GetValue().CountsByAsset.FindRef(TEXT("PCS_Blast")) == 2);
	const TValueOrError<FPlayCheckSceneRecordedEffects, FString> None = GetRecorder(Suite)->GetEffects({}, {}, TEXT("Smoke"), 200);
	TEST_ASSERT_TRUE(TEXT("AssetPattern filters"), None.HasValue() && None.GetValue().Stats.Matched == 0);
	TEST_ASSERT_TRUE(TEXT("MaxEffects is checked"), GetRecorder(Suite)->GetEffects({}, {}, TEXT(""), 0).HasError());
	const TValueOrError<FPlayCheckSceneRecordedEffects, FString> One = GetRecorder(Suite)->GetEffects({}, {}, TEXT(""), 1);
	TEST_ASSERT_TRUE(TEXT("MaxEffects keeps the earliest and still counts all"), One.HasValue() && One.GetValue().Effects.Num() == 1
		&& One.GetValue().Stats.bTruncated && One.GetValue().CountsByAsset.FindRef(TEXT("PCS_Blast")) == 3);

	TEST_REQUIRE_TRUE(TEXT("files written"), Status.Files.IsSet());
	const TValueOrError<FPlayCheckSceneRecordedEffects, FString> FromFile = UE::PlayCheckScene::LoadRecordingEffects(Status.Files->BinaryPath, {}, {}, TEXT(""), 200);
	TEST_REQUIRE_TRUE(TEXT("the file reads back"), FromFile.HasValue() && FromFile.GetValue().Effects.Num() == 3);
	for (int32 Index = 0; Index < 3; ++Index)
	{
		const FPlayCheckSceneRecordedEffect& Live = Started[Index];
		const FPlayCheckSceneRecordedEffect& File = FromFile.GetValue().Effects[Index];
		TEST_ASSERT_TRUE(TEXT("the same effects from the file"), File.Id == Live.Id && File.StartFrame == Live.StartFrame && File.EndFrame == Live.EndFrame
			&& File.AssetName == Live.AssetName && File.Location.Equals(Live.Location));
	}
	FString JsonLines;
	TEST_REQUIRE_TRUE(TEXT("JSON Lines read"), FFileHelper::LoadFileToString(JsonLines, *Status.Files->JsonLinesPath));
	TEST_ASSERT_EQUAL_INT(TEXT("an effectStarted line per start"), CountOccurrences(JsonLines, TEXT("\"event\":\"effectStarted\"")), 3);
	TEST_ASSERT_EQUAL_INT(TEXT("an effectEnded line per end"), CountOccurrences(JsonLines, TEXT("\"event\":\"effectEnded\"")), 2);

	// With RecordEffects off nothing is tracked, and reading says why, from the file too.
	Options.bRecordEffects = false;
	Options.bWriteJsonLines = false;
	TEST_REQUIRE_TRUE(TEXT("second recording started"), Start(Suite, Options));
	TickWorld(Suite, 1);
	const FPlayCheckSceneRecordingStatus Off = Stop(Suite);
	TEST_ASSERT_EQUAL_INT(TEXT("no effects tracked"), static_cast<int32>(Off.EffectsStarted), 0);
	TEST_ASSERT_TRUE(TEXT("GetEffects says it was off"), GetRecorder(Suite)->GetEffects({}, {}, TEXT(""), 200).HasError());
	TEST_ASSERT_TRUE(TEXT("and so does its file"), Off.Files.IsSet() && UE::PlayCheckScene::LoadRecordingEffects(Off.Files->BinaryPath, {}, {}, TEXT(""), 200).HasError());

	// Effects are checked every tick, not only the sampled ones: with every 4th tick sampled, a play of one tick and a
	// replay between two samples each count, and a component given another asset while playing is another play.
	Shot->Deactivate();
	Options.bRecordEffects = true;
	Options.EveryNFrames = 4;
	TEST_REQUIRE_TRUE(TEXT("third recording started"), Start(Suite, Options));
	TickWorld(Suite, 1);
	// Far enough out that a float cannot hold its half centimetre: 1000000.49 as a float is 1000000.5.
	UPlayCheckSceneTestEffect* const Far = MakeEffect(World, Blast, FVector(1000000.49, 0.0, 0.0));
	TickWorld(Suite, 1);
	Far->Deactivate();
	TickWorld(Suite, 1);
	Far->Activate(/*bReset=*/true);
	TickWorld(Suite, 1);
	Far->Asset = MakeEffectAsset(TEXT("PCS_Smoke"));
	TickWorld(Suite, 1);
	const FPlayCheckSceneRecordingStatus Sparse = Stop(Suite);
	const TValueOrError<FPlayCheckSceneRecordedEffects, FString> Seen = GetRecorder(Suite)->GetEffects({}, {}, TEXT(""), 200);
	TEST_REQUIRE_TRUE(TEXT("effects read"), Seen.HasValue());
	const TArray<FPlayCheckSceneRecordedEffect>& Plays = Seen.GetValue().Effects;
	TEST_REQUIRE_TRUE(*FString::Printf(TEXT("three plays though two ticks were sampled (got %d)"), Plays.Num()), Plays.Num() == 3);
	TEST_ASSERT_TRUE(TEXT("a play of one tick, then the replay"), Plays[0].EndFrame.Get(-1) == Plays[0].StartFrame + 1 && Plays[1].StartFrame == Plays[0].StartFrame + 2);
	TEST_ASSERT_TRUE(TEXT("another asset is another play"), Plays[1].EndFrame.Get(-1) == Plays[1].StartFrame + 1 && Plays[2].StartFrame == Plays[1].StartFrame + 1
		&& Plays[1].AssetName == TEXT("PCS_Blast") && Plays[2].AssetName == TEXT("PCS_Smoke") && !Plays[2].EndFrame.IsSet());
	TEST_ASSERT_TRUE(TEXT("in whole centimetres"), Plays[0].Location.Equals(FVector(1000000.0, 0.0, 0.0), 0.0));
	TEST_REQUIRE_TRUE(TEXT("its file written"), Sparse.Files.IsSet());
	const TValueOrError<FPlayCheckSceneRecordedEffects, FString> SparseFile = UE::PlayCheckScene::LoadRecordingEffects(Sparse.Files->BinaryPath, {}, {}, TEXT(""), 200);
	TEST_REQUIRE_TRUE(TEXT("the file reads back the three"), SparseFile.HasValue() && SparseFile.GetValue().Effects.Num() == 3);
	TEST_ASSERT_TRUE(TEXT("at the same place as live"), SparseFile.GetValue().Effects[0].Location.Equals(Plays[0].Location, 0.0));

	// What effects written between samples hold counts towards MaxMemoryMB on that tick, not at the next sample.
	Far->Deactivate();
	Options.EveryNFrames = 1000;
	Options.MaxMemoryMB = 1;
	Options.bWriteBinaryFile = false;
	TEST_REQUIRE_TRUE(TEXT("fourth recording started"), Start(Suite, Options));
	TickWorld(Suite, 1);
	// A long asset name makes each start a few kilobytes, so a few hundred pass 1 MB.
	UFXSystemAsset* const Long = MakeEffectAsset(*(FString(TEXT("PCS_Long_")) + FString::ChrN(1000, TEXT('x'))));
	for (int32 Index = 0; Index < 400; ++Index)
	{
		MakeEffect(World, Long, FVector(Index * 10.0, 0.0, 0.0));
	}
	TickWorld(Suite, 1);
	TEST_ASSERT_TRUE(TEXT("stopped at the limit on the unsampled tick that passed it"), !GetRecorder(Suite)->IsRecording()
		&& GetRecorder(Suite)->GetStatus().StoppedBecause.Contains(TEXT("MaxMemoryMB")));
}

void UPlayCheckSceneTest_ChecksEffectRecordingFiles::RunTest_Implementation(UModularTestSuite* Suite)
{
	UWorld& World = *Suite->GetTestWorld();
	FPlayCheckSceneRecordOptions Options = InMemory();
	Options.Name = TEXT("MTF_PlayCheckScene_EffectFile");
	Options.bWriteBinaryFile = true;
	TEST_REQUIRE_TRUE(TEXT("recording started"), Start(Suite, Options));
	MakeEffect(World, MakeEffectAsset(TEXT("PCS_Blast")), FVector(100.0, 0.0, 0.0));
	TickWorld(Suite, 2);
	const FPlayCheckSceneRecordingStatus Status = Stop(Suite);
	TEST_REQUIRE_TRUE(TEXT("file written"), Status.Files.IsSet());
	const FString& Path = Status.Files->BinaryPath;
	TEST_REQUIRE_TRUE(TEXT("it reads"), UE::PlayCheckScene::LoadRecordingEffects(Path, {}, {}, TEXT(""), 200).HasValue());
	TArray<uint8> Bytes;
	TEST_REQUIRE_TRUE(TEXT("file loaded"), FFileHelper::LoadFileToArray(Bytes, *Path));

	// The file is a magic number, a version and the JSON header, then the records.
	FMemoryReader Reader(Bytes);
	uint32 Magic = 0;
	uint32 Version = 0;
	FString Header;
	Reader << Magic << Version << Header;
	TEST_REQUIRE_TRUE(TEXT("a header naming RecordEffects"), !Reader.IsError() && Header.Contains(TEXT("\"bRecordEffects\""), ESearchCase::CaseSensitive));
	const int32 RecordsStart = static_cast<int32>(Reader.Tell());
	const auto Save = [&Path](const TCHAR* Suffix, const FString& NewHeader, TConstArrayView<uint8> Records, uint32 InMagic, uint32 InVersion)
	{
		TArray<uint8> Out;
		FMemoryWriter Writer(Out);
		FString HeaderCopy = NewHeader;
		Writer << InMagic << InVersion << HeaderCopy;
		Out.Append(Records.GetData(), Records.Num());
		const FString OutPath = FPaths::Combine(FPaths::GetPath(Path), FString::Printf(TEXT("MTF_PlayCheckScene_EffectFile_%s.pcsrec"), Suffix));
		return FFileHelper::SaveArrayToFile(Out, *OutPath) ? OutPath : FString();
	};
	const TConstArrayView<uint8> Records(Bytes.GetData() + RecordsStart, Bytes.Num() - RecordsStart);

	// One from before effects were recorded has no RecordEffects in its header: it has no effects, which is not none played.
	const FString OldPath = Save(TEXT("Old"), Header.Replace(TEXT("\"bRecordEffects\""), TEXT("\"bRecordEffects_FromAnotherBuild\""), ESearchCase::CaseSensitive), Records, Magic, Version);
	TEST_REQUIRE_TRUE(TEXT("old-style file written"), !OldPath.IsEmpty());
	const TValueOrError<FPlayCheckSceneRecordedEffects, FString> Old = UE::PlayCheckScene::LoadRecordingEffects(OldPath, {}, {}, TEXT(""), 200);
	TEST_ASSERT_TRUE(TEXT("a recording from before effects says it has none"), Old.HasError() && Old.GetError().Contains(TEXT("RecordEffects off")));

	// A string longer than its record fails the read rather than being allocated first.
	int32 EffectAt = INDEX_NONE;
	for (int32 At = 0; At + 5 <= Records.Num();)
	{
		uint32 Length = 0;
		FMemory::Memcpy(&Length, Records.GetData() + At + 1, sizeof(Length));
		if (Records[At] == 6)
		{
			EffectAt = At;
			break;
		}
		At += 5 + static_cast<int32>(Length);
	}
	TEST_REQUIRE_TRUE(TEXT("an EffectStarted record"), EffectAt != INDEX_NONE);
	TArray<uint8> Corrupt(Records.GetData(), Records.Num());
	// Type and length, then frame, two times and the id: the asset name's length is next.
	const int32 Huge = 0x3FFFFFFF;
	FMemory::Memcpy(Corrupt.GetData() + EffectAt + 1 + 4 + 8 + 8 + 8 + 4, &Huge, sizeof(Huge));
	const FString CorruptPath = Save(TEXT("Corrupt"), Header, Corrupt, Magic, Version);
	TEST_REQUIRE_TRUE(TEXT("corrupt file written"), !CorruptPath.IsEmpty());
	AddExpectedError(TEXT("String is too large"), 1);
	const TValueOrError<FPlayCheckSceneRecordedEffects, FString> Corrupted = UE::PlayCheckScene::LoadRecordingEffects(CorruptPath, {}, {}, TEXT(""), 200);
	TEST_ASSERT_TRUE(TEXT("rejected as malformed"), Corrupted.HasError() && Corrupted.GetError().Contains(TEXT("Malformed EffectStarted")));
}

void UPlayCheckSceneTest_ComparesWorlds::RunTest_Implementation(UModularTestSuite* Suite)
{
	UWorld* const Host = MakeWorld(TEXT("PCSCompareHost"), 1);
	UWorld* const Client = MakeWorld(TEXT("PCSCompareClient"), 2);
	TEST_REQUIRE_TRUE(TEXT("two worlds"), Host != nullptr && Client != nullptr);
	const auto PlaceInLevel = [](AActor* const Actor)
	{
		// What loading a level does to the actors it places, which every PIE world loads alike.
		if (Actor != nullptr)
		{
			Actor->bNetStartup = true;
		}
	};
	AActor* const SharedHost = SpawnIn(*Host, TEXT("Shared"), FVector(100.0, 0.0, 0.0));
	AActor* const SharedClient = SpawnIn(*Client, TEXT("Shared"), FVector(100.0, 0.0, 0.0));
	AActor* const SameHost = SpawnIn(*Host, TEXT("Same"), FVector(200.0, 0.0, 0.0));
	AActor* const SameClient = SpawnIn(*Client, TEXT("Same"), FVector(200.0, 0.0, 0.0));
	AActor* const OnlyHost = SpawnIn(*Host, TEXT("OnlyHost"), FVector(300.0, 0.0, 0.0));
	TEST_REQUIRE_TRUE(TEXT("actors spawned"), SharedHost != nullptr && SharedClient != nullptr && SameHost != nullptr && SameClient != nullptr && OnlyHost != nullptr);
	for (AActor* const Actor : { SharedHost, SharedClient, SameHost, SameClient, OnlyHost })
	{
		PlaceInLevel(Actor);
	}
	SharedHost->CustomTimeDilation = 1.0f;
	SharedClient->CustomTimeDilation = 2.0f;
	// Each world's copy of the same material instance: its path differs between worlds only by the PIE prefix.
	UMaterialInterface* const Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	TEST_REQUIRE_TRUE(TEXT("the engine's basic shape material"), Base != nullptr);
	for (AActor* const Actor : { SharedHost, SharedClient })
	{
		UPackage* const Package = CreatePackage(*(Actor->GetOutermost()->GetName() + TEXT("_Materials")));
		Cast<AStaticMeshActor>(Actor)->GetStaticMeshComponent()->SetMaterial(0, UMaterialInstanceDynamic::Create(Base, Package, TEXT("PCS_Tint")));
	}
	// Loading finishes: from here on a spawned actor is not a level's, as in a world that is playing.
	Host->PersistentLevel->bAlreadyInitializedNetworkActors = true;
	Client->PersistentLevel->bAlreadyInitializedNetworkActors = true;
	// Spawned on the client alone and not replicated: no other world can have it.
	SpawnIn(*Client, TEXT("LocalCopy"), FVector(400.0, 0.0, 0.0));
	SpawnIn(*Client, TEXT("ClientCamera"), FVector(500.0, 0.0, 0.0), ACameraActor::StaticClass());
	// Two of one name in two levels of the client, as a streamed level can have: two actors, not one.
	ULevel* const Streamed = MakeStreamedLevel(*Client, TEXT("PCSStreamed"));
	TEST_REQUIRE_TRUE(TEXT("a streamed level"), Streamed != nullptr);
	for (ULevel* const Level : { Client->PersistentLevel.Get(), Streamed })
	{
		FActorSpawnParameters Parameters;
		Parameters.Name = TEXT("LocalTwin");
		Parameters.OverrideLevel = Level;
		const FVector Location(600.0, 0.0, 0.0);
		TEST_REQUIRE_TRUE(TEXT("a twin spawned"), Client->SpawnActor(ADefaultPawn::StaticClass(), &Location, &FRotator::ZeroRotator, Parameters) != nullptr);
	}
	UFXSystemAsset* const Blast = MakeEffectAsset(TEXT("PCS_Blast"));
	MakeEffect(*Client, Blast, FVector(100.0, 0.0, 0.0));
	// The host plays a different asset of the same name: one each, which is not the same.
	UFXSystemAsset* const OtherBlast = MakeEffectAsset(TEXT("PCS_Blast"), TEXT("/Temp/PCSOtherEffects"));
	MakeEffect(*Host, OtherBlast, FVector(100.0, 0.0, 0.0));

	FPlayCheckSceneCompareQuery Query;
	Query.Worlds = { Host->GetName(), Client->GetName() };
	Query.Properties = { TEXT("CustomTimeDilation"), TEXT("StaticMeshComponent.OverrideMaterials[0]") };
	const TValueOrError<FPlayCheckSceneComparison, FString> Result = UE::PlayCheckScene::CompareWorlds(Query);
	TEST_REQUIRE_TRUE(*FString::Printf(TEXT("compared: %s"), Result.HasError() ? *Result.GetError() : TEXT("")), Result.HasValue());
	const FPlayCheckSceneComparison& Comparison = Result.GetValue();
	TEST_ASSERT_TRUE(TEXT("both worlds, in order"), Comparison.Worlds.Num() == 2 && Comparison.Worlds[0].Spec == Host->GetName() && Comparison.Worlds[1].Spec == Client->GetName());

	const FPlayCheckSceneCompareActor* const Shared = FindCompared(Comparison, TEXT(".Shared"));
	TEST_REQUIRE_TRUE(TEXT("the shared actor matched across worlds"), Shared != nullptr && Shared->Entries.Num() == 2 && Shared->Key.StartsWith(TEXT("level:")));
	TEST_ASSERT_TRUE(TEXT("its differing value is flagged"), Shared->bDiffers && Shared->DifferingProperties == TArray<FString>{ TEXT("CustomTimeDilation") } && Shared->MissingFrom.IsEmpty());
	TEST_ASSERT_TRUE(TEXT("with each world's value"), Shared->Entries[0].Properties.IsSet() && Shared->Entries[1].Properties.IsSet()
		&& Shared->Entries[0].Properties->FindRef(TEXT("CustomTimeDilation")) != Shared->Entries[1].Properties->FindRef(TEXT("CustomTimeDilation")));
	const FString HostTint = Shared->Entries[0].Properties->FindRef(TEXT("StaticMeshComponent.OverrideMaterials[0]"));
	const FString ClientTint = Shared->Entries[1].Properties->FindRef(TEXT("StaticMeshComponent.OverrideMaterials[0]"));
	TEST_ASSERT_TRUE(TEXT("each world's copy of an object is the same object"), HostTint.Contains(TEXT("UEDPIE_1_")) && ClientTint.Contains(TEXT("UEDPIE_2_"))
		&& !Shared->DifferingProperties.Contains(TEXT("StaticMeshComponent.OverrideMaterials[0]")));
	TEST_ASSERT_TRUE(TEXT("a value that differs comes first"), Comparison.Actors.Num() > 0 && Comparison.Actors[0].Key == Shared->Key);
	const FPlayCheckSceneCompareActor* const Same = FindCompared(Comparison, TEXT(".Same"));
	TEST_ASSERT_TRUE(TEXT("an actor the same everywhere does not differ"), Same != nullptr && !Same->bDiffers && Same->Entries.Num() == 2);
	const FPlayCheckSceneCompareActor* const Missing = FindCompared(Comparison, TEXT(".OnlyHost"));
	TEST_ASSERT_TRUE(TEXT("an actor the client lacks says so"), Missing != nullptr && Missing->bDiffers && Missing->MissingFrom == TArray<FString>{ Client->GetName() });
	const FPlayCheckSceneCompareActor* const Local = FindCompared(Comparison, TEXT(".LocalCopy"));
	TEST_ASSERT_TRUE(TEXT("a locally spawned actor is its own world's"), Local != nullptr && Local->Key.StartsWith(TEXT("local:")) && Local->Entries.Num() == 1
		&& Local->MissingFrom == TArray<FString>{ Host->GetName() });
	const int32 Twins = Comparison.Actors.FilterByPredicate([](const FPlayCheckSceneCompareActor& Actor) { return Actor.Key.EndsWith(TEXT(".LocalTwin")); }).Num();
	TEST_ASSERT_EQUAL_INT(TEXT("two of one name in two levels are two"), Twins, 2);
	TEST_ASSERT_TRUE(TEXT("a class only one world has differs in count"), Comparison.ClassCountsDiffer.Contains(TEXT("CameraActor")) && Comparison.ClassCountsDiffer.Contains(TEXT("DefaultPawn"))
		&& !Comparison.ClassCountsDiffer.Contains(TEXT("StaticMeshActor")));
	TEST_REQUIRE_TRUE(TEXT("effects counted per world"), Comparison.EffectCountsDiffer.IsSet() && Comparison.Counts.Num() == 2
		&& Comparison.Counts[0].EffectsByAsset.IsSet() && Comparison.Counts[1].EffectsByAsset.IsSet());
	TArray<FString> BothBlasts = { Blast->GetPathName(), OtherBlast->GetPathName() };
	BothBlasts.Sort();
	TEST_ASSERT_TRUE(TEXT("two assets of one name, one per machine, are counted apart and differ"), Comparison.EffectCountsDiffer.GetValue() == BothBlasts
		&& Comparison.Counts[1].EffectsByAsset->FindRef(Blast->GetPathName()) == 1 && !Comparison.Counts[0].EffectsByAsset->Contains(Blast->GetPathName())
		&& Comparison.Counts[0].EffectsByAsset->FindRef(OtherBlast->GetPathName()) == 1);
	TEST_ASSERT_TRUE(TEXT("the stats add up"), Comparison.Stats.Actors == 7 && Comparison.Stats.Same == 1 && Comparison.Stats.MissingSomewhere == 5
		&& Comparison.Stats.ValuesDiffer == 1 && Comparison.Stats.PropertiesNotFound.IsSet() && Comparison.Stats.PropertiesNotFound->IsEmpty());

	Query.bOnlyDifferences = true;
	const TValueOrError<FPlayCheckSceneComparison, FString> Differences = UE::PlayCheckScene::CompareWorlds(Query);
	TEST_ASSERT_TRUE(TEXT("OnlyDifferences leaves the same actor out"), Differences.HasValue() && Differences.GetValue().Actors.Num() == 6
		&& FindCompared(Differences.GetValue(), TEXT(".Same")) == nullptr && Differences.GetValue().Stats.Same == 1);
	Query.Worlds = { TEXT("PCS_NoSuchWorld") };
	TEST_ASSERT_TRUE(TEXT("an unknown world fails"), UE::PlayCheckScene::CompareWorlds(Query).HasError());
	Query.Worlds = { Host->GetName() };
	Query.MaxActors = 0;
	TEST_ASSERT_TRUE(TEXT("MaxActors is checked"), UE::PlayCheckScene::CompareWorlds(Query).HasError());
}

void UPlayCheckSceneTest_ReadsMaterialCollections::RunTest_Implementation(UModularTestSuite* Suite)
{
	UWorld* const Host = MakeWorld(TEXT("PCSCollectionHost"), 1);
	UWorld* const Client = MakeWorld(TEXT("PCSCollectionClient"), 2);
	TEST_REQUIRE_TRUE(TEXT("two worlds"), Host != nullptr && Client != nullptr);
	UMaterialParameterCollection* const Collection = NewObject<UMaterialParameterCollection>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(),
		UMaterialParameterCollection::StaticClass(), TEXT("PCS_Collection")));
	FCollectionScalarParameter Speed;
	Speed.ParameterName = TEXT("Speed");
	Speed.DefaultValue = 1.0f;
	Collection->ScalarParameters.Add(Speed);
	FCollectionVectorParameter Team;
	Team.ParameterName = TEXT("Team");
	Team.DefaultValue = FLinearColor(0.0f, 0.0f, 1.0f, 1.0f);
	Collection->VectorParameters.Add(Team);
	// A colour named as the scalar is: the engine keeps names unique per type only.
	FCollectionVectorParameter SpeedColour;
	SpeedColour.ParameterName = TEXT("Speed");
	SpeedColour.DefaultValue = FLinearColor(0.0f, 1.0f, 0.0f, 1.0f);
	Collection->VectorParameters.Add(SpeedColour);
	// And one inherited from a base collection.
	UMaterialParameterCollection* const BaseCollection = NewObject<UMaterialParameterCollection>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(),
		UMaterialParameterCollection::StaticClass(), TEXT("PCS_BaseCollection")));
	FCollectionScalarParameter Wind;
	Wind.ParameterName = TEXT("Wind");
	Wind.DefaultValue = 0.5f;
	BaseCollection->ScalarParameters.Add(Wind);
	const FObjectProperty* const BaseProperty = FindFProperty<FObjectProperty>(UMaterialParameterCollection::StaticClass(), TEXT("Base"));
	TEST_REQUIRE_TRUE(TEXT("the collection's base"), BaseProperty != nullptr);
	BaseProperty->SetObjectPropertyValue_InContainer(Collection, BaseCollection);
	const auto Find = [](const FPlayCheckSceneCollectionValues& Values, const TCHAR* Name, const TCHAR* Type)
	{
		return Values.Parameters.FindByPredicate([Name, Type](const FPlayCheckSceneCollectionParameter& Parameter) { return Parameter.Name == Name && Parameter.Type == Type; });
	};
	// Set on the host only, as a game sets a collection value on one machine.
	UMaterialParameterCollectionInstance* const HostInstance = Host->GetParameterCollectionInstance(Collection);
	TEST_REQUIRE_TRUE(TEXT("the host's instance"), HostInstance != nullptr && HostInstance->SetScalarParameterValue(TEXT("Speed"), 3.0f));

	const TValueOrError<FPlayCheckSceneCollectionValues, FString> HostValues = UE::PlayCheckScene::ReadMaterialCollection(*Host, Collection->GetPathName());
	TEST_REQUIRE_TRUE(TEXT("read on the host, inherited and same-named parameters too"), HostValues.HasValue() && HostValues.GetValue().Parameters.Num() == 4
		&& Find(HostValues.GetValue(), TEXT("Speed"), TEXT("Scalar")) != nullptr && Find(HostValues.GetValue(), TEXT("Team"), TEXT("Vector")) != nullptr
		&& Find(HostValues.GetValue(), TEXT("Speed"), TEXT("Vector")) != nullptr && Find(HostValues.GetValue(), TEXT("Wind"), TEXT("Scalar")) != nullptr);
	const FPlayCheckSceneCollectionParameter& HostSpeed = *Find(HostValues.GetValue(), TEXT("Speed"), TEXT("Scalar"));
	const FPlayCheckSceneCollectionParameter& HostTeam = *Find(HostValues.GetValue(), TEXT("Team"), TEXT("Vector"));
	const FPlayCheckSceneCollectionParameter& HostWind = *Find(HostValues.GetValue(), TEXT("Wind"), TEXT("Scalar"));
	const FPlayCheckSceneCollectionParameter& HostSpeedColour = *Find(HostValues.GetValue(), TEXT("Speed"), TEXT("Vector"));
	TEST_ASSERT_TRUE(TEXT("the inherited one at its base's default"), HostWind.Value == TEXT("0.5") && HostWind.Default == TEXT("0.5") && !HostWind.bChanged);
	TEST_ASSERT_TRUE(TEXT("the same-named colour apart from the scalar"), HostSpeedColour.Value == SpeedColour.DefaultValue.ToString() && !HostSpeedColour.bChanged);
	TEST_ASSERT_TRUE(TEXT("the host's speed is changed"), HostSpeed.Name == TEXT("Speed") && HostSpeed.Type == TEXT("Scalar") && HostSpeed.Value == TEXT("3.0")
		&& HostSpeed.Default == TEXT("1.0") && HostSpeed.bChanged);
	TEST_ASSERT_TRUE(TEXT("its colour is the default"), HostTeam.Name == TEXT("Team") && HostTeam.Type == TEXT("Vector") && HostTeam.Value == Team.DefaultValue.ToString() && !HostTeam.bChanged);
	const TValueOrError<FPlayCheckSceneCollectionValues, FString> ClientValues = UE::PlayCheckScene::ReadMaterialCollection(*Client, Collection->GetPathName());
	const FPlayCheckSceneCollectionParameter* const ClientSpeed = ClientValues.HasValue() ? Find(ClientValues.GetValue(), TEXT("Speed"), TEXT("Scalar")) : nullptr;
	TEST_ASSERT_TRUE(TEXT("the client's is its own"), ClientSpeed != nullptr && ClientSpeed->Value == TEXT("1.0") && !ClientSpeed->bChanged);
	TEST_ASSERT_TRUE(TEXT("a missing collection fails"), UE::PlayCheckScene::ReadMaterialCollection(*Host, TEXT("/Game/PCS_NoSuchCollection.PCS_NoSuchCollection")).HasError());

	FPlayCheckSceneCompareQuery Query;
	Query.Worlds = { Host->GetName(), Client->GetName() };
	Query.Collections = { Collection->GetPathName() };
	Query.bIncludeEffects = false;
	const TValueOrError<FPlayCheckSceneComparison, FString> Result = UE::PlayCheckScene::CompareWorlds(Query);
	TEST_REQUIRE_TRUE(TEXT("compared, a row per parameter and type"), Result.HasValue() && Result.GetValue().Collections.IsSet() && Result.GetValue().Collections->Num() == 4);
	const auto Row = [&Result](const TCHAR* Name, const TCHAR* Type)
	{
		return Result.GetValue().Collections->FindByPredicate([Name, Type](const FPlayCheckSceneCompareCollectionParameter& Row) { return Row.Parameter == Name && Row.Type == Type; });
	};
	const FPlayCheckSceneCompareCollectionParameter* const SpeedRow = Row(TEXT("Speed"), TEXT("Scalar"));
	TEST_REQUIRE_TRUE(TEXT("rows for each"), SpeedRow != nullptr && Row(TEXT("Team"), TEXT("Vector")) != nullptr && Row(TEXT("Speed"), TEXT("Vector")) != nullptr && Row(TEXT("Wind"), TEXT("Scalar")) != nullptr);
	TEST_ASSERT_TRUE(TEXT("the speed differs between machines"), SpeedRow->bDiffers
		&& SpeedRow->Values.FindRef(Host->GetName()) == TEXT("3.0") && SpeedRow->Values.FindRef(Client->GetName()) == TEXT("1.0"));
	TEST_ASSERT_TRUE(TEXT("the colours and the inherited one do not"), !Row(TEXT("Team"), TEXT("Vector"))->bDiffers && !Row(TEXT("Speed"), TEXT("Vector"))->bDiffers
		&& !Row(TEXT("Wind"), TEXT("Scalar"))->bDiffers);
	TEST_ASSERT_TRUE(TEXT("no effects asked, none counted"), !Result.GetValue().EffectCountsDiffer.IsSet());
}
