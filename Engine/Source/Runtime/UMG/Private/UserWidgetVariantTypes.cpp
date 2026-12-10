// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Blueprint/UserWidgetVariantTypes.h"

#include "Blueprint/UserWidget.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Misc/Crc.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UserWidgetVariantTypes)

namespace UE::UMG::Variants::Private
{
	static thread_local FUserWidgetVariantContext GCurrentContext;
	static thread_local uint32 GCurrentHash = 0;
	static thread_local int32 GActiveDepth = 0;
}

uint32 FUserWidgetVariantContext::ComputeHash() const
{
	uint32 Hash = 0;

	if (const UScriptStruct* ScriptStruct = Payload.GetScriptStruct())
	{
		Hash = HashCombineFast(Hash, GetTypeHash(FName(ScriptStruct->GetFName())));
		if (const uint8* Memory = Payload.GetMemory())
		{
			const int32 Size = ScriptStruct->GetStructureSize();
			if (Size > 0)
			{
				Hash = HashCombineFast(Hash, FCrc::MemCrc32(Memory, Size));
			}
		}
	}

	if (UUserWidget* Outer = OuterWidget.Get())
	{
		Hash = HashCombineFast(Hash, GetTypeHash(Outer->GetClass()));
	}

	return Hash;
}

uint32 FUserWidgetVariantContext::EmptyHash()
{
	static const uint32 CachedEmptyHash = FUserWidgetVariantContext{}.ComputeHash();
	return CachedEmptyHash;
}

FScopedUserWidgetVariantContext::FScopedUserWidgetVariantContext(FUserWidgetVariantContext NewContext)
	: PreviousContext(UE::UMG::Variants::Private::GCurrentContext)
	, PreviousHash(UE::UMG::Variants::Private::GCurrentHash)
	, bWasActive(UE::UMG::Variants::Private::GActiveDepth > 0)
{
#if DO_CHECK
	CheckThread();
#endif

	if (bWasActive)
	{
		if (!NewContext.OuterWidget.IsValid())
		{
			NewContext.OuterWidget = PreviousContext.OuterWidget;
		}
		if (!NewContext.World.IsValid())
		{
			NewContext.World = PreviousContext.World;
		}
		if (!NewContext.LocalPlayer.IsValid())
		{
			NewContext.LocalPlayer = PreviousContext.LocalPlayer;
		}
	}

	UE::UMG::Variants::Private::GCurrentContext = MoveTemp(NewContext);
	UE::UMG::Variants::Private::GCurrentHash = UE::UMG::Variants::Private::GCurrentContext.ComputeHash();
	++UE::UMG::Variants::Private::GActiveDepth;
}

FScopedUserWidgetVariantContext::~FScopedUserWidgetVariantContext()
{
#if DO_CHECK
	CheckThread();
#endif
	check(UE::UMG::Variants::Private::GActiveDepth > 0);
	--UE::UMG::Variants::Private::GActiveDepth;
	UE::UMG::Variants::Private::GCurrentContext = MoveTemp(PreviousContext);
	UE::UMG::Variants::Private::GCurrentHash = PreviousHash;
}

const FUserWidgetVariantContext& FScopedUserWidgetVariantContext::GetCurrent()
{
#if DO_CHECK
	CheckThread();
#endif
	return UE::UMG::Variants::Private::GCurrentContext;
}

uint32 FScopedUserWidgetVariantContext::GetCurrentHash()
{
#if DO_CHECK
	CheckThread();
#endif
	return UE::UMG::Variants::Private::GCurrentHash;
}

bool FScopedUserWidgetVariantContext::HasActive()
{
	return UE::UMG::Variants::Private::GActiveDepth > 0;
}

#if DO_CHECK
void FScopedUserWidgetVariantContext::CheckThread()
{
	checkf(IsInGameThread(), TEXT("FScopedUserWidgetVariantContext is game-thread only."));
}
#endif
