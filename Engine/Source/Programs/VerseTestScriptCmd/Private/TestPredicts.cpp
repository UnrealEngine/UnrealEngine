// Copyright Epic Games, Inc. All Rights Reserved.

#include "TestPredicts.h"
#include "VerseTestScriptCmd.TestPredictsClientErrorReport.gen.ipp"
#include "VerseTestScriptCmd.TestPredictsManagedObjects.func_listener_test_class.gen.ipp"
#include "VerseTestScriptCmd.TestPredictsManagedObjects.gen.ipp"
#include "VerseTestScriptCmd.TestPredictsManagedObjects.managed_with_net_relevancy.gen.ipp"
#include "VerseTestScriptCmd.TestPredictsManagedObjects.managed_with_setobjectid.gen.ipp"
#include "VerseTestScriptCmd.TestPredictsManagedObjects.some_managed_class.gen.ipp"
#include "VerseTestScriptCmd.TestPredictsNativeEvent.some_class.gen.ipp"
#include "VerseTestScriptCmd.TestPredictsNativeStruct.native_predicts_struct.gen.ipp"
#include "VerseTestScriptCmd.TestPredictsNativeStruct.native_predicts_struct_holder.gen.ipp"
#include "VerseTestScriptCmd.TestPredictsPredictedBool.gen.ipp"
#include "VerseTestScriptCmd.TestPredictsPredictedBool.predicted_bool_test_class.gen.ipp"

#include "AutoRTFM.h"
#include "IVersePredictsModule.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/ObjectRedirector.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "VerseEvent.h"
#include "VersePredicts.h"
#include "VersePredictsTesting.h"
#include "VerseVM/VVMRuntimeError.h"

namespace verse {

static TMap<FVersePredictsNode, TWeakObjectPtr<managed_with_net_relevancy>> SomeManagedObjectWithNetRelevancy_Client;
static managed_with_net_relevancy* SomeManagedObjectWithNetRelevancy_Server;
static int32 NextRelevancyFollowerIndex{0};
static TMap<FVersePredictsNode, TMap<int32, TWeakObjectPtr<managed_with_net_relevancy>>> RelevancyFollowers_Client;

void managed_with_net_relevancy::Crash()
{
    UE_LOGF(LogTemp, Fatal, "managed_with_net_relevancy::Crash called - shouldn't get here");
}

void managed_with_net_relevancy::SetNetRelevantForClient(bool bRelevant, int64 ClientID)
{
    SetIrisScopeForClient(bRelevant, ClientID);
    NotifyIrisScopeChangedForClient(ClientID);
}

void managed_with_net_relevancy::SetIrisScopeForClient(bool bRelevant, int64 ClientID)
{
    FVersePredictsNode Node{int32(ClientID)};

    if (bRelevant)
    {
        RelevantForNode.Add(Node);
    }
    else
    {
        RelevantForNode.Remove(Node);
    }

    if (FollowerIndex != INDEX_NONE)
    {
        return;
    }

    if (bRelevant)
    {
        TWeakObjectPtr<managed_with_net_relevancy>& Entry = SomeManagedObjectWithNetRelevancy_Client.FindOrAdd(Node);
        if (!Entry.IsValid())
        {
            TGuardValue<int32> NodeIDGuard{Verse::Predicts::Testing::NodeID, Node.Value};
            managed_with_net_relevancy* Added = NewObject<managed_with_net_relevancy>();
            Added->RelevantForNode.Add(Node);
            Entry = Added;
        }
    }
    else
    {
        // when a managed object becomes irrelevant to some client, the client will deallocate
        // the object altogether; this can happen in any order and isn't necessarily in sync
        // with `<predicts>`.
        TWeakObjectPtr<managed_with_net_relevancy> Removed;
        if (SomeManagedObjectWithNetRelevancy_Client.RemoveAndCopyValue(Node, Removed) && Removed.IsValid())
        {
            Removed->MarkAsGarbage();
        }
    }
}

void managed_with_net_relevancy::NotifyIrisScopeChangedForClient(int64 ClientID)
{
    FVersePredictsNode Node{int32(ClientID)};
    VersePredicts().DebugNotifyIrisScopeChanged(this, Node, RelevantForNode.Contains(Node));
}

TOptional<FVerseValue> func_listener_test_class::FireSelfAt(int64 Index) const
{
    if (Index < 0 || Index >= int64(Fires.Num()))
    {
        return NullOpt;
    }
    UObject* Obj = Fires[int32(Index)].SelfObject.Get();
    if (!Obj)
    {
        return NullOpt;
    }
    return FVerseValue{TObjectPtr<UObject>{Obj}};
}

TOptional<int64> func_listener_test_class::FireFuncIDAt(int64 Index) const
{
    if (Index < 0 || Index >= int64(Fires.Num()))
    {
        return NullOpt;
    }
    return int64(Fires[int32(Index)].FuncCellID.Value);
}

void func_listener_test_class::StartListening()
{
    FClientOnPredictsFuncRegistered Delegate =
        FClientOnPredictsFuncRegistered::CreateWeakLambda(this, [this](const FPredictsFuncRegistration& Reg) {
            Fires.Add({Reg.FuncCellID, TWeakObjectPtr<UObject>{Reg.SelfObject}});
        });
    ListenerHandle = VersePredicts().ClientAddPredictsFuncRegistrationListener(Event.Get(), ::MoveTemp(Delegate));
}

void func_listener_test_class::StopListening()
{
    VersePredicts().ClientRemovePredictsFuncRegistrationListener(Event.Get(), ListenerHandle);
    ListenerHandle = {};
}

namespace TestPredictsManagedObjects {
static bool bClientPretendManagedObjectsHaventReplicatedYet;
static some_managed_class* SomeManagedObject;
static TArray<func_listener_test_class*> FuncListenerTestObjects_Server;
static TMap<FVersePredictsNode, TMap<int32, func_listener_test_class*>> FuncListenerTestObjects_Client;
void ClientCallPredictsReplicationRetryFunc() { VersePredicts().DebugCallPendingNextTickFunctions(); }

void ClientAssertNoStagedFields(bool bExpectPendingPayload)
{
    VersePredicts().DebugClientAssertNoStagedFields(FVersePredictsNode{Verse::Predicts::Testing::NodeID}, bExpectPendingPayload);
}

void ClientTestAsyncClassLoading()
{
    // The async loader defers requests in active transactions.
    AutoRTFM::OnCommit<AutoRTFM::EOpenBehavior::SameAsClosed>([]
    {
        IVersePredictsModule& Predicts = VersePredicts();
        UClass* Class = some_managed_class::StaticClass();
        const FString ClassPath{Class->GetPathName()};
        int32 PendingLoadCount = 0;
        checkf(!Predicts.DebugCallPendingNextTickFunctions(), TEXT("Unexpected initial payload retry"));
        checkf(Predicts.DebugClientTryLoadClass(ClassPath, &PendingLoadCount) == Class && PendingLoadCount == 0,
            TEXT("Initial class lookup failed; pending packages: %d"), PendingLoadCount);

        {
            Class->SetInternalFlags(EInternalObjectFlags_AsyncLoading);
            ON_SCOPE_EXIT
            {
                Class->ClearInternalFlags(EInternalObjectFlags_AsyncLoading);
            };

            for (int32 AttemptIndex = 0; AttemptIndex < 8; ++AttemptIndex)
            {
                checkf(!Predicts.DebugClientTryLoadClass(ClassPath, &PendingLoadCount) && PendingLoadCount == 1,
                    TEXT("Async class lookup attempt %d failed; pending packages: %d"), AttemptIndex, PendingLoadCount);
            }
        }

        checkf(Predicts.DebugClientTryLoadClass(ClassPath) == Class, TEXT("Loaded class lookup failed"));
        FlushAsyncLoading();
        checkf(Predicts.DebugClientTryLoadClass(ClassPath, &PendingLoadCount) == Class && PendingLoadCount == 0,
            TEXT("Class load completion failed; pending packages: %d"), PendingLoadCount);
        checkf(!Predicts.DebugCallPendingNextTickFunctions(), TEXT("Class load completion scheduled a payload retry"));

        Predicts.DebugClientCompleteClassPackageLoad(ClassPath);
        checkf(!Predicts.DebugCallPendingNextTickFunctions(), TEXT("Successful class load scheduled a payload retry"));

        UPackage* ReadinessPackage = CreatePackage(TEXT("/PredictsAsyncLoadTests/Readiness"));
        TStrongObjectPtr<UClass> ReadinessClass{NewObject<UClass>(ReadinessPackage,
            MakeUniqueObjectName(ReadinessPackage, UClass::StaticClass(), TEXT("ReadinessClass")))};
        TStrongObjectPtr<UObjectRedirector> ClassRedirector{NewObject<UObjectRedirector>(ReadinessPackage,
            MakeUniqueObjectName(ReadinessPackage, UObjectRedirector::StaticClass(), TEXT("ClassRedirector")))};
        ClassRedirector->DestinationObject = ReadinessClass.Get();

        const EObjectFlags PendingLoadFlags[]{RF_NeedLoad, RF_NeedPostLoad, RF_NeedPostLoadSubobjects, RF_WillBeLoaded};
        UObject* const LoadTargets[]{ReadinessClass.Get(), ClassRedirector.Get()};
        for (UObject* LoadTarget : LoadTargets)
        {
            const FString LoadTargetPath{LoadTarget->GetPathName()};
            for (EObjectFlags PendingLoadFlag : PendingLoadFlags)
            {
                LoadTarget->SetFlags(PendingLoadFlag);
                ON_SCOPE_EXIT
                {
                    LoadTarget->ClearFlags(PendingLoadFlag);
                };
                checkf(!Predicts.DebugClientTryLoadClass(LoadTargetPath, &PendingLoadCount) && PendingLoadCount == 1,
                    TEXT("Class lookup accepted pending load flags: %s (flags: 0x%x; pending packages: %d)"),
                    *LoadTargetPath, static_cast<uint32>(PendingLoadFlag), PendingLoadCount);
            }
            checkf(Predicts.DebugClientTryLoadClass(LoadTargetPath) == ReadinessClass.Get(),
                TEXT("Class lookup failed after clearing pending load flags: %s"), *LoadTargetPath);
        }
        FlushAsyncLoading();
        checkf(Predicts.DebugClientTryLoadClass(ClassPath, &PendingLoadCount) == Class && PendingLoadCount == 0,
            TEXT("Class readiness load requests did not complete; pending packages: %d"), PendingLoadCount);

        const FString MissingClassPath{TEXT("/PredictsAsyncLoadTests/MissingClass.MissingClass")};
        for (int32 AttemptIndex = 0; AttemptIndex < 8; ++AttemptIndex)
        {
            checkf(!Predicts.DebugClientTryLoadClass(MissingClassPath, &PendingLoadCount) && PendingLoadCount == 1,
                TEXT("Missing class lookup attempt %d failed; pending packages: %d"), AttemptIndex, PendingLoadCount);
        }

        FlushAsyncLoading();
        checkf(Predicts.DebugClientTryLoadClass(ClassPath, &PendingLoadCount) == Class && PendingLoadCount == 0,
            TEXT("Failed load completion failed; pending packages: %d"), PendingLoadCount);
        checkf(!Predicts.DebugCallPendingNextTickFunctions(), TEXT("Failed class load scheduled a payload retry"));
        checkf(!Predicts.DebugClientTryLoadClass(MissingClassPath, &PendingLoadCount) && PendingLoadCount == 1,
            TEXT("Failed load retry failed; pending packages: %d"), PendingLoadCount);

        // The synthetic payload needs both server and client in this process.
        if (!Verse::Predicts::Testing::IsFrankenClient())
        {
            Predicts.DebugNetModeOverrideServer();
            Setup();
            SomeManagedObject = NewObject<some_managed_class>();
            const FVersePredictsID ObjectID = Predicts.ServerRegisterObject(nullptr, SomeManagedObject);
            checkf(ObjectID.IsValid(), TEXT("Stale retry test object registration failed"));
            bClientPretendManagedObjectsHaventReplicatedYet = true;
            Predicts.DebugReplicateToClients();

            Predicts.DebugNetModeOverrideClient(1);
            bClientPretendManagedObjectsHaventReplicatedYet = false;
            Predicts.DebugClientMarkConnectionStale();
            checkf(Predicts.DebugCallPendingNextTickFunctions(), TEXT("Stale retry test did not schedule a retry"));
            checkf(!Predicts.DebugFindObjectWithID(ObjectID), TEXT("Stale connection resumed its queued payload"));
        }

        Predicts.ResetAllDataAndCallbacks();
        FlushAsyncLoading();
    });
}

static TWeakObjectPtr<UClass> PinTestClass;
static FString PinTestClassPath;

void ClientPinTestCreateClass()
{
    AutoRTFM::OnCommit<AutoRTFM::EOpenBehavior::SameAsClosed>([]
    {
        UPackage* Package = CreatePackage(TEXT("/PredictsClassPinTests/PinnedClass"));
        UClass* Class = NewObject<UClass>(Package, MakeUniqueObjectName(Package, UClass::StaticClass(), TEXT("PinnedClass")));
        PinTestClass = Class;
        PinTestClassPath = Class->GetPathName();
    });
}

void ClientPinTestResolveClass()
{
    AutoRTFM::OnCommit<AutoRTFM::EOpenBehavior::SameAsClosed>([]
    {
        checkf(VersePredicts().DebugClientTryLoadClass(PinTestClassPath) == PinTestClass.Get(),
            TEXT("Class lookup failed: %s"), *PinTestClassPath);
    });
}

void ClientPinTestCompleteClassLoad()
{
    AutoRTFM::OnCommit<AutoRTFM::EOpenBehavior::SameAsClosed>([]
    {
        VersePredicts().DebugClientCompleteClassPackageLoad(PinTestClassPath);
    });
}

bool ClientPinTestIsClassAlive()
{
    return PinTestClass.IsValid();
}

static const TCHAR* const PinTestMountRoot = TEXT("/PredictsClassPinTests/");

static FString PinTestContentPath()
{
    return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("PredictsClassPinTests/"));
}

void ClientPinTestMountContent()
{
    AutoRTFM::OnCommit<AutoRTFM::EOpenBehavior::SameAsClosed>([]
    {
        FPackageName::RegisterMountPoint(PinTestMountRoot, PinTestContentPath());
    });
}

void ClientPinTestDismountContent()
{
    AutoRTFM::OnCommit<AutoRTFM::EOpenBehavior::SameAsClosed>([]
    {
        FPackageName::UnRegisterMountPoint(PinTestMountRoot, PinTestContentPath());
    });
}

void Setup()
{
    bClientPretendManagedObjectsHaventReplicatedYet = false;
    SomeManagedObject = nullptr;
    SomeManagedObjectWithNetRelevancy_Client = {};
    SomeManagedObjectWithNetRelevancy_Server = nullptr;
    NextRelevancyFollowerIndex = 0;
    RelevancyFollowers_Client.Reset();
    FuncListenerTestObjects_Server = {};
    FuncListenerTestObjects_Client = {};

    IVersePredictsModule& Predicts = VersePredicts();
    Predicts.DebugIsObjectRelevantForClient = [](UObject* Source, FVersePredictsNode ClientNode) {
        const managed_with_net_relevancy* Managed = Cast<managed_with_net_relevancy>(Source);
        return Managed && Managed->RelevantForNode.Contains(ClientNode);
    };

    static const TCHAR* SomeManagedObjectID_1 = TEXT("some_managed_obj_1");
    Predicts.WithManagedObjectHandler(
        TEXT("TestPredictsManagedObjects_1"), [&](FVersePredictsManagedObjectHandler& Handler) {
            Handler.ServerClaimObject = [](UObject* Obj) -> bool { return !!Cast<some_managed_class>(Obj); };

            Handler.ServerGetObjectID = [](UObject* Obj, FVersePredictsManagedObjectServer& Info) {
                check(Obj == SomeManagedObject);
                FString ObjectID{SomeManagedObjectID_1};
                Info.ManagedID << ObjectID;
            };

            Handler.ClientFindObjectWithID = [&](FVersePredictsManagedObjectClient& Info) -> UObject* {
                if (bClientPretendManagedObjectsHaventReplicatedYet)
                {
                    return nullptr;
                }

                FString ManagedID;
                Info.ManagedID << ManagedID;
                if (ManagedID == SomeManagedObjectID_1)
                {
                    if (!SomeManagedObject->PredictsNode.IsValid())
                    {
                        SomeManagedObject->PredictsNode = Info.Node;
                    }
                    return SomeManagedObject;
                }

                return nullptr;
            };
        });

    static const TCHAR* SomeManagedObjectID_2 = TEXT("some_managed_obj_2");
    Predicts.WithManagedObjectHandler(
        TEXT("TestPredictsManagedObjects_2"), [&](FVersePredictsManagedObjectHandler& Handler) {
            Handler.ServerClaimObject = [](UObject* Obj) -> bool { return !!Cast<managed_with_setobjectid>(Obj); };

            Handler.ServerGetObjectID = [](UObject* Obj, FVersePredictsManagedObjectServer& Info) {
                auto* SomeManagedObj = Cast<managed_with_setobjectid>(Obj);
                check(SomeManagedObj);
                FString ObjectID{SomeManagedObjectID_2};
                Info.ManagedID << ObjectID;
            };

            Handler.ClientSetObjectID = [&](UObject* InObj, FVersePredictsManagedObjectClient& Info) {
                FString ManagedID;
                Info.ManagedID << ManagedID;

                ULANG_ENSURE(ManagedID == SomeManagedObjectID_2);
                managed_with_setobjectid* Obj = CastChecked<managed_with_setobjectid>(InObj);

                // by the time this native handler is invoked by predicts-core, the objects'
                // <predicts> fields must have been initialized
                if (ULANG_ENSURE(Obj->Event.Get().IsInitialized()))
                {
                    // the value of this field is returned by GetSecretInt() and is compared to 23
                    // in the unit test; this is how we actually make sure that `SetObjectID` (this
                    // function) was invoked at all
                    Obj->SecretInt = 23;
                }
            };
        });

    static const TCHAR* SomeManagedObjectID_3 = TEXT("some_managed_obj_3");
    Predicts.WithManagedObjectHandler(
        TEXT("TestPredictsManagedObjects_3"), [&](FVersePredictsManagedObjectHandler& Handler) {
            Handler.ServerClaimObject = [](UObject* Obj) -> bool { return !!Cast<managed_with_net_relevancy>(Obj); };

            Handler.ServerGetObjectID = [](UObject* Obj, FVersePredictsManagedObjectServer& Info) {
                FString ObjectID{SomeManagedObjectID_3};
                int32 FollowerIndex{CastChecked<managed_with_net_relevancy>(Obj)->FollowerIndex};
                Info.ManagedID << ObjectID << FollowerIndex;
            };

            Handler.ServerGetIrisRelevancyInfo = [](UObject* Obj) -> FIrisRelevancyInfo {
                const managed_with_net_relevancy* Managed{CastChecked<managed_with_net_relevancy>(Obj)};
                managed_with_net_relevancy* Source{Managed->RelevancySource.Get()};
                const managed_with_net_relevancy* RelevancyObject{Source ? Source : Managed};
                if (RelevancyObject->bIrisRelevancyPending)
                {
                    return {FIrisRelevancyInfo::EStatus::Pending, Source};
                }

                if (Managed->FollowerIndex != INDEX_NONE)
                {
                    return {FIrisRelevancyInfo::EStatus::Tracked, Source};
                }
                return {FIrisRelevancyInfo::EStatus::Tracked};
            };

            Handler.ClientFindObjectWithID = [&](FVersePredictsManagedObjectClient& Info) -> UObject* {
                if (bClientPretendManagedObjectsHaventReplicatedYet)
                {
                    return nullptr;
                }

                FString ManagedID;
                Info.ManagedID << ManagedID;
                if (ManagedID == SomeManagedObjectID_3)
                {
                    int32 FollowerIndex{INDEX_NONE};
                    Info.ManagedID << FollowerIndex;
                    if (FollowerIndex != INDEX_NONE)
                    {
                        TWeakObjectPtr<managed_with_net_relevancy>& Entry =
                            RelevancyFollowers_Client.FindOrAdd(Info.Node).FindOrAdd(FollowerIndex);
                        if (!Entry.IsValid())
                        {
                            TGuardValue<int32> NodeIDGuard{Verse::Predicts::Testing::NodeID, Info.Node.Value};
                            managed_with_net_relevancy* Follower = NewObject<managed_with_net_relevancy>();
                            Follower->FollowerIndex = FollowerIndex;
                            Entry = Follower;
                        }
                        return Entry.Get();
                    }
                    const TWeakObjectPtr<managed_with_net_relevancy>* Result =
                        SomeManagedObjectWithNetRelevancy_Client.Find(Info.Node);
                    return Result ? Result->Get() : nullptr;
                }

                return nullptr;
            };

            Handler.ClientIsObjectValid = [&](const UObject* Obj, FVersePredictsManagedObjectClient& Info) -> bool {
                auto* Managed = CastChecked<managed_with_net_relevancy>(Obj);
                if (Managed->FollowerIndex != INDEX_NONE)
                {
                    return VersePredicts().DebugClientIsObjectRelevant(Obj);
                }
                return Managed->RelevantForNode.Contains(Info.Node);
            };
        });

    Predicts.WithManagedObjectHandler(
        TEXT("TestPredictsManagedObjects_FuncListener"), [&](FVersePredictsManagedObjectHandler& Handler) {
            Handler.ServerClaimObject = [](UObject* Obj) -> bool { return !!Cast<func_listener_test_class>(Obj); };

            Handler.ServerGetObjectID = [](UObject* Obj, FVersePredictsManagedObjectServer& Info) {
                int32 Index = FuncListenerTestObjects_Server.Find(Cast<func_listener_test_class>(Obj));
                check(Index != INDEX_NONE);
                Info.ManagedID << Index;
            };

            Handler.ClientFindObjectWithID = [&](FVersePredictsManagedObjectClient& Info) -> UObject* {
                int32 Index{0};
                Info.ManagedID << Index;
                TMap<int32, func_listener_test_class*>& ClientMap = FuncListenerTestObjects_Client.FindOrAdd(Info.Node);
                func_listener_test_class*& Slot = ClientMap.FindOrAdd(Index);
                if (!Slot)
                {
                    TGuardValue NodeIDGuard{Verse::Predicts::Testing::NodeID, Info.Node.Value};
                    Slot = NewObject<func_listener_test_class>();
                }
                return Slot;
            };

            // StartListening must run post-field-apply so Event.Get() is the replicated shell.
            Handler.ClientSetObjectID = [](UObject* InObj, FVersePredictsManagedObjectClient& Info) {
                TGuardValue NodeIDGuard{Verse::Predicts::Testing::NodeID, Info.Node.Value};
                CastChecked<func_listener_test_class>(InObj)->StartListening();
            };
        });
}

TNonNullPtr<managed_with_net_relevancy> ServerMakeManagedObjectWithNetRelevancy()
{
    ULANG_ASSERT(!SomeManagedObjectWithNetRelevancy_Server);
    SomeManagedObjectWithNetRelevancy_Server = NewObject<managed_with_net_relevancy>();
    return SomeManagedObjectWithNetRelevancy_Server;
}

TNonNullPtr<managed_with_net_relevancy> ServerMakeRelevancyFollower(TNonNullPtr<managed_with_net_relevancy> Source)
{
    managed_with_net_relevancy* Follower = NewObject<managed_with_net_relevancy>();
    Follower->RelevancySource = Source.Get();
    Follower->FollowerIndex = NextRelevancyFollowerIndex++;
    return Follower;
}

int64 RelevancySourceCount() { return VersePredicts().DebugNumRelevancySources(); }

TNonNullPtr<some_managed_class> ServerMakeManagedObject()
{
    ULANG_ASSERT(!SomeManagedObject);
    SomeManagedObject = NewObject<some_managed_class>();
    return SomeManagedObject;
}

TNonNullPtr<func_listener_test_class> ServerMakeFuncListenerTestObject()
{
    func_listener_test_class* NewTestObject = NewObject<func_listener_test_class>();
    FuncListenerTestObjects_Server.Add(NewTestObject);
    return NewTestObject;
}

void ClientPretendManagedObjectsHaventReplicatedYet(bool Value)
{
    bClientPretendManagedObjectsHaventReplicatedYet = Value;
}

void ClientPretendManagedClassIsLoading(bool bLoading)
{
    AutoRTFM::Open([bLoading]
    {
        UClass* Class = some_managed_class::StaticClass();
        if (bLoading)
        {
            Class->SetInternalFlags(EInternalObjectFlags_AsyncLoading);
        }
        else
        {
            Class->ClearInternalFlags(EInternalObjectFlags_AsyncLoading);
        }
    });
}
}

namespace TestPredictsPredictedBool {
TNonNullPtr<predicted_bool_test_class> ServerMakePredictedBoolTestObject()
{
    return NewObject<predicted_bool_test_class>();
}
}

namespace TestPredictsClientErrorReport {
static TOptional<FVersePredictsClientRuntimeError> LastClientErrorReport;

void ResetClientErrorReport()
{
    UE_AUTORTFM_OPEN
    {
        [[maybe_unused]] static const FDelegateHandle ObserverHandle{
            IVersePredictsModule::ServerOnPredictsClientRuntimeErrorReport.AddLambda(
                [](const FVersePredictsClientRuntimeError& Report) { LastClientErrorReport = Report; })};
    };

    LastClientErrorReport.Reset();
}

TOptional<verse::string> GetClientErrorReportDiagnosticName()
{
    if (!LastClientErrorReport.IsSet())
    {
        return NullOpt;
    }

    return verse::string{FString{Verse::GetRuntimeDiagnosticInfo(LastClientErrorReport->Diagnostic).Name}};
}

TOptional<verse::string> GetClientErrorReportMessage()
{
    if (!LastClientErrorReport.IsSet())
    {
        return NullOpt;
    }

    return verse::string{FString{LastClientErrorReport->Message}};
}

TOptional<EVerseTrue> ClientErrorReportCallstackContains(const verse::string& Text)
{
    if (!LastClientErrorReport.IsSet())
    {
        return NullOpt;
    }

    return FString{LastClientErrorReport->Callstack}.Contains(UTF8_TO_TCHAR(*Text))
               ? TOptional<EVerseTrue>{EVerseTrue::Value}
               : NullOpt;
}
}
}
