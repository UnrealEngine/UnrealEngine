// Copyright Epic Games, Inc. All Rights Reserved.

#include "CadencePredictsVarsSubsystem.h"

#include "Cadence/CadenceSubsystem.h"
#include "CadencePredictsVarStateSource.h"
#include "CadenceSceneGraphMemory.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "IVersePredictsModule.h"
#include "UObject/Package.h"
#include "VerseVM/VVMVerseClass.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CadencePredictsVarsSubsystem)

DEFINE_LOG_CATEGORY_STATIC(LogCadencePredictsFields, Log, All);

namespace UE::CadenceSceneGraph::Private
{
	static bool GLogPredictsFieldsReceived = false;
	static FAutoConsoleVariableRef CVarLogPredictsFieldsReceived(
		TEXT("cadence.SceneGraph.LogPredictsFieldsReceived"),
		GLogPredictsFieldsReceived,
		TEXT("Log the server frame of every object's <predicts> fields a client receives, once per object per payload."));
}

bool UCadencePredictsVarsSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UCadencePredictsVarsSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	LLM_SCOPE_BYTAG(Cadence_SceneGraph);
	Super::Initialize(Collection);

	if (UCadenceStateCacheSubsystem* StateCache = Collection.InitializeDependency<UCadenceStateCacheSubsystem>())
	{
		StateCache->AddTrackingProvider(this);
		RegisteredWith = StateCache;
	}

	FieldsReceivedHandle = IVersePredictsModule::ClientOnFieldsReceived.AddUObject(this, &UCadencePredictsVarsSubsystem::OnPredictsFieldsReceived);
}

void UCadencePredictsVarsSubsystem::Deinitialize()
{
	IVersePredictsModule::ClientOnFieldsReceived.Remove(FieldsReceivedHandle);
	FieldsReceivedHandle.Reset();

	if (UCadenceStateCacheSubsystem* StateCache = RegisteredWith.Get())
	{
		StateCache->RemoveTrackingProvider(this);
	}
	RegisteredWith.Reset();
	KnownObjects.Reset();

	Super::Deinitialize();
}

void UCadencePredictsVarsSubsystem::GatherTracked_GameThread(UWorld& World, TArray<FCadenceTrackedCandidate>& OutCandidates)
{
	if (World.GetNetMode() != NM_Client)
	{
		return;
	}

	for (TMap<TObjectKey<UObject>, FKnownObject>::TIterator It = KnownObjects.CreateIterator(); It; ++It)
	{
		UObject* Object = It.Value().Object.Get();
		if (Object == nullptr)
		{
			It.RemoveCurrent();
			continue;
		}

		/** The object is its own correlation key: what Predicts writes received values into. */
		FCadenceTrackedCandidate& Candidate = OutCandidates.AddDefaulted_GetRef();
		Candidate.CorrelationObject = Object;
		Candidate.MakeSource = [this, Object, Key = It.Key()]() -> TSharedRef<ICadenceStateSource>
		{
			LLM_SCOPE_BYTAG(Cadence_SceneGraph);
			/** The cache makes sources right after gathering, while every gathered entry still exists. */
			FKnownObject& Known = KnownObjects.FindChecked(Key);
			const TSharedRef<FCadencePredictsVarStateSource> Source = MakeShared<FCadencePredictsVarStateSource>(*Object, Known.Vars);
			Known.Source = Source;
			return Source;
		};
	}
}

UCadencePredictsVarsSubsystem::FKnownObject* UCadencePredictsVarsSubsystem::FindOrAddKnownObject(UObject& Object)
{
	const TObjectKey<UObject> Key(&Object);
	if (FKnownObject* Existing = KnownObjects.Find(Key))
	{
		return Existing;
	}

	LLM_SCOPE_BYTAG(Cadence_SceneGraph);
	const UVerseClass* VerseClass = Cast<UVerseClass>(Object.GetClass());
	TArray<FProperty*> Vars = VerseClass ? UE::CadenceSceneGraph::GetCachedPredictsVars(*VerseClass) : TArray<FProperty*>();
	if (Vars.IsEmpty())
	{
		return nullptr;
	}

	return &KnownObjects.Add(Key, FKnownObject{&Object, MoveTemp(Vars)});
}

void UCadencePredictsVarsSubsystem::OnPredictsFieldsReceived(const UObject* WorldContext, UObject& Object, TArrayView<FPredictsReceivedField> Fields, uint64 ServerFrame)
{
	/** The delegate is shared by every world, and single-process PIE has a client connection per client world. */
	UWorld* World = GetWorld();
	if (WorldContext == nullptr || WorldContext->GetWorld() != World)
	{
		return;
	}

	const FKnownObject* Known = FindOrAddKnownObject(Object);
	if (ServerFrame == 0)
	{
		return;
	}

	const TSharedPtr<FCadencePredictsVarStateSource> Source = Known ? Known->Source.Pin() : nullptr;
	UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(World);

	/** The payload holds the state server frame ServerFrame starts from; the cache names the slot that is on this client. */
	uint64 LocalFrame = 0;
	const bool bMapped = StateCache != nullptr && StateCache->MapServerFrameToLocal(static_cast<int64>(ServerFrame), LocalFrame);
	UE_CLOGF(UE::CadenceSceneGraph::Private::GLogPredictsFieldsReceived, LogCadencePredictsFields, Log,
		"[%ls PIE%d] %ls: %d fields received, ServerFrame=%llu LocalFrame=%lld CurrentLocalFrame=%llu Tracked=%d",
		*World->GetName(), World->GetOutermost()->GetPIEInstanceID(), *Object.GetName(), Fields.Num(), ServerFrame, bMapped ? static_cast<int64>(LocalFrame) : static_cast<int64>(INDEX_NONE),
		UCadenceSubsystem::GetCadenceFrameNumber(World), Source.IsValid() ? 1 : 0);

	if (Source.IsValid() && bMapped)
	{
		/** The stamp follows the state: a payload the cache declines leaves the slot's earlier state with its own instant. */
		if (Source->ConsumeReceivedFields(*StateCache, LocalFrame, Fields))
		{
			StateCache->NoteAuthoritativeStamp(&Object, LocalFrame, static_cast<int64>(ServerFrame));
		}
	}
}
