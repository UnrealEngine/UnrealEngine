// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Features/IModularFeatures.h"
#include "IModularTestResolver.h"
#include "Templates/SharedPointer.h"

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
};

template <typename HandleType>
void AdvanceResolverWaterfall(TSharedRef<TResolverWaterfallState<HandleType>> State)
{
	if (State->IsCancelled && State->IsCancelled())
	{
		State->OnComplete(MoveTemp(State->AllResults));
		return;
	}

	if (State->CurrentIndex >= State->Resolvers.Num() || State->PendingInputs.IsEmpty())
	{
		State->OnComplete(MoveTemp(State->AllResults));
		return;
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

	AdvanceResolverWaterfall<HandleType>(State);
}

} // namespace UE::MTF::Private
