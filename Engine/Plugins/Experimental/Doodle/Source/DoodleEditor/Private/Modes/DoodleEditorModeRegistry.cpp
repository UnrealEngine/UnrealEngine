// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modes/DoodleEditorModeRegistry.h"
#include "Algo/Find.h"
#include "Algo/IndexOf.h"
#include "Misc/LazySingleton.h"

namespace UE::Doodle
{

FModeRegistry& FModeRegistry::Get()
{
	return TLazySingleton<FModeRegistry>::Get();
}

FModeRegistry* FModeRegistry::GetPtr()
{
	return TLazySingleton<FModeRegistry>::TryGet();
}

void FModeRegistry::TearDown()
{
	TLazySingleton<FModeRegistry>::TearDown();
}

TMulticastDelegate<void(FName)>::RegistrationType& FModeRegistry::OnModeUnregistered()
{
	return OnModeUnregisteredDelegate;
}

TArray<FName> FModeRegistry::GetSupportedModeNames(const IEditorContext& InContext) const
{
	TArray<FName> ModeNames;
	ModeNames.Reserve(ModeEntries.Num());

	for (const FModeEntry& ModeEntry : ModeEntries)
	{
		if (ModeEntry.Supports(InContext))
		{
			ModeNames.Add(ModeEntry.ModeName);
		}
	}

	return ModeNames;
}

TOptional<FModeMetadata> FModeRegistry::GetModeMetadata(FName InModeName) const
{
	if (const FModeEntry* const ModeEntry = Algo::FindBy(ModeEntries, InModeName, &FModeEntry::ModeName))
	{
		return ModeEntry->GetMetadata();
	}
	return {};
}

TSharedPtr<FMode> FModeRegistry::CreateMode(FName InModeName, const IEditorContext& InContext) const
{
	const FModeEntry* const ModeEntry = Algo::FindBy(ModeEntries, InModeName, &FModeEntry::ModeName);
	if (ModeEntry && ModeEntry->Supports(InContext))
	{
		return ModeEntry->CreateMode();
	}
	return nullptr;
}

void FModeRegistry::RegisterModeImpl(FModeEntry InModeEntry)
{
	if (Algo::FindBy(ModeEntries, InModeEntry.ModeName, &FModeEntry::ModeName))
	{
		ensureMsgf(false, TEXT("Doodle editor mode '%s' is already registered"), *InModeEntry.ModeName.ToString());
		UnregisterModeImpl(InModeEntry.ModeName);
	}
	ModeEntries.Add(MoveTemp(InModeEntry));
}

void FModeRegistry::UnregisterModeImpl(FName InModeName)
{
	const int32 Index = Algo::IndexOfBy(ModeEntries, InModeName, &FModeEntry::ModeName);
	if (Index != INDEX_NONE)
	{
		ModeEntries.RemoveAt(Index);
		OnModeUnregisteredDelegate.Broadcast(InModeName);
	}
}

} // UE::Doodle
