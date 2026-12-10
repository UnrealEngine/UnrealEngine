// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimParityComponent.h"

#include "AnimParityAnimBPAdapter.h"
#include "AnimParityLog.h"
#include "AnimParitySystemAdapter.h"
#include "AnimParityTrace.h"
#include "AnimParityUAFAdapter.h"
#include "Animation/AnimInstance.h"
#include "Component/AnimNextComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimParityComponent)

namespace
{
	// A Baseline anim class swapped in at setup starts evaluating on the next frame.
	constexpr int32 WarmupFrames = 1;

	// Deferred setup and teardown run on the core ticker, after the world tick.
	constexpr float NextCoreTickSeconds = 0.0f;
}

UAnimParityComponent::UAnimParityComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;

	// Late in the frame so both meshes report their final LOD for the frame marker.
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

USkeletalMeshComponent* UAnimParityComponent::GetBaselineMesh() const
{
	return ResolvedBaselineMesh;
}

USkeletalMeshComponent* UAnimParityComponent::GetShadowMesh() const
{
	return ShadowMesh;
}

bool UAnimParityComponent::IsComparing() const
{
	return bComparing;
}

bool UAnimParityComponent::IsStartPending() const
{
	return PendingStartHandle.IsValid();
}

void UAnimParityComponent::SetShadowVisible(bool bVisible)
{
	bShadowVisible = bVisible;
	if (ShadowMesh)
	{
		ShadowMesh->SetVisibility(bVisible);
	}
}

void UAnimParityComponent::BeginPlay()
{
	Super::BeginPlay();

	// The comparison is read through the trace, so builds that compile tracing out leave the shadow and Candidate off.
	if (!ANIMPARITY_TRACE_ENABLED || (GetNetMode() == NM_DedicatedServer && !bRunOnDedicatedServer))
	{
		return;
	}

	// Mesh settings the owner changes in its own BeginPlay, such as turning animation off, apply at the end of the frame.
	const AActor* const Owner = GetOwner();
	const bool bOwnerBeginningPlay = Owner && Owner->IsActorBeginningPlay();
	const UWorld* const World = GetWorld();
	if (bOwnerBeginningPlay || (World && World->bInTick))
	{
		DeferStart(bOwnerBeginningPlay);
		return;
	}

	StartComparison();
}

void UAnimParityComponent::DeferStart(bool bWaitForNextFrame)
{
	const uint64 StartAfterFrame = bWaitForNextFrame ? GFrameCounter : GFrameCounter - 1;
	auto StartWhenReady = [WeakThis = TWeakObjectPtr<UAnimParityComponent>(this), StartAfterFrame](float InDeltaTime) -> bool
	{
		if (GFrameCounter <= StartAfterFrame)
		{
			return true;
		}
		if (UAnimParityComponent* const Component = WeakThis.Get())
		{
			Component->PendingStartHandle.Reset();
			if (Component->HasBegunPlay())
			{
				Component->StartComparison();
			}
		}
		return false;
	};
	PendingStartHandle = FTSTicker::GetCoreTicker().AddTicker(TEXT("AnimParityStart"), NextCoreTickSeconds, MoveTemp(StartWhenReady));
}

void UAnimParityComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (PendingStartHandle.IsValid())
	{
		FTSTicker::RemoveTicker(PendingStartHandle);
		PendingStartHandle.Reset();
	}

	// The owner mesh and the shadow leave with the world or the actor, so only a component removed mid-play tears down.
	const AActor* const Owner = GetOwner();
	const bool bOwnerOutlivesComponent = EndPlayReason != EEndPlayReason::Quit
		&& EndPlayReason != EEndPlayReason::EndPlayInEditor
		&& EndPlayReason != EEndPlayReason::LevelTransition
		&& Owner
		&& !Owner->IsActorBeingDestroyed();
	StopComparison(bOwnerOutlivesComponent);

	Super::EndPlay(EndPlayReason);
}

void UAnimParityComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	if (!bComparing)
	{
		return;
	}

	if (!IsValid(ResolvedBaselineMesh) || !IsValid(ShadowMesh))
	{
		StopComparison(true);
		return;
	}

	SyncShadowMesh();
	TraceFrame();
}

void UAnimParityComponent::StartComparison()
{
	USkeletalMeshComponent* const OwnerMesh = ResolveBaselineMesh();
	if (OwnerMesh == nullptr)
	{
		UE_LOGF(LogAnimParity, Warning, "%ls found no skeletal mesh to compare on.", *GetPathName());
		return;
	}

	if (Candidate == nullptr)
	{
		UE_LOGF(LogAnimParity, Warning, "%ls has no Candidate system.", *GetPathName());
		return;
	}

	ResolvedBaselineMesh = OwnerMesh;
	ShadowMesh = CreateShadowMesh(*OwnerMesh);

	// A UAF Candidate takes over the owner's UAF components before the Baseline claims the owner mesh. Setting up
	// before the shadow registers applies settings such as turning its animation off straight away.
	FAnimParitySetupContext CandidateContext;
	CandidateContext.Mesh = ShadowMesh;
	CandidateContext.OwnerMesh = OwnerMesh;
	CandidateContext.Role = EAnimParityMeshRole::Shadow;
	const bool bCandidateStarted = Candidate->Setup(CandidateContext);
	RegisterShadowMesh(*OwnerMesh);

	// The shadow creates its anim instance when it registers, and refuses a class whose skeleton does not match.
	if (!bCandidateStarted || Candidate->GetInstance() == nullptr)
	{
		UE_LOGF(LogAnimParity, Warning, "%ls could not start the Candidate system.", *GetPathName());
		StopComparison(true);
		return;
	}

	ActiveBaseline = Baseline ? Baseline.Get() : DetectBaselineAdapter(*OwnerMesh);
	FAnimParitySetupContext BaselineContext;
	BaselineContext.Mesh = OwnerMesh;
	BaselineContext.OwnerMesh = OwnerMesh;
	BaselineContext.Role = EAnimParityMeshRole::Owner;
	if (ActiveBaseline == nullptr || !ActiveBaseline->Setup(BaselineContext))
	{
		UE_LOGF(LogAnimParity, Warning, "%ls could not start the Baseline system.", *GetPathName());
		StopComparison(true);
		return;
	}

	WarnIfOwnerMeshHasTwoSystems();

	bComparing = true;
	WarmupFramesRemaining = WarmupFrames;
}

void UAnimParityComponent::StopComparison(bool bTearDown)
{
	if (bTearDown)
	{
		TArray<TStrongObjectPtr<UAnimParitySystemAdapter>> AdaptersToTearDown;
		AdaptersToTearDown.Emplace(ActiveBaseline);
		AdaptersToTearDown.Emplace(Candidate);
		const TWeakObjectPtr<USkeletalMeshComponent> WeakShadow = ShadowMesh;
		auto TearDown = [Adapters = MoveTemp(AdaptersToTearDown), WeakShadow](float InDeltaTime) -> bool
		{
			for (const TStrongObjectPtr<UAnimParitySystemAdapter>& Adapter : Adapters)
			{
				if (Adapter)
				{
					Adapter->Teardown();
				}
			}
			if (USkeletalMeshComponent* const Shadow = WeakShadow.Get())
			{
				Shadow->DestroyComponent();
			}
			return false;
		};

		// UAF evaluates on worker threads during the world tick, so a teardown from inside it waits for the core ticker.
		const UWorld* const World = GetWorld();
		if (World && World->bInTick)
		{
			FTSTicker::GetCoreTicker().AddTicker(TEXT("AnimParityTeardown"), NextCoreTickSeconds, MoveTemp(TearDown));
		}
		else
		{
			TearDown(0.0f);
		}
	}

	ActiveBaseline = nullptr;
	ShadowMesh = nullptr;
	ResolvedBaselineMesh = nullptr;
	bComparing = false;
}

USkeletalMeshComponent* UAnimParityComponent::ResolveBaselineMesh() const
{
	AActor* const Owner = GetOwner();
	if (Owner == nullptr)
	{
		return nullptr;
	}

	if (USkeletalMeshComponent* const Referenced = Cast<USkeletalMeshComponent>(BaselineMesh.GetComponent(Owner)))
	{
		return Referenced;
	}

	if (const ACharacter* const Character = Cast<ACharacter>(Owner))
	{
		if (USkeletalMeshComponent* const CharacterMesh = Character->GetMesh())
		{
			return CharacterMesh;
		}
	}

	return Owner->FindComponentByClass<USkeletalMeshComponent>();
}

USkeletalMeshComponent* UAnimParityComponent::CreateShadowMesh(USkeletalMeshComponent& InOwnerMesh)
{
	AActor* const Owner = GetOwner();
	static const FName ShadowBaseName("AnimParityShadow");
	const FName ShadowName = MakeUniqueObjectName(Owner, USkeletalMeshComponent::StaticClass(), ShadowBaseName);
	USkeletalMeshComponent* const Shadow = NewObject<USkeletalMeshComponent>(Owner, ShadowName, RF_Transient);

	Shadow->SetSkeletalMeshAsset(InOwnerMesh.GetSkeletalMeshAsset());

	// Keeps the hidden shadow evaluating every frame.
	Shadow->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	Shadow->bEnableUpdateRateOptimizations = false;
	Shadow->SetVisibility(bShadowVisible);
	Shadow->SetCastShadow(false);
	Shadow->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Shadow->SetGenerateOverlapEvents(false);
	Shadow->SetCanEverAffectNavigation(false);
	Shadow->SetTickGroup(InOwnerMesh.PrimaryComponentTick.TickGroup);

	Shadow->SetupAttachment(&InOwnerMesh);

	return Shadow;
}

void UAnimParityComponent::RegisterShadowMesh(USkeletalMeshComponent& InOwnerMesh)
{
	ShadowMesh->RegisterComponent();

	// The shadow evaluates on the same schedule as the owner mesh, so both sides see the same movement state.
	for (FTickPrerequisite& Prerequisite : InOwnerMesh.PrimaryComponentTick.GetPrerequisites())
	{
		UObject* const PrerequisiteObject = Prerequisite.PrerequisiteObject.Get();
		FTickFunction* const PrerequisiteTick = Prerequisite.Get();
		if (PrerequisiteObject && PrerequisiteTick)
		{
			ShadowMesh->PrimaryComponentTick.AddPrerequisite(PrerequisiteObject, *PrerequisiteTick);
		}
	}
}

UAnimParitySystemAdapter* UAnimParityComponent::DetectBaselineAdapter(USkeletalMeshComponent& InOwnerMesh)
{
	if (InOwnerMesh.bEnableAnimation && InOwnerMesh.GetAnimInstance())
	{
		return NewObject<UAnimParityAnimBPAdapter>(this, NAME_None, RF_Transient);
	}

	AActor* const Owner = GetOwner();
	TInlineComponentArray<UUAFComponent*> OwnerComponents(Owner);
	for (const UUAFComponent* const Component : OwnerComponents)
	{
		if (Component->IsActive() && Component->GetOutputSkeletalMeshComponent() == &InOwnerMesh)
		{
			return NewObject<UAnimParityUAFAdapter>(this, NAME_None, RF_Transient);
		}
	}

	return nullptr;
}

void UAnimParityComponent::WarnIfOwnerMeshHasTwoSystems() const
{
	if (!ResolvedBaselineMesh->bEnableAnimation)
	{
		return;
	}

	TInlineComponentArray<UUAFComponent*> OwnerComponents(GetOwner());
	for (const UUAFComponent* const Component : OwnerComponents)
	{
		if (Component->IsActive() && Component->GetOutputSkeletalMeshComponent() == ResolvedBaselineMesh)
		{
			UE_LOGF(LogAnimParity, Warning, "%ls still writes to %ls, which now runs an anim instance. Use Candidate=UAF to move it to the shadow.",
				*Component->GetPathName(), *ResolvedBaselineMesh->GetPathName());
		}
	}
}

void UAnimParityComponent::SyncShadowMesh()
{
	// Cosmetic and loadout changes can swap the owner's mesh asset after the comparison started.
	USkeletalMesh* const OwnerMeshAsset = ResolvedBaselineMesh->GetSkeletalMeshAsset();
	if (ShadowMesh->GetSkeletalMeshAsset() != OwnerMeshAsset)
	{
		ShadowMesh->SetSkeletalMeshAsset(OwnerMeshAsset);
	}

	// UAF systems evaluate meshes that were rendered recently, so the shadow takes the owner mesh's last render time.
	ShadowMesh->SetLastRenderTime(ResolvedBaselineMesh->GetLastRenderTime());

	// Gameplay that propagates visibility or sets up leader poses across the actor's meshes can reach the shadow.
	if (ShadowMesh->GetVisibleFlag() != bShadowVisible)
	{
		ShadowMesh->SetVisibility(bShadowVisible);
	}
	if (ShadowMesh->LeaderPoseComponent.IsValid())
	{
		UE_LOGF(LogAnimParity, Warning, "%ls was made a leader pose follower; clearing it so the Candidate keeps its own pose.", *ShadowMesh->GetPathName());
		ShadowMesh->SetLeaderPoseComponent(nullptr);
	}
}

void UAnimParityComponent::TraceFrame()
{
#if ANIMPARITY_TRACE_ENABLED
	if (!UE::AnimParity::IsTraceChannelEnabled())
	{
		return;
	}

	const UObject* const CurrentBaselineInstance = ActiveBaseline->GetInstance();
	const UObject* const CurrentCandidateInstance = Candidate->GetInstance();
	if (CurrentBaselineInstance == nullptr || CurrentCandidateInstance == nullptr)
	{
		return;
	}

	if (BaselineInstance.Get() != CurrentBaselineInstance || CandidateInstance.Get() != CurrentCandidateInstance)
	{
		BaselineInstance = CurrentBaselineInstance;
		CandidateInstance = CurrentCandidateInstance;
		WarmupFramesRemaining = WarmupFrames;
	}

	if (WarmupFramesRemaining > 0)
	{
		--WarmupFramesRemaining;
		return;
	}

	UE::AnimParity::TraceFrameMarker(*this, *ResolvedBaselineMesh, *ShadowMesh);
#endif
}
