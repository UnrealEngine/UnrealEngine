// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityMetaDataPackageWatcher.h"

#include "Editor/EditorEngineDelegates.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"

namespace UE::EntityMetaData
{

FName GetPackageIdentityName(const UPackage& Package)
{
	const FName LoadedPackageName = Package.GetLoadedPath().GetPackageFName();
	return LoadedPackageName.IsNone() ? Package.GetFName() : LoadedPackageName;
}

FPackageWatcher::~FPackageWatcher()
{
	Stop();
}

void FPackageWatcher::Start(FFilter InFilter, FHandler InHandler)
{
	Stop();
	Filter = MoveTemp(InFilter);
	Handler = MoveTemp(InHandler);
	PackageSavedHandle = UPackage::PackageSavedWithContextEvent.AddRaw(this, &FPackageWatcher::OnPackageSaved);
	PackageDeletedHandle = UE::Editor::Assets::OnPackageDeleted.AddRaw(this, &FPackageWatcher::OnPackageDeleted);
}

void FPackageWatcher::Stop()
{
	UPackage::PackageSavedWithContextEvent.Remove(PackageSavedHandle);
	UE::Editor::Assets::OnPackageDeleted.Remove(PackageDeletedHandle);
	PackageSavedHandle.Reset();
	PackageDeletedHandle.Reset();
	DiscardPending();
	Filter.Reset();
	Handler.Reset();
}

void FPackageWatcher::Flush()
{
	FTSTicker::RemoveTicker(TickHandle);
	TickHandle.Reset();
	if (Pending.IsEmpty())
	{
		return;
	}

	// In event order: a package deleted then saved again in the same frame ends up saved, and the reverse ends up deleted
	const TArray<FPackageChange> Changes = MoveTemp(Pending);
	if (Handler)
	{
		Handler(Changes);
	}
}

void FPackageWatcher::DiscardPending()
{
	FTSTicker::RemoveTicker(TickHandle);
	TickHandle.Reset();
	Pending.Reset();
}

void FPackageWatcher::OnPackageSaved(const FString& PackageFilename, UPackage* Package, FObjectPostSaveContext Context)
{
	// Autosaves and other saves to another location do not change the file the package loads from
	if (!Package || Context.IsProceduralSave() || !Context.IsUpdatingLoadedPath() || PackageFilename.IsEmpty())
	{
		return;
	}

	Queue(GetPackageIdentityName(*Package), PackageFilename);
}

void FPackageWatcher::OnPackageDeleted(UPackage* Package)
{
	if (Package)
	{
		Queue(GetPackageIdentityName(*Package), FString());
	}
}

void FPackageWatcher::Queue(FName PackageName, const FString& Filename)
{
	if (Filter && !Filter(PackageName))
	{
		return;
	}

	Pending.Add(FPackageChange{ PackageName, Filename });
	if (!TickHandle.IsValid())
	{
		TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FPackageWatcher::Tick));
	}
}

bool FPackageWatcher::Tick(float DeltaTime)
{
	// The handle is dropped first: returning false removes the ticker, and Flush must not remove it again
	TickHandle.Reset();
	Flush();
	return false;
}

} // namespace UE::EntityMetaData
