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

	UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(&World);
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
			/** The cache makes sources right after gathering, while every gathered entry still exists; the source made at the first payload is the one it takes. */
			FKnownObject& Known = KnownObjects.FindChecked(Key);
			Known.bTracked = true;
			return Known.Source.ToSharedRef();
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

	/** Objects gone since the last gather are dropped as new ones arrive: Cadence inactive, nothing else sweeps them; a sweep every doubling keeps a burst of arrivals linear. */
	if (KnownObjects.Num() >= KnownObjectsPruneAt)
	{
		for (TMap<TObjectKey<UObject>, FKnownObject>::TIterator It = KnownObjects.CreateIterator(); It; ++It)
		{
			if (!It.Value().Object.IsValid())
			{
				It.RemoveCurrent();
			}
		}
		KnownObjectsPruneAt = FMath::Max(64, 2 * KnownObjects.Num());
	}
	FKnownObject& Known = KnownObjects.Add(Key, FKnownObject{&Object, MoveTemp(Vars)});
	Known.Source = MakeShared<FCadencePredictsVarStateSource>(Object, Known.Vars);
	return &Known;
}

void UCadencePredictsVarsSubsystem::OnPredictsFieldsReceived(const UObject* WorldContext, UObject& Object, TArrayView<FPredictsReceivedField> Fields, uint64 ServerFrame)
{
	/** The delegate is shared by every world, and single-process PIE has a client connection per client world. */
	UWorld* World = GetWorld();
	if (WorldContext == nullptr || WorldContext->GetWorld() != World)
	{
		return;
	}

	FKnownObject* Known = FindOrAddKnownObject(Object);
	if (ServerFrame == 0)
	{
		/** Unstamped, so it lands nowhere in the history; its values are still the server's newest, so the compares start from them. */
		if (Known != nullptr && Known->Source.IsValid())
		{
			Known->Source->NoteReceivedFieldsUntracked(Fields);
		}
		return;
	}

	UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(World);
	/** Every stamped payload moves the payload stream on, for a replicated transform waiting on the payload's copy of its write. */
	if (StateCache != nullptr)
	{
		StateCache->NotePayloadServerFrame(static_cast<int64>(ServerFrame));
	}
	/** An explicit registration takes an object from this provider's source without a word: the source stands down, and its bytes never reach the other source's slot, until a gather hands it over again. */
	if (Known != nullptr && Known->bTracked && StateCache != nullptr && !StateCache->IsTrackedBy(&Object, *Known->Source))
	{
		Known->bTracked = false;
	}
	const TSharedPtr<FCadencePredictsVarStateSource> Source = (Known != nullptr && Known->bTracked) ? Known->Source : nullptr;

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
		if (Source->ConsumeReceivedFields(*StateCache, LocalFrame, Fields, static_cast<int64>(ServerFrame)))
		{
			StateCache->NoteAuthoritativeStamp(&Object, LocalFrame, static_cast<int64>(ServerFrame));
		}
	}
	else if (Known != nullptr && Known->Source.IsValid())
	{
		/** Before the cache tracks the object, or before a frame maps, the stock write applies the values; the source still takes them as the server's, so a var the server never writes again is judged against them, not against a guess of the client's (SOL-10480). */
		Known->Source->NoteReceivedFieldsUntracked(Fields);
	}
}
