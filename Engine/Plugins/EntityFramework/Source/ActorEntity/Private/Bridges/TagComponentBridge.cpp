// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TagComponentBridge.h"

#include "Entity.h"
#include "GameFramework/Actor.h"
#include "TagComponent.h"
#include "TagComponentLogging.h"
#include "VerseTagMarkupComponent.h"
#include "VerseTagTypeInfoContainer.h"

void FTagComponentBridge::Initialize(TNotNull<UObject*> InObject, TNotNull<verse::entity*> InEntity)
{
	FActorEntityBridge::Initialize(InObject, InEntity);

	Actor = Cast<AActor>(InObject);
	verse::tag_component* VerseTagComponent = InEntity->GetOrCreateComponentByType<verse::tag_component>();
	UVerseTagMarkupComponent* TagMarkupComponent = Actor.IsValid() ? Actor->GetComponentByClass<UVerseTagMarkupComponent>() : nullptr;
	if (TagMarkupComponent && VerseTagComponent)
	{
		FVerseTagTypeInfoContainer TypeInfos;
		TagMarkupComponent->GetTagTypeInfos(TypeInfos);
		VerseTagComponent->AddTags(TypeInfos);
		TagMarkupComponent->Unregister();
	}

	TagComponent = VerseTagComponent;
}