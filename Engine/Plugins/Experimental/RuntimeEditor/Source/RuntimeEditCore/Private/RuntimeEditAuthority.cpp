// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RuntimeEditCore/RuntimeEditAuthority.h"

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "Engine/World.h"
#include "Features/IModularFeatures.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AssertionMacros.h"
#include "RuntimeEditCoreLog.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace UE::RuntimeEdit
{
	const FName IAuthorityProvider::ModularFeatureName("RuntimeEditAuthorityProvider");

	FAuthorityProviderRegistration::FAuthorityProviderRegistration(IAuthorityProvider& InProvider)
		: Provider(InProvider)
	{
		check(IsInGameThread());
		IModularFeatures::Get().RegisterModularFeature(IAuthorityProvider::ModularFeatureName, &Provider);
	}

	FAuthorityProviderRegistration::~FAuthorityProviderRegistration()
	{
		check(IsInGameThread());
		IModularFeatures::Get().UnregisterModularFeature(IAuthorityProvider::ModularFeatureName, &Provider);
	}

	void IAuthority::CheckBatch(const FRuntimeEditBatch& Batch, const FRuntimeEditRequester& Requester, TArray<FRuntimeEditRefusal>& OutRefusals) const
	{
		OutRefusals.Add(MakeRefusal(Reasons::Unavailable, TEXT("Changes cannot be checked here before they are made.")));
	}

	namespace Private
	{
		static void CheckBatchLimits(const FRuntimeEditBatch& Batch, TArray<FRuntimeEditRefusal>& OutRefusals)
		{
			if (Batch.Edits.IsEmpty())
			{
				OutRefusals.Add(MakeRefusal(Reasons::EmptyBatch, TEXT("There is nothing to change.")));
				return;
			}

			if (Batch.Edits.Num() > MaxEditsPerBatch)
			{
				OutRefusals.Add(MakeRefusal(Reasons::BatchTooLarge, FString::Printf(TEXT("One request can make at most %d changes."), MaxEditsPerBatch)));
			}

			TSet<FGuid> EditIds;
			EditIds.Reserve(Batch.Edits.Num());
			for (const FRuntimeEdit& Edit : Batch.Edits)
			{
				bool bAlreadyInSet = false;
				EditIds.Add(Edit.EditId, &bAlreadyInSet);
				if (bAlreadyInSet)
				{
					OutRefusals.Add(MakeRefusal(Reasons::DuplicateEditId, TEXT("Two changes in the request share one id.")));
					break;
				}
			}

			int64 TargetCount = 0;
			for (const FRuntimeEdit& Edit : Batch.Edits)
			{
				TargetCount += Edit.Targets.Num();
			}
			if (TargetCount > MaxTargetsPerBatch)
			{
				OutRefusals.Add(MakeRefusal(Reasons::BatchTooLarge, FString::Printf(TEXT("One request can name at most %d objects."), MaxTargetsPerBatch)));
			}
		}

		static void CheckRequesterPresent(const UWorld& World, const FRuntimeEditRequester& Requester, TArray<FRuntimeEditRefusal>& OutRefusals)
		{
			if (Requester.PlayerController.IsExplicitlyNull())
			{
				if (Requester.Origin == ERuntimeEditOrigin::PlayerConnection)
				{
					OutRefusals.Add(MakeRefusal(Reasons::NoRequester, TEXT("The player who asked is no longer here.")));
				}
				return;
			}

			if (Requester.Origin == ERuntimeEditOrigin::System)
			{
				OutRefusals.Add(MakeRefusal(Reasons::UnsupportedOrigin, TEXT("A change the game makes on its own cannot name a player.")));
				return;
			}

			const APlayerController* PlayerController = Requester.PlayerController.Get();
			if (!PlayerController || PlayerController->IsActorBeingDestroyed() || PlayerController->GetWorld() != &World)
			{
				OutRefusals.Add(MakeRefusal(Reasons::NoRequester, TEXT("The player who asked is no longer here.")));
			}
		}

		static void CheckSubmission(const UWorld& World, const FRuntimeEditBatch& Batch, const FRuntimeEditRequester& Requester, TArray<FRuntimeEditRefusal>& OutRefusals)
		{
			if (Requester.Origin == ERuntimeEditOrigin::Unset)
			{
				OutRefusals.Add(MakeRefusal(Reasons::UnsetOrigin, TEXT("The edit does not say how it was requested.")));
			}
			CheckRequesterPresent(World, Requester, OutRefusals);
			CheckBatchLimits(Batch, OutRefusals);
		}

		static FString DescribeRequester(const FRuntimeEditRequester& Requester)
		{
			TArray<FString> Names;
			if (const APlayerController* PlayerController = Requester.PlayerController.Get())
			{
				Names.Add(PlayerController->GetName());
			}
			if (!Requester.AccountableId.IsEmpty())
			{
				Names.Add(Requester.AccountableId);
			}

			const TCHAR* ByAI = Requester.bRequestedByAI ? TEXT(", by AI") : TEXT("");
			if (Names.IsEmpty())
			{
				return FString::Printf(TEXT("an unnamed requester (%s%s)"), LexToString(Requester.Origin), ByAI);
			}
			return FString::Printf(TEXT("'%s' (%s%s)"), *FString::Join(Names, TEXT("', '")), LexToString(Requester.Origin), ByAI);
		}

		/** Result's refusals as DescribeRefusals gives them, the first few only, so that a batch of many targets logs one short line. */
		static FString DescribeRefusalsForLog(const FRuntimeEditResult& Result)
		{
			constexpr int32 MaxLoggedRefusals = 16;
			if (Result.Refusals.Num() <= MaxLoggedRefusals)
			{
				return Result.DescribeRefusals();
			}

			FRuntimeEditResult FirstRefusals;
			FirstRefusals.Refusals.Append(Result.Refusals.GetData(), MaxLoggedRefusals);
			return FString::Printf(TEXT("%s; and %d more"), *FirstRefusals.DescribeRefusals(), Result.Refusals.Num() - MaxLoggedRefusals);
		}

		static void LogCompleted(const FRuntimeEditRequester& Requester, const FRuntimeEditResult& Result)
		{
			if (Result.IsRefused())
			{
				UE_LOGF(LogRuntimeEdit, Log, "Batch %ls from %ls refused: %ls", *Result.BatchId.ToString(), *DescribeRequester(Requester), *DescribeRefusalsForLog(Result));
			}
			else
			{
				UE_LOGF(LogRuntimeEdit, Verbose, "Batch %ls from %ls applied %d edit(s).", *Result.BatchId.ToString(), *DescribeRequester(Requester), Result.Outcomes.Num());
			}
		}
	}

	IAuthority* FindAuthority(UWorld& World)
	{
		if (!ensureMsgf(IsInGameThread(), TEXT("Edit authorities are found on the game thread only.")))
		{
			return nullptr;
		}

		TArray<IAuthorityProvider*> Providers;
		{
			IModularFeatures::FScopedLockModularFeatureList LockFeatureList;
			Providers = IModularFeatures::Get().GetModularFeatureImplementations<IAuthorityProvider>(IAuthorityProvider::ModularFeatureName);
		}

		for (IAuthorityProvider* Provider : Providers)
		{
			if (IAuthority* Authority = Provider->FindAuthority(World))
			{
				return Authority;
			}
		}
		return nullptr;
	}

	FOnBatchCompleted& OnBatchCompleted()
	{
		static FOnBatchCompleted BatchCompleted;
		return BatchCompleted;
	}

	TSharedRef<FResultFuture> Submit(UWorld& World, FRuntimeEditBatch Batch, FRuntimeEditRequester Requester)
	{
		Batch.AssignMissingIds();
		const FGuid BatchId = Batch.BatchId;

		if (!ensureMsgf(IsInGameThread(), TEXT("Edit batches are submitted on the game thread only.")))
		{
			UE_LOGF(LogRuntimeEdit, Error, "Batch %ls was submitted off the game thread; it is refused.", *BatchId.ToString());
			return FResultFuture::MakeRefused(BatchId, Reasons::WrongThread, TEXT("The edit was requested from the wrong thread."));
		}

		UE_CLOGF(Requester.Origin == ERuntimeEditOrigin::Unset, LogRuntimeEdit, Error, "Batch %ls names no requester origin; it is refused.", *BatchId.ToString());
		TArray<FRuntimeEditRefusal> Refusals;
		Private::CheckSubmission(World, Batch, Requester, Refusals);

		TSharedPtr<FResultFuture> SubmittedFuture;
		if (!Refusals.IsEmpty())
		{
			SubmittedFuture = FResultFuture::MakeRefused(BatchId, MoveTemp(Refusals));
		}
		else if (IAuthority* Authority = FindAuthority(World))
		{
			SubmittedFuture = Authority->SubmitBatch(MoveTemp(Batch), Requester);
		}
		else
		{
			UE_LOGF(LogRuntimeEdit, Verbose, "No edit authority runs world '%ls'; batch %ls is refused.", *World.GetName(), *BatchId.ToString());
			SubmittedFuture = FResultFuture::MakeRefused(BatchId, Reasons::NoAuthority, TEXT("Nothing can apply edits in this world."));
		}

		const TSharedRef<FResultFuture> Future = SubmittedFuture.ToSharedRef();

		Future->OnCompleted([WeakWorld = TWeakObjectPtr<UWorld>(&World), Requester = MoveTemp(Requester)](const FRuntimeEditResult& Result)
		{
			Private::LogCompleted(Requester, Result);
			if (UWorld* CompletedWorld = WeakWorld.Get())
			{
				OnBatchCompleted().Broadcast(*CompletedWorld, Requester, Result);
			}
		});
		return Future;
	}

	FRuntimeEditResult Check(UWorld& World, FRuntimeEditBatch Batch, const FRuntimeEditRequester& Requester)
	{
		Batch.AssignMissingIds();

		FRuntimeEditResult Result;
		Result.BatchId = Batch.BatchId;
		Result.Status = ERuntimeEditStatus::Refused;

		if (!ensureMsgf(IsInGameThread(), TEXT("Edit batches are checked on the game thread only.")))
		{
			Result.Refusals.Add(MakeRefusal(Reasons::WrongThread, TEXT("The edit was checked from the wrong thread.")));
			return Result;
		}

		Private::CheckSubmission(World, Batch, Requester, Result.Refusals);
		if (Result.Refusals.IsEmpty())
		{
			if (const IAuthority* Authority = FindAuthority(World))
			{
				Authority->CheckBatch(Batch, Requester, Result.Refusals);
			}
			else
			{
				Result.Refusals.Add(MakeRefusal(Reasons::NoAuthority, TEXT("Nothing can apply edits in this world.")));
			}
		}

		if (Result.Refusals.IsEmpty())
		{
			Result.Status = ERuntimeEditStatus::Accepted;
		}
		else
		{
			UE_LOGF(LogRuntimeEdit, Verbose, "Batch %ls from %ls would be refused: %ls", *Result.BatchId.ToString(), *Private::DescribeRequester(Requester), *Private::DescribeRefusalsForLog(Result));
		}
		return Result;
	}
}
