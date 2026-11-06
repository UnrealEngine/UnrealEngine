// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tests/FakeVersePathRegistry.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "IVerseAccessSpecifierProvider.h"
#include "Misc/AssertionMacros.h"

namespace UE::Editor::DataStorage::VersePathSync::Tests
{
	bool FFakeVersePathRegistry::TryGetPathData(FPathHandle Handle, FPathData& OutPathData) const
	{
		const FString* Path = HandleToPath.Find(Handle);
		if (!Path)
		{
			return false;
		}
		OutPathData = MakePathData(Entries.FindChecked(*Path));
		return true;
	}

	void FFakeVersePathRegistry::ForEachPath(TFunctionRef<void(FPathHandle, const FPathData&)> Visitor) const
	{
		for (const TPair<FString, FEntry>& Pair : Entries)
		{
			Visitor(Pair.Value.Handle, MakePathData(Pair.Value));
		}
	}

	UE::VersePathRegistry::FOnVersePathRegistryUpdated& FFakeVersePathRegistry::OnRegistryUpdated()
	{
		return RegistryUpdatedEvent;
	}

	FFakeVersePathRegistry::FPathHandle FFakeVersePathRegistry::Add(const FFakeVersePathDesc& Desc)
	{
		checkf(!Entries.Contains(Desc.Path), TEXT("'%s' is already declared; use Update."), *Desc.Path);
		UE::Core::FStrongVersePath StrongPath(FStringView(Desc.Path));
		checkf(StrongPath, TEXT("'%s' is not a valid Verse path."), *Desc.Path);

		const FPathHandle Handle = AllocateHandle();
		Entries.Add(Desc.Path, FEntry{.Desc = Desc, .StrongPath = MoveTemp(StrongPath), .Handle = Handle});
		HandleToPath.Add(Handle, Desc.Path);
		EverDeclaredPaths.Add(Desc.Path);
		PendingEvents.AddedPaths.Add(Handle);
		return Handle;
	}

	FFakeVersePathRegistry::FPathHandle FFakeVersePathRegistry::Update(const FFakeVersePathDesc& Desc)
	{
		FEntry& Entry = FindEntryChecked(Desc.Path);
		const FPathHandle OldHandle = Entry.Handle;
		const FPathHandle NewHandle = AllocateHandle();
		Entry.Desc = Desc;
		Entry.Handle = NewHandle;
		HandleToPath.Remove(OldHandle);
		HandleToPath.Add(NewHandle, Desc.Path);
		PendingEvents.UpdatedPaths.Add(OldHandle, NewHandle);
		return NewHandle;
	}

	void FFakeVersePathRegistry::UpdateInPlace(const FFakeVersePathDesc& Desc)
	{
		FEntry& Entry = FindEntryChecked(Desc.Path);
		Entry.Desc = Desc;
		PendingEvents.UpdatedPaths.Add(Entry.Handle, Entry.Handle);
	}

	void FFakeVersePathRegistry::ChangeWithoutEvent(const FFakeVersePathDesc& Desc)
	{
		FindEntryChecked(Desc.Path).Desc = Desc;
	}

	void FFakeVersePathRegistry::Remove(FStringView Path)
	{
		FEntry Entry;
		verifyf(Entries.RemoveAndCopyValue(FString(Path), Entry), TEXT("'%.*s' is not declared."), Path.Len(), Path.GetData());
		HandleToPath.Remove(Entry.Handle);
		PendingEvents.RemovedPaths.Add(Entry.Handle, MoveTemp(Entry.StrongPath));
	}

	FFakeVersePathRegistry::FRegistryEvents FFakeVersePathRegistry::TakeEvents()
	{
		FRegistryEvents Events = MoveTemp(PendingEvents);
		PendingEvents.Reset();
		return Events;
	}

	FFakeVersePathRegistry::FPathHandle FFakeVersePathRegistry::FindHandle(FStringView Path) const
	{
		const FEntry* Entry = Entries.Find(FString(Path));
		return Entry ? Entry->Handle : FPathHandle::Null;
	}

	FFakeVersePathRegistry::FPathHandle FFakeVersePathRegistry::AllocateHandle()
	{
		return FPathHandle{.Index = NextIndex++, .Generation = 1};
	}

	FFakeVersePathRegistry::FEntry& FFakeVersePathRegistry::FindEntryChecked(FStringView Path)
	{
		FEntry* Entry = Entries.Find(FString(Path));
		checkf(Entry, TEXT("'%.*s' is not declared; use Add."), Path.Len(), Path.GetData());
		return *Entry;
	}

	FFakeVersePathRegistry::FPathData FFakeVersePathRegistry::MakePathData(const FEntry& Entry) const
	{
		const FFakeVersePathDesc& Desc = Entry.Desc;

		FPathData PathData;
		PathData.Path = Entry.StrongPath;
		PathData.Kind = Desc.Kind;
		PathData.ReadAccess = Desc.ReadAccess;
		PathData.WriteAccess = Desc.WriteAccess;
		PathData.ConstructorAccess = Desc.ConstructorAccess;
		PathData.Flags = Desc.Flags;

		const int32 LastSeparator = FindLastVersePathSeparator(Desc.Path);
		if (LastSeparator > 0)
		{
			PathData.Parent = FindHandle(FStringView(Desc.Path).Left(LastSeparator));
		}
		if (Desc.Kind == UE::VersePathRegistry::EPathKind::Class || Desc.Kind == UE::VersePathRegistry::EPathKind::Interface)
		{
			PathData.ClassSuper = FindHandle(Desc.ClassSuper);
		}

		ResolveAll(Desc.ReadGrants, PathData.ReadScopeAccessPaths);
		ResolveAll(Desc.WriteGrants, PathData.WriteScopeAccessPaths);
		ResolveAll(Desc.ConstructorGrants, PathData.ConstructorScopeAccessPaths);
		return PathData;
	}

	void FFakeVersePathRegistry::ResolveAll(const TArray<FString>& Paths, TArray<FPathHandle>& OutHandles) const
	{
		for (const FString& Path : Paths)
		{
			if (const FPathHandle Handle = FindHandle(Path); !Handle.IsNull())
			{
				OutHandles.Add(Handle);
			}
		}
	}
} // namespace UE::Editor::DataStorage::VersePathSync::Tests

#endif // WITH_DEV_AUTOMATION_TESTS
