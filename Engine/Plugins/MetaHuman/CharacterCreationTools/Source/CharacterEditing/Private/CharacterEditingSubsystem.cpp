// Copyright Epic Games, Inc. All Rights Reserved.

#include "CharacterEditingSubsystem.h"

// Core
#include "Containers/Set.h"
#include "Math/UnrealMathUtility.h"
#include "HAL/PlatformTime.h"

// CoreUObject
#include "UObject/Package.h"
#include "UObject/PackageReload.h"
#include "UObject/UObjectGlobals.h"

// Engine
#include "Editor/EditorEngineDelegates.h"
#include "Kismet/KismetSystemLibrary.h"

// AssetRegistry
#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"

// CharacterEditTools
#include "Tools/CharacterEditAssetLock.h"
#include "Tools/CharacterEditToolBase.h"

// CharacterEditing
#include "CharacterEditToolProvider.h"
#include "CharacterEditingLog.h"
#include "CharacterEditingSession.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterEditingSubsystem)

namespace UE::CharacterEditing::Private
{
	/** Sessions are checked for unloaded assets and idleness this often. */
	constexpr float SessionTickIntervalSeconds = 5.0f;

	FString JoinNames(TConstArrayView<FName> InNames)
	{
		return FString::JoinBy(InNames, TEXT(", "), [](FName Name) { return Name.ToString(); });
	}
}

void UCharacterEditingSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	AssetsPreDeleteHandle = UE::Editor::Assets::OnAssetsPreDelete.AddUObject(this, &UCharacterEditingSubsystem::HandleAssetsPreDelete);
	PackageReloadedHandle = FCoreUObjectDelegates::OnPackageReloaded.AddUObject(this, &UCharacterEditingSubsystem::HandlePackageReloaded);
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateUObject(this, &UCharacterEditingSubsystem::TickSessions),
		UE::CharacterEditing::Private::SessionTickIntervalSeconds);
}

void UCharacterEditingSubsystem::Deinitialize()
{
	FTSTicker::RemoveTicker(TickHandle);
	FCoreUObjectDelegates::OnPackageReloaded.Remove(PackageReloadedHandle);
	UE::Editor::Assets::OnAssetsPreDelete.Remove(AssetsPreDeleteHandle);

	EndSessionsFor([](TNotNull<const UCharacterEditingSession*>) { return true; });
	Providers.Reset();

	Super::Deinitialize();
}

TArray<UObject*> UCharacterEditingSubsystem::FindCharacters(const FCharacterSearchFilter& InFilter) const
{
	FARFilter AssetFilter;
	AssetFilter.bRecursiveClasses = true;
	for (const FCharacterEditingRegistration& Registration : GetAllRegistrations())
	{
		if (!Registration.bIsCharacter)
		{
			continue;
		}

		const UClass* RegisteredClass = Registration.AssetClass.LoadSynchronous();
		if (!RegisteredClass)
		{
			continue;
		}

		// Narrow to the requested class where it lies under this registration; skip registrations it excludes.
		if (InFilter.CharacterClass)
		{
			if (InFilter.CharacterClass->IsChildOf(RegisteredClass))
			{
				RegisteredClass = InFilter.CharacterClass;
			}
			else if (!RegisteredClass->IsChildOf(InFilter.CharacterClass))
			{
				continue;
			}
		}

		AssetFilter.ClassPaths.AddUnique(RegisteredClass->GetClassPathName());
	}

	if (AssetFilter.ClassPaths.IsEmpty())
	{
		return {};
	}

	if (!InFilter.Path.IsEmpty())
	{
		AssetFilter.PackagePaths.Add(FName(InFilter.Path));
		AssetFilter.bRecursivePaths = true;
	}

	TArray<FAssetData> FoundAssets;
	IAssetRegistry::GetChecked().GetAssets(AssetFilter, FoundAssets);

	TArray<UObject*> Characters;
	for (const FAssetData& AssetData : FoundAssets)
	{
		if (!InFilter.Name.IsEmpty() && !AssetData.AssetName.ToString().Contains(InFilter.Name, ESearchCase::IgnoreCase))
		{
			continue;
		}

		if (UObject* Character = AssetData.GetAsset())
		{
			Characters.Add(Character);
		}
	}
	return Characters;
}

TArray<FName> UCharacterEditingSubsystem::GetToolNames(const UObject* InAsset) const
{
	if (!IsValid(InAsset))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("get_tool_names: the asset is None or has been destroyed."));
		return {};
	}

	if (const UCharacterEditingSession* Session = FindSession(InAsset))
	{
		return Session->GetToolNames();
	}

	const TArray<FCharacterEditingRegistration> Registrations = GetRegistrationsFor(InAsset->GetClass());
	if (Registrations.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("get_tool_names: nothing is registered for assets of class '%s'."), *InAsset->GetClass()->GetName()));
		return {};
	}

	TSet<FName> ToolNames;
	for (const FCharacterEditingRegistration& Registration : Registrations)
	{
		// Abstract providers are skipped, as sessions skip them, so every name listed here can be fetched.
		const UClass* ProviderClass = Registration.ProviderClass.LoadSynchronous();
		if (ProviderClass && !ProviderClass->HasAnyClassFlags(CLASS_Abstract))
		{
			ToolNames.Append(ProviderClass->GetDefaultObject<UCharacterEditToolProvider>()->GetToolNames(InAsset));
		}
	}

	TArray<FName> SortedNames = ToolNames.Array();
	SortedNames.Sort(FNameLexicalLess());
	return SortedNames;
}

TArray<FString> UCharacterEditingSubsystem::GetSkills(const UObject* InAsset) const
{
	if (!IsValid(InAsset))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("get_skills: the asset is None or has been destroyed."));
		return {};
	}

	TArray<FString> Skills;
	for (const FCharacterEditingRegistration& Registration : GetRegistrationsFor(InAsset->GetClass()))
	{
		for (const FString& Skill : Registration.Skills)
		{
			Skills.AddUnique(Skill);
		}
	}
	return Skills;
}

UCharacterEditToolBase* UCharacterEditingSubsystem::GetTool(UObject* InAsset, FName InToolName)
{
	if (!IsValid(InAsset))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("get_tool: the asset is None or has been destroyed."));
		return nullptr;
	}

	UCharacterEditingSession* Session = FindSession(InAsset);
	if (!Session)
	{
		Session = StartSession(InAsset);
		if (!Session)
		{
			return nullptr;
		}
	}

	Session->MarkUsed();

	UCharacterEditToolBase* Tool = Session->FindTool(InToolName);
	if (!Tool)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("get_tool: '%s' has no tool named '%s'. Available tools: %s."),
			*InAsset->GetName(), *InToolName.ToString(), *UE::CharacterEditing::Private::JoinNames(Session->GetToolNames())));
	}
	return Tool;
}

void UCharacterEditingSubsystem::ReleaseSession(const UObject* InAsset)
{
	if (UCharacterEditingSession* Session = FindSession(InAsset))
	{
		EndSession(Session);
	}
}

bool UCharacterEditingSubsystem::HasSession(const UObject* InAsset) const
{
	return FindSession(InAsset) != nullptr;
}

void UCharacterEditingSubsystem::AddRegistration(const FCharacterEditingRegistration& InRegistration)
{
	RuntimeRegistrations.Add(InRegistration);

	// Sessions hold the tools of the registrations they started with, so affected ones end and restart with the new set.
	const UClass* AssetClass = InRegistration.AssetClass.LoadSynchronous();
	EndSessionsFor([AssetClass](TNotNull<const UCharacterEditingSession*> Session)
	{
		const UObject* Asset = Session->GetAsset();
		return !Asset || (AssetClass && Asset->IsA(AssetClass));
	});
}

void UCharacterEditingSubsystem::RemoveRegistrations(TSubclassOf<UObject> InAssetClass)
{
	const int32 NumRemoved = RuntimeRegistrations.RemoveAll([InAssetClass](const FCharacterEditingRegistration& Registration)
	{
		return Registration.AssetClass.ToSoftObjectPath() == FSoftObjectPath(InAssetClass.Get());
	});
	if (NumRemoved == 0)
	{
		return;
	}

	EndSessionsFor([InAssetClass](TNotNull<const UCharacterEditingSession*> Session)
	{
		const UObject* Asset = Session->GetAsset();
		return !Asset || Asset->IsA(InAssetClass);
	});
}

TArray<FCharacterEditingRegistration> UCharacterEditingSubsystem::GetAllRegistrations() const
{
	TArray<FCharacterEditingRegistration> Registrations = GetDefault<UCharacterEditingSettings>()->Registrations;
	Registrations.Append(RuntimeRegistrations);
	return Registrations;
}

TArray<FCharacterEditingRegistration> UCharacterEditingSubsystem::GetRegistrationsFor(const UClass* InAssetClass) const
{
	TArray<FCharacterEditingRegistration> Matching = GetAllRegistrations();
	Matching.RemoveAll([InAssetClass](const FCharacterEditingRegistration& Registration)
	{
		const UClass* RegisteredClass = Registration.AssetClass.LoadSynchronous();
		return !RegisteredClass || !InAssetClass->IsChildOf(RegisteredClass);
	});
	return Matching;
}

UCharacterEditToolProvider* UCharacterEditingSubsystem::GetOrCreateProvider(const TSoftClassPtr<UCharacterEditToolProvider>& InProviderClass)
{
	UClass* ProviderClass = InProviderClass.LoadSynchronous();
	if (!ProviderClass || ProviderClass->HasAnyClassFlags(CLASS_Abstract))
	{
		return nullptr;
	}

	TObjectPtr<UCharacterEditToolProvider>& Provider = Providers.FindOrAdd(ProviderClass);
	if (!Provider)
	{
		Provider = NewObject<UCharacterEditToolProvider>(this, ProviderClass);
	}
	return Provider;
}

UCharacterEditingSession* UCharacterEditingSubsystem::FindSession(const UObject* InAsset) const
{
	if (!InAsset)
	{
		return nullptr;
	}

	const TObjectPtr<UCharacterEditingSession>* Session = Sessions.FindByPredicate([InAsset](const UCharacterEditingSession* Candidate)
	{
		return Candidate->GetAsset() == InAsset;
	});
	return Session ? Session->Get() : nullptr;
}

UCharacterEditingSession* UCharacterEditingSubsystem::StartSession(UObject* InAsset)
{
	TArray<UCharacterEditToolProvider*> SessionProviders;
	for (const FCharacterEditingRegistration& Registration : GetRegistrationsFor(InAsset->GetClass()))
	{
		if (Registration.ProviderClass.IsNull())
		{
			continue;
		}

		if (UCharacterEditToolProvider* Provider = GetOrCreateProvider(Registration.ProviderClass))
		{
			SessionProviders.AddUnique(Provider);
		}
		else
		{
			UE_LOGFMT(LogCharacterEditing, Warning, "Tool provider {Provider} registered for {AssetClass} could not be created.",
				("Provider", Registration.ProviderClass.ToString()), ("AssetClass", Registration.AssetClass.ToString()));
		}
	}

	if (SessionProviders.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("get_tool: no tools are registered for assets of class '%s'."), *InAsset->GetClass()->GetName()));
		return nullptr;
	}

	// An operation started in an ended session can still be in flight, so the asset keeps its lock until that lands.
	TSharedPtr<FCharacterEditAssetLock> Lock = AssetLocks.FindRef(InAsset).Pin();
	if (!Lock.IsValid() || Lock->GetAsset() != InAsset)
	{
		Lock = MakeShared<FCharacterEditAssetLock>(InAsset);
		AssetLocks.Add(InAsset, Lock);
	}

	// Added before its tools are created, so a provider that calls back into the subsystem finds this session.
	UCharacterEditingSession* Session = NewObject<UCharacterEditingSession>(this);
	Sessions.Add(Session);
	Session->Start(InAsset, Lock.ToSharedRef(), SessionProviders);

	// A provider that ended this session while creating its tools leaves it unregistered, so its tools are released here.
	if (!Sessions.Contains(Session))
	{
		Session->End();
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("get_tool: the session for '%s' ended while its tools were being created."), *InAsset->GetName()));
		return nullptr;
	}
	return Session;
}

void UCharacterEditingSubsystem::EndSession(UCharacterEditingSession* InSession)
{
	// Removed first so a provider that re-enters the subsystem while releasing tools can't find the session.
	Sessions.Remove(InSession);
	InSession->End();
}

void UCharacterEditingSubsystem::EndSessionsFor(TFunctionRef<bool(TNotNull<const UCharacterEditingSession*>)> InPredicate)
{
	TArray<UCharacterEditingSession*> Ending;
	for (UCharacterEditingSession* Session : Sessions)
	{
		if (InPredicate(Session))
		{
			Ending.Add(Session);
		}
	}

	for (UCharacterEditingSession* Session : Ending)
	{
		EndSession(Session);
	}
}

void UCharacterEditingSubsystem::HandleAssetsPreDelete(const TArray<UObject*>& InObjects)
{
	EndSessionsFor([&InObjects](TNotNull<const UCharacterEditingSession*> Session)
	{
		return InObjects.Contains(Session->GetAsset());
	});
}

void UCharacterEditingSubsystem::HandlePackageReloaded(EPackageReloadPhase InPhase, FPackageReloadedEvent* InEvent)
{
	if (InPhase != EPackageReloadPhase::PrePackageFixup || !InEvent)
	{
		return;
	}

	const UPackage* OldPackage = InEvent->GetOldPackage();
	EndSessionsFor([OldPackage](TNotNull<const UCharacterEditingSession*> Session)
	{
		return Session->GetAssetPackage() == OldPackage;
	});
}

bool UCharacterEditingSubsystem::TickSessions(float InDeltaTime)
{
	const double Now = FPlatformTime::Seconds();
	// Clamped here as well as in the settings UI, because a value from config isn't clamped.
	const double IdleTimeout = FMath::Max(1.0, static_cast<double>(GetDefault<UCharacterEditingSettings>()->IdleSessionTimeoutSeconds));

	EndSessionsFor([Now, IdleTimeout](TNotNull<const UCharacterEditingSession*> Session)
	{
		if (!Session->GetAsset())
		{
			return true;
		}
		return !Session->IsBusy() && Now - Session->GetLastUseTime() > IdleTimeout;
	});

	for (auto It = AssetLocks.CreateIterator(); It; ++It)
	{
		if (!It.Value().IsValid())
		{
			It.RemoveCurrent();
		}
	}

	return true;
}
