// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Features/IModularFeatures.h"
#include "IModularTestResolver.h"
#include "Internationalization/Internationalization.h"
#include "Misc/AsyncTaskNotification.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

namespace UE::MTF::Private
{

template <typename HandleType>
struct TResolverWaterfallState
{
	TArray<IModularTestResolver*> Resolvers;
	int32 CurrentIndex = 0;
	TArray<FModularTestUnresolvedPluginRef> PendingInputs;
	TArray<TModularTestResolutionResult<HandleType>> AllResults;
	TFunction<void(IModularTestResolver*, TConstArrayView<FModularTestUnresolvedPluginRef>, TFunction<void(TArray<TModularTestResolutionResult<HandleType>>)>)> InvokeResolver;
	TFunction<void(TArray<TModularTestResolutionResult<HandleType>>)> OnComplete;
	TFunction<bool()> IsCancelled;
	TUniquePtr<FAsyncTaskNotification> Notification;
};

template <typename HandleType>
void AdvanceResolverWaterfall(TSharedRef<TResolverWaterfallState<HandleType>> State)
{
	if (State->IsCancelled && State->IsCancelled())
	{
		if (State->Notification)
		{
			State->Notification->SetProgressText(NSLOCTEXT("ModularTestFramework", "ResolverWaterfall.Canceled", "Canceled"));
			State->Notification->SetComplete(false);
		}
		State->OnComplete(MoveTemp(State->AllResults));
		return;
	}

	if (State->CurrentIndex >= State->Resolvers.Num() || State->PendingInputs.IsEmpty())
	{
		if (State->Notification)
		{
			State->Notification->SetProgressText(FText::Format(NSLOCTEXT("ModularTestFramework", "ResolverWaterfall.Complete", "{0} {0}|plural(one=module,other=modules) resolved"), State->AllResults.Num()));
			State->Notification->SetComplete(true);
		}
		State->OnComplete(MoveTemp(State->AllResults));
		return;
	}

	if (State->Notification)
	{
		State->Notification->SetProgressText(FText::Format(NSLOCTEXT("ModularTestFramework", "ResolverWaterfall.PendingModules", "{0} {0}|plural(one=module,other=modules) resolved, {1} pending..."), State->AllResults.Num(), State->PendingInputs.Num()));
	}

	IModularTestResolver* Resolver = State->Resolvers[State->CurrentIndex];
	State->InvokeResolver(Resolver, State->PendingInputs,
		[State](TArray<TModularTestResolutionResult<HandleType>> Results) mutable
		{
			for (TModularTestResolutionResult<HandleType>& Result : Results)
			{
				State->PendingInputs.RemoveSwap(Result.UnresolvedName);
				State->AllResults.Add(MoveTemp(Result));
			}
			State->CurrentIndex++;
			AdvanceResolverWaterfall<HandleType>(State);
		});
}

template <typename HandleType>
void RunResolverWaterfall(
	const FText& WaterfallTitle,
	TArray<FModularTestUnresolvedPluginRef> PendingInputs,
	TFunction<void(IModularTestResolver*, TConstArrayView<FModularTestUnresolvedPluginRef>, TFunction<void(TArray<TModularTestResolutionResult<HandleType>>)>)> InvokeResolver,
	TFunction<void(TArray<TModularTestResolutionResult<HandleType>>)> OnComplete,
	TFunction<bool()> IsCancelled = {})
{
	TArray<IModularTestResolver*> Resolvers = IModularFeatures::Get().GetModularFeatureImplementations<IModularTestResolver>(IModularTestResolver::FeatureName);
	Resolvers.RemoveAll([](const IModularTestResolver* Resolver) { return !Resolver->IsEnabled(); });
	Resolvers.Sort([](const IModularTestResolver& A, const IModularTestResolver& B) { return A.GetPriority() > B.GetPriority(); });

	TSharedRef<TResolverWaterfallState<HandleType>> State = MakeShared<TResolverWaterfallState<HandleType>>();
	State->Resolvers = MoveTemp(Resolvers);
	State->PendingInputs = MoveTemp(PendingInputs);
	State->InvokeResolver = MoveTemp(InvokeResolver);
	State->OnComplete = MoveTemp(OnComplete);
	State->IsCancelled = MoveTemp(IsCancelled);

	if (!WaterfallTitle.IsEmpty())
	{
		FAsyncTaskNotificationConfig NotificationConfig;
		NotificationConfig.TitleText = WaterfallTitle;
		NotificationConfig.bKeepOpenOnFailure = true;
		State->Notification = MakeUnique<FAsyncTaskNotification>(NotificationConfig);
	}

	AdvanceResolverWaterfall<HandleType>(State);
}

} // namespace UE::MTF::Private
