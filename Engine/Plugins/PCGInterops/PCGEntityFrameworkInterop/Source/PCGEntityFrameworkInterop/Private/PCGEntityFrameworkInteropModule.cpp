// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGModule.h"

#include "Tag.h"
#include "VerseTagMarkupComponent.h"
#include "VerseTagTypeInfo.h"
#include "VerseTagTypeInfoContainer.h"
#include "GameFramework/Actor.h"
#include "Misc/Guid.h"
#include "Modules/ModuleManager.h"
#include "UObject/Class.h"

namespace PCGEntityFrameworkInterop
{
	constexpr FGuid PCGActorTagProvider_VerseMarkup(0x38DEB8AB, 0x73A84CD0, 0x9C7F7705, 0x02B61A13);

	void AppendVerseMarkupTags(const AActor& InActor, TArray<FName>& InOutTags)
	{
		TInlineComponentArray<UVerseTagMarkupComponent*> TagComponents;
		InActor.GetComponents(TagComponents);

		for (const UVerseTagMarkupComponent* TagComponent : TagComponents)
		{
			FVerseTagTypeInfoContainer VerseTags;
			TagComponent->GetTagTypeInfos(VerseTags);

			for (auto It = VerseTags.CreateTypeInfoIterator(); It; ++It)
			{
				if (It->IsValid())
				{
					// Preserve the authored tag name, including underscores and the _tag suffix.
					InOutTags.AddUnique(It->GetInternalType()->GetFName());
				}
			}
		}
	}
}

class FPCGEntityFrameworkInteropModule final : public IModuleInterface
{
public:
	//~ IModuleInterface implementation
	virtual void StartupModule() override
	{
		// We have to make sure PCG is loaded
		FModuleManager::Get().LoadModuleChecked(TEXT("PCG"));

		FPCGModule::GetMutableActorTagRegistry().RegisterActorTagProvider(PCGEntityFrameworkInterop::PCGActorTagProvider_VerseMarkup, FPCGAppendActorTags::CreateStatic(&PCGEntityFrameworkInterop::AppendVerseMarkupTags));
	}

	virtual void ShutdownModule() override
	{
		if (FPCGModule::IsPCGModuleLoaded())
		{
			FPCGModule::GetMutableActorTagRegistry().UnregisterActorTagProvider(PCGEntityFrameworkInterop::PCGActorTagProvider_VerseMarkup);
		}
	}
	//~ End IModuleInterface implementation
};

IMPLEMENT_MODULE(FPCGEntityFrameworkInteropModule, PCGEntityFrameworkInterop);
