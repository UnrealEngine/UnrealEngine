// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "E2EBuiltInOpsTests.h"

#include "E2EAcceptanceTests.h"

#include "E2E/MTFBuiltInOps.h"
#include "E2E/MTFEnv.h"
#include "E2E/MTFInProcessRoles.h"
#include "E2E/MTFObjectHandle.h"
#include "E2E/MTFOpMacros.h"
#include "E2E/MTFRoles.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/DefaultPawn.h"
#include "GameFramework/GameModeBase.h"
#include "HAL/IConsoleManager.h"
#include "UObject/Class.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#include "UnrealEngine.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(E2EBuiltInOpsTests)

namespace
{
	int32 GMTFTestIntCVar = 0;
	FAutoConsoleVariableRef CVarMTFTestInt(
		TEXT("MTF.Test.IntCVar"),
		GMTFTestIntCVar,
		TEXT("Test-only CVar for MTFAcc_BuiltIn_SetCVar_TypedRoundTrip."),
		ECVF_Default);

	float GMTFTestFloatCVar = 0.0f;
	FAutoConsoleVariableRef CVarMTFTestFloat(
		TEXT("MTF.Test.FloatCVar"),
		GMTFTestFloatCVar,
		TEXT("Test-only CVar for MTFAcc_BuiltIn_SetCVar_TypedRoundTrip."),
		ECVF_Default);

	FActorHandle SpawnActorThroughReflection(UMTFBuiltInServerOps* Ops)
	{
		UFunction* const Function = Ops->FindFunctionChecked(
			GET_FUNCTION_NAME_CHECKED(UMTFBuiltInServerOps, SpawnActor));
		FStructOnScope Frame(Function);
		void* const Parms = Frame.GetStructMemory();
		FClassProperty* const ClassProperty =
			CastFieldChecked<FClassProperty>(Function->FindPropertyByName(FName("ActorClass")));
		ClassProperty->SetObjectPropertyValue_InContainer(Parms, AActor::StaticClass());
		FStructProperty* const TransformProperty =
			CastFieldChecked<FStructProperty>(Function->FindPropertyByName(FName("Transform")));
		*TransformProperty->ContainerPtrToValuePtr<FTransform>(Parms) = FTransform::Identity;
		Ops->ProcessEvent(Function, Parms);

		return *Function->GetReturnProperty()->ContainerPtrToValuePtr<FActorHandle>(Parms);
	}

	bool DestroyActorThroughReflection(UMTFBuiltInServerOps* Ops, const FActorHandle& Handle)
	{
		UFunction* const Function = Ops->FindFunctionChecked(
			GET_FUNCTION_NAME_CHECKED(UMTFBuiltInServerOps, DestroyActor));
		FStructOnScope Frame(Function);
		void* const Parms = Frame.GetStructMemory();
		FStructProperty* const HandleProperty =
			CastFieldChecked<FStructProperty>(Function->FindPropertyByName(FName("Handle")));
		*HandleProperty->ContainerPtrToValuePtr<FActorHandle>(Parms) = Handle;
		Ops->ProcessEvent(Function, Parms);
		const FBoolProperty* const ReturnProperty =
			CastFieldChecked<FBoolProperty>(Function->GetReturnProperty());

		return ReturnProperty->GetPropertyValue_InContainer(Parms);
	}

	bool IsActorConfirmedAbsent(UMTFBuiltInServerOps* Ops, const FActorHandle& Handle)
	{
		if (!Ops->IsProxyMode())
		{
			return !Ops->ActorExists(Handle);
		}

		bool bExists = false;
		const UE::MTF::FMTFOpArg Args[] = { { FName("Handle"), &Handle } };
		const bool bChecked = UE::MTF::DispatchServerOpRemote(
			Ops, FName("ActorExists"), Args, UE_ARRAY_COUNT(Args), &bExists);

		return bChecked && !bExists;
	}
}

void UMTFAcc_BuiltIn_SpawnCleanupSuite::DeclareTopology(FMTFEnvBuilder& Builder)
{
	Builder.RequireServer().WithMap(UE::MTF::E2E::GetFrameworkDefaultMap())
		.WithGameMode(UE::MTF::E2E::GetFrameworkDefaultGameMode());
}

bool UMTFAcc_BuiltIn_SpawnCleanupSuite::IsSetupTestSuiteComplete_Implementation()
{
	if (!Super::IsSetupTestSuiteComplete_Implementation())
	{
		return false;
	}

	UMTFEnv* const CurrentEnv = GetEnv();
	UMTFServerRole* const Server = CurrentEnv != nullptr ? CurrentEnv->GetServer() : nullptr;
	if (ShouldSkipTests() || Server == nullptr || !Server->IsReady())
	{
		return true;
	}

	if (!bActorsSpawned)
	{
		UMTFBuiltInServerOps* const Ops = Server->GetOps<UMTFBuiltInServerOps>();
		SurvivingActor = Ops->SpawnActor(AActor::StaticClass(), FTransform::Identity);
		DestroyedActor = Ops->SpawnActor(AActor::StaticClass(), FTransform::Identity);
		ReflectedSurvivingActor = SpawnActorThroughReflection(Ops);
		ReflectedDestroyedActor = SpawnActorThroughReflection(Ops);
		if (!SurvivingActor.IsValid() || !DestroyedActor.IsValid()
			|| !ReflectedSurvivingActor.IsValid() || !ReflectedDestroyedActor.IsValid()
			|| !Ops->DestroyActor(DestroyedActor)
			|| !DestroyActorThroughReflection(Ops, ReflectedDestroyedActor))
		{
			AddError(TEXT("Spawn cleanup fixture could not create and destroy its actors."));
		}

		bActorsSpawned = true;
	}

	return true;
}

void UMTFAcc_BuiltIn_SpawnCleanupSuite::TeardownTestSuite_Implementation()
{
	UMTFEnv* const CurrentEnv = GetEnv();
	UMTFServerRole* const Server = CurrentEnv != nullptr ? CurrentEnv->GetServer() : nullptr;
	if (Server != nullptr && Server->IsReady() && bActorsSpawned)
	{
		UMTFBuiltInServerOps* const Ops = Server->GetOps<UMTFBuiltInServerOps>();
		if (!IsActorConfirmedAbsent(Ops, SurvivingActor))
		{
			AddError(TEXT("Actor spawned during suite setup survived into the suite teardown override."));
			Ops->DestroyActor(SurvivingActor);
		}

		if (!IsActorConfirmedAbsent(Ops, ReflectedSurvivingActor))
		{
			AddError(TEXT("Actor spawned through reflection survived into the suite teardown override."));
			Ops->DestroyActor(ReflectedSurvivingActor);
		}

		if (!IsActorConfirmedAbsent(Ops, DestroyedActor)
			|| !IsActorConfirmedAbsent(Ops, ReflectedDestroyedActor)
			|| !Ops->DestroySpawnedActors())
		{
			AddError(TEXT("Spawn cleanup did not tolerate an already destroyed actor or repeated cleanup."));
		}
	}

	bActorsSpawned = false;
	Super::TeardownTestSuite_Implementation();
}

TSubclassOf<UModularTestSuite> UMTFAcc_BuiltIn_SpawnedActorsReleasedAtSuiteTeardown::GetTestSuite_Implementation() const
{
	return UMTFAcc_BuiltIn_SpawnCleanupSuite::StaticClass();
}

void UMTFAcc_BuiltIn_SpawnedActorsReleasedAtSuiteTeardown::RunTest_E2E_Implementation(
	UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFBuiltInServerOps* const Ops = RequireServerOps<UMTFBuiltInServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	UMTFAcc_BuiltIn_SpawnCleanupSuite* const Suite = Env->GetTypedOuter<UMTFAcc_BuiltIn_SpawnCleanupSuite>();
	TEST_REQUIRE_TRUE(TEXT("Fixture environment belongs to the spawn cleanup suite"), Suite != nullptr);
	TEST_REQUIRE_TRUE(TEXT("Direct suite setup actor remains alive"), Ops->ActorExists(Suite->SurvivingActor));
	TEST_REQUIRE_TRUE(TEXT("Reflected suite setup actor remains alive"),
		Ops->ActorExists(Suite->ReflectedSurvivingActor));
	TEST_ASSERT_FALSE(TEXT("Directly destroyed actor is absent"), Ops->ActorExists(Suite->DestroyedActor));
	TEST_ASSERT_FALSE(TEXT("Actor destroyed through reflection is absent"),
		Ops->ActorExists(Suite->ReflectedDestroyedActor));
	Server->ClearHandlers();
	UMTFBuiltInServerOps* const RetainedOps = Server->GetOps<UMTFBuiltInServerOps>();
	TEST_ASSERT_TRUE(TEXT("Spawn tracking survives the reset between tests"), RetainedOps == Ops);
	TEST_ASSERT_TRUE(TEXT("Direct suite setup actor survives the reset between tests"),
		RetainedOps->ActorExists(Suite->SurvivingActor));
	TEST_ASSERT_TRUE(TEXT("Reflected suite setup actor survives the reset between tests"),
		RetainedOps->ActorExists(Suite->ReflectedSurvivingActor));
}

void UMTFAcc_BuiltIn_WorldRefreshSuite::DeclareTopology(FMTFEnvBuilder& Builder)
{
	Builder.RequireServer().WithMap(UE::MTF::E2E::GetFrameworkDefaultMap())
		.WithGameMode(UE::MTF::E2E::GetFrameworkDefaultGameMode());
	Builder.RequireBackend(EMTFBackend::InProcess);
}

TSubclassOf<UModularTestSuite> UMTFAcc_BuiltIn_HandlerWorldRefreshedAfterLoadMap::GetTestSuite_Implementation() const
{
	return UMTFAcc_BuiltIn_WorldRefreshSuite::StaticClass();
}

void UMTFAcc_BuiltIn_HandlerWorldRefreshedAfterLoadMap::RunTest_E2E_Implementation(
	UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFBuiltInServerOps* const Ops = RequireServerOps<UMTFBuiltInServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	UMTFServerRole_InProcess* const InProcessServer = Cast<UMTFServerRole_InProcess>(Server);
	TEST_REQUIRE_TRUE(TEXT("Server uses the in-process backend"), InProcessServer != nullptr);
	const TWeakObjectPtr<UWorld> OriginalWorld(InProcessServer->GetHandlerWorld());
	TEST_REQUIRE_TRUE(TEXT("Original server world is valid"), OriginalWorld.IsValid());
#if WITH_EDITOR
	// Browse replaces GWorld, so restore the editor context when the test returns.
	FScopedConditionalWorldSwitcher WorldSwitcher(OriginalWorld.Get());
#endif
	const TSubclassOf<AGameModeBase> GameMode = UE::MTF::E2E::GetFrameworkDefaultGameMode();
	const FString TravelURL = FString::Printf(TEXT("%ls?listen?Game=%ls"),
		UE::MTF::E2E::GetFrameworkDefaultMap(), *GameMode->GetPathName());
	TEST_REQUIRE_TRUE(TEXT("LoadMap succeeds on the in-process server"), Ops->LoadMap(TravelURL));
	UWorld* const CurrentWorld = InProcessServer->GetHandlerWorld();
	TEST_REQUIRE_TRUE(TEXT("Current server world is valid"), IsValid(CurrentWorld));
	TEST_REQUIRE_TRUE(TEXT("LoadMap replaces the server world"),
		!OriginalWorld.HasSameIndexAndSerialNumber(TWeakObjectPtr<UWorld>(CurrentWorld)));

	UMTFBuiltInServerOps* const RetainedOps = Server->GetOps<UMTFBuiltInServerOps>();
	TEST_ASSERT_TRUE(TEXT("After GetOps: GetOps keeps the handler"), RetainedOps == Ops);
	const FActorHandle FetchActor = RetainedOps->SpawnActor(AActor::StaticClass(), FTransform::Identity);
	TEST_ASSERT_TRUE(TEXT("After GetOps: SpawnActor returns a valid handle"), FetchActor.IsValid());
	TEST_ASSERT_TRUE(TEXT("After GetOps: Actor resolves in the new world"),
		FetchActor.Resolve<AActor>(CurrentWorld) != nullptr);
	TEST_ASSERT_TRUE(TEXT("After GetOps: ActorExists finds the actor"), RetainedOps->ActorExists(FetchActor));
	TEST_ASSERT_TRUE(TEXT("After GetOps: DestroyActor succeeds"), RetainedOps->DestroyActor(FetchActor));

	// Reset now so the second map change starts from a refreshed handler even if the checks above failed.
	Server->ClearHandlers();
	const TWeakObjectPtr<UWorld> BeforeResetWorld(CurrentWorld);
	TEST_REQUIRE_TRUE(TEXT("After ClearHandlers: LoadMap succeeds"), RetainedOps->LoadMap(TravelURL));
	UWorld* const ResetWorld = InProcessServer->GetHandlerWorld();
	TEST_REQUIRE_TRUE(TEXT("After ClearHandlers: New server world is valid"), IsValid(ResetWorld));
	TEST_REQUIRE_TRUE(TEXT("After ClearHandlers: LoadMap replaces the world"),
		!BeforeResetWorld.HasSameIndexAndSerialNumber(TWeakObjectPtr<UWorld>(ResetWorld)));

	// Use the stored pointer: fetching again would refresh the world and hide a missing refresh in ClearHandlers.
	Server->ClearHandlers();
	const FActorHandle ResetActor = RetainedOps->SpawnActor(AActor::StaticClass(), FTransform::Identity);
	TEST_ASSERT_TRUE(TEXT("After ClearHandlers: SpawnActor returns a valid handle"), ResetActor.IsValid());
	TEST_ASSERT_TRUE(TEXT("After ClearHandlers: Actor resolves in the new world"),
		ResetActor.Resolve<AActor>(ResetWorld) != nullptr);
	TEST_ASSERT_TRUE(TEXT("After ClearHandlers: ActorExists finds the actor"),
		RetainedOps->ActorExists(ResetActor));
	TEST_ASSERT_TRUE(TEXT("After ClearHandlers: DestroyActor succeeds"), RetainedOps->DestroyActor(ResetActor));
}

void UMTFAcc_BuiltIn_SetActorLocation_RoundTrip::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFBuiltInServerOps* Ops = RequireServerOps<UMTFBuiltInServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	const FActorHandle Pawn = Ops->SpawnActor(ADefaultPawn::StaticClass(), FTransform(FVector(0.0f, 0.0f, 0.0f)));
	TEST_REQUIRE_TRUE(TEXT("Server spawned pawn"), Pawn.IsValid());

	const FVector NewLocation(123.0f, 456.0f, 789.0f);
	TEST_REQUIRE_TRUE(TEXT("SetActorLocation succeeded"), Ops->SetActorLocation(Pawn, NewLocation));

	const FVector ReadBack = Ops->GetActorLocation(Pawn);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("X round-trips"), ReadBack.X, NewLocation.X);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("Y round-trips"), ReadBack.Y, NewLocation.Y);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("Z round-trips"), ReadBack.Z, NewLocation.Z);

	TEST_ASSERT_TRUE(TEXT("DestroyActor cleanup"), Ops->DestroyActor(Pawn));
}

void UMTFAcc_BuiltIn_SetCVar_TypedRoundTrip::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFBuiltInServerOps* Ops = RequireServerOps<UMTFBuiltInServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	TEST_REQUIRE_TRUE(TEXT("SetCVarInt succeeded"), Ops->SetCVarInt(TEXT("MTF.Test.IntCVar"), 42));
	TEST_ASSERT_EQUAL_INT(TEXT("Int round-trips"), Ops->GetCVarInt(TEXT("MTF.Test.IntCVar")), 42);

	TEST_REQUIRE_TRUE(TEXT("SetCVarFloat succeeded"), Ops->SetCVarFloat(TEXT("MTF.Test.FloatCVar"), 3.5f));
	TEST_ASSERT_EQUAL_FLOAT(TEXT("Float round-trips"), Ops->GetCVarFloat(TEXT("MTF.Test.FloatCVar")), 3.5f);
}

void UMTFAcc_BuiltIn_FrameCounterAdvances::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFBuiltInServerOps* Ops = RequireServerOps<UMTFBuiltInServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	const int64 Before = Ops->GetWorldFrameCounter();

	const bool bAdvanced = Env->TickUntil(TEXT("frame counter advanced past starting frame"),
		[Ops, Before]() { return Ops->GetWorldFrameCounter() > Before; });
	TEST_ASSERT_TRUE(TEXT("Frame counter advanced past starting frame"), bAdvanced);
}

void UMTFAcc_BuiltIn_GetFirstPlayerController::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFBuiltInServerOps* Ops = RequireServerOps<UMTFBuiltInServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	const bool bReady = Env->TickUntil(TEXT("server has player controller for client"),
		[Ops]() { return Ops->GetFirstPlayerController().IsValid(); });
	TEST_REQUIRE_TRUE(TEXT("Server saw a PlayerController for the connected client"), bReady);

	const FActorHandle PC = Ops->GetFirstPlayerController();
	TEST_ASSERT_TRUE(TEXT("PC handle is valid"), PC.IsValid());
	TEST_ASSERT_TRUE(TEXT("PC ActorExists on server"), Ops->ActorExists(PC));
}

void UMTFAcc_BuiltIn_TeleportActor_RoundTrip::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFBuiltInServerOps* Ops = RequireServerOps<UMTFBuiltInServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	const FActorHandle Pawn = Ops->SpawnActor(ADefaultPawn::StaticClass(), FTransform(FVector(0.0f, 0.0f, 0.0f)));
	TEST_REQUIRE_TRUE(TEXT("Server spawned pawn"), Pawn.IsValid());

	const FVector TargetLocation(50.0f, -75.0f, 200.0f);
	const FRotator TargetRotation(0.0f, 90.0f, 0.0f);
	TEST_REQUIRE_TRUE(TEXT("TeleportActor succeeded"), Ops->TeleportActor(Pawn, TargetLocation, TargetRotation));

	const FVector ReadLocation = Ops->GetActorLocation(Pawn);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("Location X"), ReadLocation.X, TargetLocation.X);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("Location Y"), ReadLocation.Y, TargetLocation.Y);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("Location Z"), ReadLocation.Z, TargetLocation.Z);

	const FRotator ReadRotation = Ops->GetActorRotation(Pawn);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("Rotation Yaw"), ReadRotation.Yaw, TargetRotation.Yaw);

	TEST_ASSERT_TRUE(TEXT("DestroyActor cleanup"), Ops->DestroyActor(Pawn));
}

void UMTFAcc_BuiltIn_GetActorRotation_RoundTrip::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFBuiltInServerOps* Ops = RequireServerOps<UMTFBuiltInServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	const FRotator SpawnRotation(15.0f, 45.0f, 30.0f);
	const FActorHandle Pawn = Ops->SpawnActor(ADefaultPawn::StaticClass(), FTransform(SpawnRotation, FVector::ZeroVector));
	TEST_REQUIRE_TRUE(TEXT("Server spawned pawn"), Pawn.IsValid());

	const FRotator ReadRotation = Ops->GetActorRotation(Pawn);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("Pitch"), ReadRotation.Pitch, SpawnRotation.Pitch);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("Yaw"), ReadRotation.Yaw, SpawnRotation.Yaw);
	TEST_ASSERT_EQUAL_FLOAT(TEXT("Roll"), ReadRotation.Roll, SpawnRotation.Roll);

	TEST_ASSERT_TRUE(TEXT("DestroyActor cleanup"), Ops->DestroyActor(Pawn));
}

void UMTFAcc_BuiltIn_ObjectHandle_ClientResolve::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFBuiltInServerOps* ServerOps = RequireServerOps<UMTFBuiltInServerOps>(Server);
	UMTFBuiltInClientOps* ClientOps = RequireClientOps<UMTFBuiltInClientOps>(Client);
	if (HasFatalFailure())
	{
		return;
	}

	const FActorHandle Pawn = ServerOps->SpawnActor(ADefaultPawn::StaticClass(), FTransform(FVector(0.0f, 0.0f, 0.0f)));
	TEST_REQUIRE_TRUE(TEXT("Server spawned pawn"), Pawn.IsValid());

	const FMTFObjectHandle PawnAsObject = Server->RunInline(MTF_OP(TEXT("BuildObjectHandleFromActor")),
		[](UWorld* World, FActorHandle InHandle) -> FMTFObjectHandle
		{
			AActor* Actor = InHandle.Resolve<AActor>(World);
			return FMTFObjectHandle::FromObject(Actor, EMTFRoleMask::Server | EMTFRoleMask::Client);
		}, Pawn);
	TEST_REQUIRE_TRUE(TEXT("Server built object handle"), PawnAsObject.IsValid());

	const bool bReplicated = Env->TickUntil(TEXT("pawn replicated as object to client"),
		[ClientOps, &PawnAsObject]() { return ClientOps->HasReplicatedObject(PawnAsObject); });
	TEST_REQUIRE_TRUE(TEXT("Client saw pawn as object"), bReplicated);

	TEST_ASSERT_TRUE(TEXT("ObjectExists after replication"), ClientOps->ObjectExists(PawnAsObject));

	const FMTFObjectHandle Resolved = ClientOps->ResolveObject(PawnAsObject);
	TEST_ASSERT_TRUE(TEXT("ResolveObject returns valid handle"), Resolved.IsValid());

	TEST_REQUIRE_TRUE(TEXT("Server destroyed pawn"), ServerOps->DestroyActor(Pawn));

	const bool bGone = Env->TickUntil(TEXT("destroy replicated to client"),
		[ClientOps, &PawnAsObject]() { return !ClientOps->ObjectExists(PawnAsObject); });
	TEST_ASSERT_TRUE(TEXT("ObjectExists false after destroy replicates"), bGone);
}

void UMTFAcc_BuiltIn_RunInlineSpawn_ObjectHandle_Roundtrip::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFBuiltInClientOps* ClientOps = RequireClientOps<UMTFBuiltInClientOps>(Client);
	if (HasFatalFailure())
	{
		return;
	}

	const FMTFObjectHandle ServerPawn = Server->RunInline(MTF_OP(TEXT("SpawnPawnAsObjectHandle")),
		[](UWorld* World) -> FMTFObjectHandle
		{
			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

			AActor* Actor = World->SpawnActor(ADefaultPawn::StaticClass(), &FTransform::Identity, Params);
			return FMTFObjectHandle::FromObject(Actor, EMTFRoleMask::Server | EMTFRoleMask::Client);
		});
	TEST_REQUIRE_TRUE(TEXT("Server spawned pawn via RunInline"), ServerPawn.IsValid());

	const bool bReplicated = Env->TickUntil(TEXT("pawn replicated as object"),
		[ClientOps, &ServerPawn]() { return ClientOps->HasReplicatedObject(ServerPawn); });
	TEST_REQUIRE_TRUE(TEXT("Client saw pawn as object"), bReplicated);

	TEST_ASSERT_TRUE(TEXT("ObjectExists after replication"), ClientOps->ObjectExists(ServerPawn));

	const FMTFObjectHandle Resolved = ClientOps->ResolveObject(ServerPawn);
	TEST_ASSERT_TRUE(TEXT("ResolveObject returns valid handle"), Resolved.IsValid());

	const bool bDestroyed = Server->RunInline(MTF_OP(TEXT("DestroyPawnByObjectHandle")),
		[](UWorld* World, FMTFObjectHandle Handle) -> bool
		{
			AActor* Actor = Handle.Resolve<AActor>(World);
			return Actor != nullptr && World->DestroyActor(Actor);
		}, ServerPawn);
	TEST_REQUIRE_TRUE(TEXT("Server destroyed pawn via RunInline"), bDestroyed);

	const bool bGone = Env->TickUntil(TEXT("destroy replicated to client"),
		[ClientOps, &ServerPawn]() { return !ClientOps->ObjectExists(ServerPawn); });
	TEST_ASSERT_TRUE(TEXT("ObjectExists false after destroy replicates"), bGone);
}

void UMTFAcc_BuiltIn_SetActorObjectProperty_RoundTrip::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFBuiltInServerOps* Ops = RequireServerOps<UMTFBuiltInServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	const FActorHandle Target = Ops->SpawnActor(AMTFAcc_ObjectPropertyTarget::StaticClass(), FTransform::Identity);
	const FActorHandle Linked = Ops->SpawnActor(ADefaultPawn::StaticClass(), FTransform::Identity);
	TEST_REQUIRE_TRUE(TEXT("Target handle valid"), Target.IsValid());
	TEST_REQUIRE_TRUE(TEXT("Linked handle valid"), Linked.IsValid());

	const bool bWrote = Ops->SetActorObjectProperty(Target, TEXT("LinkedActor"), Linked);
	TEST_ASSERT_TRUE(TEXT("SetActorObjectProperty reports success"), bWrote);

	const FActorHandle ReadBack = Ops->GetActorObjectProperty(Target, TEXT("LinkedActor"));
	TEST_ASSERT_TRUE(TEXT("Read-back handle valid"), ReadBack.IsValid());
	TEST_ASSERT_TRUE(TEXT("Read-back resolves to the same actor that was written"), ReadBack.ServerActorPath == Linked.ServerActorPath);

	TEST_ASSERT_TRUE(TEXT("DestroyActor cleanup"), Ops->DestroyActor(Target));
	TEST_ASSERT_TRUE(TEXT("DestroyActor cleanup"), Ops->DestroyActor(Linked));
}

void UMTFAcc_BuiltIn_SetActorObjectProperty_UnknownProperty::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFBuiltInServerOps* Ops = RequireServerOps<UMTFBuiltInServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	const FActorHandle Target = Ops->SpawnActor(AMTFAcc_ObjectPropertyTarget::StaticClass(), FTransform::Identity);
	const FActorHandle Linked = Ops->SpawnActor(ADefaultPawn::StaticClass(), FTransform::Identity);
	TEST_REQUIRE_TRUE(TEXT("Target handle valid"), Target.IsValid());
	TEST_REQUIRE_TRUE(TEXT("Linked handle valid"), Linked.IsValid());

	const bool bWrote = Ops->SetActorObjectProperty(Target, TEXT("NoSuchProperty"), Linked);
	TEST_ASSERT_FALSE(TEXT("Unknown property name is rejected, not silently ignored"), bWrote);

	TEST_ASSERT_TRUE(TEXT("DestroyActor cleanup"), Ops->DestroyActor(Target));
	TEST_ASSERT_TRUE(TEXT("DestroyActor cleanup"), Ops->DestroyActor(Linked));
}

void UMTFAcc_BuiltIn_SetActorObjectProperty_UnresolvableValue::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFBuiltInServerOps* Ops = RequireServerOps<UMTFBuiltInServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	const FActorHandle Target = Ops->SpawnActor(AMTFAcc_ObjectPropertyTarget::StaticClass(), FTransform::Identity);
	TEST_REQUIRE_TRUE(TEXT("Target handle valid"), Target.IsValid());

	const FActorHandle Invalid;
	const bool bWrote = Ops->SetActorObjectProperty(Target, TEXT("LinkedActor"), Invalid);
	TEST_ASSERT_FALSE(TEXT("An unresolvable value handle is rejected, not written as null"), bWrote);

	TEST_ASSERT_TRUE(TEXT("DestroyActor cleanup"), Ops->DestroyActor(Target));
}

void UMTFAcc_BuiltIn_SetActorObjectProperty_MangledVerseName::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFBuiltInServerOps* Ops = RequireServerOps<UMTFBuiltInServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	const FActorHandle Target = Ops->SpawnActor(AMTFAcc_ObjectPropertyTarget::StaticClass(), FTransform::Identity);
	const FActorHandle Linked = Ops->SpawnActor(ADefaultPawn::StaticClass(), FTransform::Identity);
	TEST_REQUIRE_TRUE(TEXT("Target handle valid"), Target.IsValid());
	TEST_REQUIRE_TRUE(TEXT("Linked handle valid"), Linked.IsValid());

	const bool bWrote = Ops->SetActorObjectProperty(Target, TEXT("MangledStyleLinkedActor"), Linked);
	TEST_ASSERT_TRUE(TEXT("Lookup by the unmangled Verse source name succeeds against a CRC-mangled UPROPERTY"), bWrote);

	const FActorHandle ReadBack = Ops->GetActorObjectProperty(Target, TEXT("MangledStyleLinkedActor"));
	TEST_ASSERT_TRUE(TEXT("Read-back resolves to the same actor that was written"), ReadBack.ServerActorPath == Linked.ServerActorPath);

	TEST_ASSERT_TRUE(TEXT("DestroyActor cleanup"), Ops->DestroyActor(Target));
	TEST_ASSERT_TRUE(TEXT("DestroyActor cleanup"), Ops->DestroyActor(Linked));
}

void UMTFAcc_BuiltIn_SetActorAssetProperty_RoundTrip::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFBuiltInServerOps* Ops = RequireServerOps<UMTFBuiltInServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	const FActorHandle Target = Ops->SpawnActor(AMTFAcc_ObjectPropertyTarget::StaticClass(), FTransform::Identity);
	TEST_REQUIRE_TRUE(TEXT("Target handle valid"), Target.IsValid());

	const FSoftObjectPath LinkedAsset(GetMutableDefault<UMTFAcc_AssetPropertyValue>());
	const bool bWrote = Ops->SetActorAssetProperty(Target, TEXT("LinkedAsset"), LinkedAsset);
	TEST_ASSERT_TRUE(TEXT("SetActorAssetProperty reports success"), bWrote);

	const FSoftObjectPath ReadBack = Ops->GetActorAssetProperty(Target, TEXT("LinkedAsset"));
	TEST_ASSERT_TRUE(TEXT("Read-back path matches the asset that was written"), ReadBack == LinkedAsset);

	TEST_ASSERT_TRUE(TEXT("DestroyActor cleanup"), Ops->DestroyActor(Target));
}

void UMTFAcc_BuiltIn_SetActorAssetProperty_UnknownProperty::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFBuiltInServerOps* Ops = RequireServerOps<UMTFBuiltInServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	const FActorHandle Target = Ops->SpawnActor(AMTFAcc_ObjectPropertyTarget::StaticClass(), FTransform::Identity);
	TEST_REQUIRE_TRUE(TEXT("Target handle valid"), Target.IsValid());

	const FSoftObjectPath LinkedAsset(GetMutableDefault<UMTFAcc_AssetPropertyValue>());
	const bool bWrote = Ops->SetActorAssetProperty(Target, TEXT("NoSuchProperty"), LinkedAsset);
	TEST_ASSERT_FALSE(TEXT("Unknown property name is rejected, not silently ignored"), bWrote);

	TEST_ASSERT_TRUE(TEXT("DestroyActor cleanup"), Ops->DestroyActor(Target));
}

void UMTFAcc_BuiltIn_SetActorAssetProperty_UnresolvableValue::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFBuiltInServerOps* Ops = RequireServerOps<UMTFBuiltInServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	const FActorHandle Target = Ops->SpawnActor(AMTFAcc_ObjectPropertyTarget::StaticClass(), FTransform::Identity);
	TEST_REQUIRE_TRUE(TEXT("Target handle valid"), Target.IsValid());

	const FSoftObjectPath Unresolvable(TEXT("/Game/MTFAcc_NoSuchAsset.MTFAcc_NoSuchAsset"));
	const bool bWrote = Ops->SetActorAssetProperty(Target, TEXT("LinkedAsset"), Unresolvable);
	TEST_ASSERT_FALSE(TEXT("An unresolvable soft path is rejected, not written as null"), bWrote);

	TEST_ASSERT_TRUE(TEXT("DestroyActor cleanup"), Ops->DestroyActor(Target));
}
