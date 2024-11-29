// Copyright Epic Games, Inc. All Rights Reserved.


#include "LearningAgentsGym.h"
#include "LearningLog.h"
#include "LearningAgentsEntityInterface.h"
#include "LearningAgentsEntitiesManagerComponent.h"
#include "Kismet/KismetMathLibrary.h"

ALearningAgentsGymBase::ALearningAgentsGymBase()
{
	EntitiesManagerComponent = CreateDefaultSubobject<ULearningAgentsEntitiesManagerComponent>(TEXT("EntitiesManagerComponent"));

	PrimaryActorTick.bCanEverTick = false;
	PrimaryActorTick.bStartWithTickEnabled = false;
}

void ALearningAgentsGymBase::Initialize()
{
	if (!RandomStream.IsValid())
	{
		RandomStream = MakeShareable(new FRandomStream);
		RandomStream->Initialize(RandomSeed);
	}
	EntitiesManagerComponent->InitializeEntities();
}

void ALearningAgentsGymBase::Reset()
{
	EntitiesManagerComponent->ResetEntities();
}

void ALearningAgentsGymBase::GetRandomStream(FRandomStream& OutRandomStream) const
{
	OutRandomStream = *RandomStream;
}

TSharedPtr<FRandomStream> ALearningAgentsGymBase::GetRandomStream() const
{
	return RandomStream;
}

void ALearningAgentsGymBase::SetRandomStream(const TSharedPtr<FRandomStream>& InRandomStream)
{
	RandomStream = InRandomStream;
}

bool ALearningAgentsGymBase::IsMemberOfGym(TObjectPtr<AActor> Actor) const
{
	if (ILearningAgentsEntityTrainingInterface* EntityInterface = Cast<ILearningAgentsEntityTrainingInterface>(Actor))
	{
		return EntityInterface->GetGym() == this;
	}
	return false;
}
