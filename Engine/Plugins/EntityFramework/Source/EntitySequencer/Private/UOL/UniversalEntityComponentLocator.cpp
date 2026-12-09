// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UniversalEntityComponentLocator.h"
#include "Component.h"
#include "Entity.h"
#include "EntitySequencer.h"
#include "EntityProxyActor.h"
#include "UniversalObjectLocatorFragmentTypeHandle.h"
#include "UniversalObjectLocatorStringParams.h"
#include "UniversalObjectLocatorResolveParams.h"
#include "UniversalObjectLocatorInitializeParams.h"
#include "UniversalObjectLocatorInitializeResult.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UniversalEntityComponentLocator)

namespace UE::MovieScene
{
	ENTITYSEQUENCER_API extern bool (*GIsEntitySequencerAccessible)();
}

UE::UniversalObjectLocator::TFragmentTypeHandle<FUniversalEntityComponentLocator> FUniversalEntityComponentLocator::FragmentType;

UE::UniversalObjectLocator::FResolveResult FUniversalEntityComponentLocator::Resolve(const UE::UniversalObjectLocator::FResolveParams& Params) const
{
	using namespace UE::UniversalObjectLocator;

	if (UE::MovieScene::GIsEntitySequencerAccessible && UE::MovieScene::GIsEntitySequencerAccessible() == false)
	{
		return FResolveResultData();
	}

	if (ComponentType == nullptr)
	{
		return FResolveResult();
	}

	verse::entity* Entity = Cast<verse::entity>(const_cast<UObject*>(Params.Context));
	if (!Entity)
	{
		return FResolveResult();
	}

	verse::component* Component = Entity->GetComponentByType(TSubclassOf<verse::component>(ComponentType.Get()));
	return FResolveResultData(Component);
}

UE::UniversalObjectLocator::FInitializeResult FUniversalEntityComponentLocator::Initialize(const UE::UniversalObjectLocator::FInitializeParams& InitializeParams)
{
	using namespace UE::UniversalObjectLocator;

	if (UE::MovieScene::GIsEntitySequencerAccessible && UE::MovieScene::GIsEntitySequencerAccessible() == false)
	{
		return FInitializeResult::Failure();
	}

	const verse::component*           Component      = Cast<const verse::component>(InitializeParams.Object);
	const UEntityProxyActorComponent* ProxyComponent = Cast<const UEntityProxyActorComponent>(InitializeParams.Object);

	if (ProxyComponent)
	{
		Component = Cast<const verse::component>(ProxyComponent->EntityComponent);
	}

	if (!Component)
	{
		return FInitializeResult::Failure();
	}

	if (verse::entity* Entity = Component->GetEntity())
	{
		ComponentType = Component->GetClass();
		return FInitializeResult::Relative(Entity);
	}

	return FInitializeResult::Failure();
}

void FUniversalEntityComponentLocator::ToString(FStringBuilderBase& OutStringBuilder) const
{
	FSoftObjectPath(ComponentType).AppendString(OutStringBuilder);
}

UE::UniversalObjectLocator::FParseStringResult FUniversalEntityComponentLocator::TryParseString(FStringView InString, const UE::UniversalObjectLocator::FParseStringParams& Params)
{
	using namespace UE::UniversalObjectLocator;

	if (UE::MovieScene::GIsEntitySequencerAccessible && UE::MovieScene::GIsEntitySequencerAccessible() == false)
	{
		FText ErrorText = NSLOCTEXT("EntitySequencer", "UnprivilegedComponentUOLAccess", "The current user does not have the appropriate privilates to use Scene Graph Entity locators.");
		UE_LOGF(LogEntitySequencer, Error, "%ls", *ErrorText.ToString());
		return UE::UniversalObjectLocator::FParseStringResult().Failure(ErrorText);
	}

	if (InString.Len() == 0)
	{
		ComponentType = nullptr;
		return FParseStringResult().Success(0);
	}
	if (InString.Compare(TEXT("none"), ESearchCase::IgnoreCase) == 0)
	{
		ComponentType = nullptr;
		return FParseStringResult().Success(4);
	}
	FSoftObjectPath Path;
	Path.SetPath(InString);

	ComponentType = TSoftClassPtr<UObject>(Path).Get();
	return FParseStringResult().Success(InString.Len());
}

uint32 FUniversalEntityComponentLocator::ComputePriority(const UObject* Object, const UObject* Context)
{
	if (UE::MovieScene::GIsEntitySequencerAccessible && UE::MovieScene::GIsEntitySequencerAccessible() == false)
	{
		return 0;
	}

	if (Object && (Object->IsA<verse::component>() || Object->IsA<UEntityProxyActorComponent>()))
	{
		return 10000;
	}
	return 0;
}

void FUniversalEntityComponentLocator::PostSerialize(const FArchive& Ar)
{
	if (Ar.IsLoading() && UE::MovieScene::GIsEntitySequencerAccessible && UE::MovieScene::GIsEntitySequencerAccessible() == false)
	{
		UE_LOGF(LogEntitySequencer, Error, "Unable to serialize Scene Graph Component UOL Fragment without the necessary privilages.");
		*this = FUniversalEntityComponentLocator();
	}
}
