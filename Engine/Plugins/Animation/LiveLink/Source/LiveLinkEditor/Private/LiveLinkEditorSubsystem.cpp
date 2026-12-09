// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LiveLinkEditorSubsystem.h"

#include "AsyncFunctionResult/AsyncFunctionResultBool.h"
#include "Containers/Ticker.h"
#include "Features/IModularFeatures.h"
#include "Kismet/KismetSystemLibrary.h"
#include "LiveLinkClient.h"
#include "LiveLinkMessageBusSource.h"
#include "LiveLinkMessageBusSourceFactory.h"
#include "LiveLinkPreset.h"
#include "LiveLinkPresetTypes.h"
#include "LiveLinkRole.h"
#include "LiveLinkSourceFactory.h"
#include "LiveLinkSourceSettings.h"
#include "LiveLinkVirtualSubject.h"
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "LiveLinkEditorSubsystem"

namespace UE::LiveLinkEditor::Private
{
	void RaiseError(const TCHAR* Caller, const FString& Message)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("LiveLinkEditorSubsystem.%s: %s"), Caller, *Message));
	}

	FLiveLinkClient* FindClient()
	{
		IModularFeatures& ModularFeatures = IModularFeatures::Get();
		if (ModularFeatures.IsModularFeatureAvailable(ILiveLinkClient::ModularFeatureName))
		{
			// The editor module and panel make the same assumption: the registered client is the engine's FLiveLinkClient.
			return static_cast<FLiveLinkClient*>(&ModularFeatures.GetModularFeature<ILiveLinkClient>(ILiveLinkClient::ModularFeatureName));
		}
		return nullptr;
	}

	template<typename BaseType>
	void CopyToInstancedStruct(const FLiveLinkBaseDataStruct<BaseType>& InData, FInstancedStruct& OutStruct)
	{
		if (InData.IsValid())
		{
			OutStruct.InitializeAs(InData.GetStruct(), reinterpret_cast<const uint8*>(InData.GetBaseData()));
		}
		else
		{
			OutStruct.Reset();
		}
	}

	// Existence, as opposed to ILiveLinkClient::IsSubjectValid which also requires a frame snapshot (false for a subject that
	// exists but has not received data yet, e.g. a virtual subject just created or a source that just connected).
	bool SubjectExists(const FLiveLinkClient& Client, const FLiveLinkSubjectKey& SubjectKey)
	{
		return Client.GetSubjects(true, true).Contains(SubjectKey);
	}

	bool SubjectExists(const FLiveLinkClient& Client, FLiveLinkSubjectName SubjectName)
	{
		return Client.GetSubjects(true, true).ContainsByPredicate([SubjectName](const FLiveLinkSubjectKey& Key) { return Key.SubjectName == SubjectName; });
	}

	FPropertyChangedEvent MakeChangedEvent(UObject* Object, FName PropertyName)
	{
		FProperty* Property = (Object && !PropertyName.IsNone()) ? FindFProperty<FProperty>(Object->GetClass(), PropertyName) : nullptr;
		return FPropertyChangedEvent(Property, EPropertyChangeType::ValueSet);
	}

	// Callers have validated SourceGuid.
	FLiveLinkSourceInfo MakeSourceInfo(FLiveLinkClient& Client, const FGuid& SourceGuid)
	{
		FLiveLinkSourceInfo Info;
		Info.Guid = SourceGuid;
		Info.Type = Client.GetSourceType(SourceGuid).ToString();
		Info.MachineName = Client.GetSourceMachineName(SourceGuid).ToString();
		Info.Status = Client.GetSourceStatus(SourceGuid).ToString();
		Info.ToolTip = Client.GetSourceToolTip(SourceGuid).ToString();
		Info.bIsValid = Client.IsSourceStillValid(SourceGuid);
		Info.bIsVirtualSource = Client.GetVirtualSources(true).Contains(SourceGuid);
		if (const ULiveLinkSourceSettings* Settings = Client.GetSourceSettings(SourceGuid))
		{
			Info.FactoryClass = Settings->Factory;
			Info.ConnectionString = Settings->ConnectionString;
		}
		return Info;
	}

	// Callers have validated SubjectKey.
	FLiveLinkSubjectInfo MakeSubjectInfo(FLiveLinkClient& Client, const FLiveLinkSubjectKey& SubjectKey)
	{
		FLiveLinkSubjectInfo Info;
		Info.Key = SubjectKey;
		Info.Role = Client.GetSubjectRole_AnyThread(SubjectKey);
		Info.TranslatedRole = Client.GetSubjectTranslatedRole_AnyThread(SubjectKey);
		Info.State = Client.GetSubjectState(SubjectKey.SubjectName);
		Info.bEnabled = Client.IsSubjectEnabled(SubjectKey, false);
		Info.bIsVirtualSubject = Client.IsVirtualSubject(SubjectKey);
		Info.bIsTimeSynchronized = Client.IsSubjectTimeSynchronized(SubjectKey);
		Info.DisplayName = Client.GetSubjectDisplayName(SubjectKey).ToString();
		Info.SourceName = Client.GetSourceNameOverride(SubjectKey).ToString();
		return Info;
	}
}

void ULiveLinkEditorSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	if (FLiveLinkClient* Client = UE::LiveLinkEditor::Private::FindClient())
	{
		SourceAddedHandle = Client->OnLiveLinkSourceAdded().AddUObject(this, &ULiveLinkEditorSubsystem::HandleSourceAdded);
		SourceRemovedHandle = Client->OnLiveLinkSourceRemoved().AddUObject(this, &ULiveLinkEditorSubsystem::HandleSourceRemoved);
		SubjectAddedHandle = Client->OnLiveLinkSubjectAdded().AddUObject(this, &ULiveLinkEditorSubsystem::HandleSubjectAdded);
		SubjectRemovedHandle = Client->OnLiveLinkSubjectRemoved().AddUObject(this, &ULiveLinkEditorSubsystem::HandleSubjectRemoved);
		SubjectStateChangedHandle = Client->OnLiveLinkSubjectStateChanged().AddUObject(this, &ULiveLinkEditorSubsystem::HandleSubjectStateChanged);
		SubjectEnabledChangedHandle = Client->OnLiveLinkSubjectEnabledChanged().AddUObject(this, &ULiveLinkEditorSubsystem::HandleSubjectEnabledChanged);
	}
}

void ULiveLinkEditorSubsystem::Deinitialize()
{
	if (FLiveLinkClient* Client = UE::LiveLinkEditor::Private::FindClient())
	{
		Client->OnLiveLinkSourceAdded().Remove(SourceAddedHandle);
		Client->OnLiveLinkSourceRemoved().Remove(SourceRemovedHandle);
		Client->OnLiveLinkSubjectAdded().Remove(SubjectAddedHandle);
		Client->OnLiveLinkSubjectRemoved().Remove(SubjectRemovedHandle);
		Client->OnLiveLinkSubjectStateChanged().Remove(SubjectStateChangedHandle);
		Client->OnLiveLinkSubjectEnabledChanged().Remove(SubjectEnabledChangedHandle);
	}

	Super::Deinitialize();
}

// --- Client access ---------------------------------------------------------------------------------------------------

FLiveLinkClient* ULiveLinkEditorSubsystem::GetClient(const TCHAR* Caller) const
{
	FLiveLinkClient* Client = UE::LiveLinkEditor::Private::FindClient();
	if (!Client)
	{
		UE::LiveLinkEditor::Private::RaiseError(Caller, TEXT("the Live Link client is not available."));
	}
	return Client;
}

FLiveLinkClient* ULiveLinkEditorSubsystem::GetClientForSource(const TCHAR* Caller, const FGuid& SourceGuid) const
{
	FLiveLinkClient* Client = GetClient(Caller);
	if (Client && !Client->GetSources(true).Contains(SourceGuid) && !Client->GetVirtualSources(true).Contains(SourceGuid))
	{
		UE::LiveLinkEditor::Private::RaiseError(Caller, FString::Printf(TEXT("'%s' is not a connected Live Link source."), *SourceGuid.ToString()));
		return nullptr;
	}
	return Client;
}

FLiveLinkClient* ULiveLinkEditorSubsystem::GetClientForSubject(const TCHAR* Caller, const FLiveLinkSubjectKey& SubjectKey) const
{
	FLiveLinkClient* Client = GetClient(Caller);
	if (Client && !UE::LiveLinkEditor::Private::SubjectExists(*Client, SubjectKey))
	{
		UE::LiveLinkEditor::Private::RaiseError(Caller, FString::Printf(TEXT("'%s' (source %s) is not a current Live Link subject."), *SubjectKey.SubjectName.ToString(), *SubjectKey.Source.ToString()));
		return nullptr;
	}
	return Client;
}

// --- Sources ---------------------------------------------------------------------------------------------------------

TArray<FGuid> ULiveLinkEditorSubsystem::GetSources(bool bIncludeVirtualSources) const
{
	TArray<FGuid> Result;
	if (FLiveLinkClient* Client = GetClient(TEXT("GetSources")))
	{
		// Excludes sources already asked to shut down (pending kill), unlike GetDisplayableSources.
		Result = Client->GetSources(false);
		if (bIncludeVirtualSources)
		{
			Result.Append(Client->GetVirtualSources(false));
		}
	}
	return Result;
}

FLiveLinkSourceInfo ULiveLinkEditorSubsystem::GetSourceInfo(const FGuid& SourceGuid) const
{
	if (FLiveLinkClient* Client = GetClientForSource(TEXT("GetSourceInfo"), SourceGuid))
	{
		return UE::LiveLinkEditor::Private::MakeSourceInfo(*Client, SourceGuid);
	}
	return FLiveLinkSourceInfo();
}

TArray<FLiveLinkSourceInfo> ULiveLinkEditorSubsystem::GetSourceInfos(bool bIncludeVirtualSources) const
{
	TArray<FLiveLinkSourceInfo> Result;
	if (FLiveLinkClient* Client = GetClient(TEXT("GetSourceInfos")))
	{
		for (const FGuid& SourceGuid : GetSources(bIncludeVirtualSources))
		{
			Result.Add(UE::LiveLinkEditor::Private::MakeSourceInfo(*Client, SourceGuid));
		}
	}
	return Result;
}

FGuid ULiveLinkEditorSubsystem::CreateSource(TSubclassOf<ULiveLinkSourceFactory> FactoryClass, const FString& ConnectionString)
{
	static const TCHAR* Caller = TEXT("CreateSource");
	FLiveLinkClient* Client = GetClient(Caller);
	if (!Client)
	{
		return FGuid();
	}
	if (!FactoryClass || FactoryClass->HasAnyClassFlags(CLASS_Abstract))
	{
		UE::LiveLinkEditor::Private::RaiseError(Caller, TEXT("FactoryClass must be a concrete LiveLinkSourceFactory subclass."));
		return FGuid();
	}

	const ULiveLinkSourceFactory* Factory = FactoryClass->GetDefaultObject<ULiveLinkSourceFactory>();
	TSharedPtr<ILiveLinkSource> Source = Factory->CreateSource(ConnectionString);
	if (!Source.IsValid())
	{
		UE::LiveLinkEditor::Private::RaiseError(Caller, FString::Printf(TEXT("%s could not create a source from connection string '%s'."), *FactoryClass->GetName(), *ConnectionString));
		return FGuid();
	}

	// Same bookkeeping as the panel's OnSourceCreated, so presets can recreate the source.
	const FGuid NewGuid = Client->AddSource(Source);
	if (!NewGuid.IsValid())
	{
		UE::LiveLinkEditor::Private::RaiseError(Caller, FString::Printf(TEXT("the client refused the source created by %s."), *FactoryClass->GetName()));
		return FGuid();
	}
	if (ULiveLinkSourceSettings* Settings = Client->GetSourceSettings(NewGuid))
	{
		Settings->ConnectionString = ConnectionString;
		Settings->Factory = FactoryClass;
	}
	return NewGuid;
}

void ULiveLinkEditorSubsystem::RemoveSource(const FGuid& SourceGuid)
{
	if (FLiveLinkClient* Client = GetClientForSource(TEXT("RemoveSource"), SourceGuid))
	{
		Client->RemoveSource(SourceGuid);
	}
}

void ULiveLinkEditorSubsystem::RemoveAllSources()
{
	if (FLiveLinkClient* Client = GetClient(TEXT("RemoveAllSources")))
	{
		Client->RemoveAllSources();
	}
}

ULiveLinkSourceSettings* ULiveLinkEditorSubsystem::GetSourceSettings(const FGuid& SourceGuid) const
{
	if (FLiveLinkClient* Client = GetClientForSource(TEXT("GetSourceSettings"), SourceGuid))
	{
		return Client->GetSourceSettings(SourceGuid);
	}
	return nullptr;
}

void ULiveLinkEditorSubsystem::NotifySourceSettingsChanged(const FGuid& SourceGuid, FName PropertyName)
{
	if (FLiveLinkClient* Client = GetClientForSource(TEXT("NotifySourceSettingsChanged"), SourceGuid))
	{
		// What the panel's details views do after an edit (SLiveLinkDataView / FLiveLinkSourcesView::OnPropertyChanged).
		Client->OnPropertyChanged(SourceGuid, UE::LiveLinkEditor::Private::MakeChangedEvent(Client->GetSourceSettings(SourceGuid), PropertyName));
	}
}

UAsyncFunctionResult* ULiveLinkEditorSubsystem::FindMessageBusProviders(float DurationSeconds)
{
	static const TCHAR* Caller = TEXT("FindMessageBusProviders");
	if (!GetClient(Caller))
	{
		return nullptr;
	}
	if (DurationSeconds < 0.0f)
	{
		UE::LiveLinkEditor::Private::RaiseError(Caller, TEXT("DurationSeconds must be >= 0."));
		return nullptr;
	}

	ULiveLinkMessageBusProvidersResult* Result = NewObject<ULiveLinkMessageBusProvidersResult>(this);
	Result->Finder = NewObject<ULiveLinkMessageBusFinder>(Result);
	Result->Finder->PollNetwork();

	Result->TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(Result, [Result](float) -> bool
	{
		TArray<FProviderPollResult> Providers;
		if (Result->Finder)
		{
			Result->Finder->GetPollResults(Providers);
		}
		Result->SetValue(MoveTemp(Providers));
		Result->TickerHandle.Reset();
		return false;
	}), DurationSeconds);

	return Result;
}

FGuid ULiveLinkEditorSubsystem::ConnectToMessageBusProvider(const FProviderPollResult& Provider)
{
	static const TCHAR* Caller = TEXT("ConnectToMessageBusProvider");
	FLiveLinkClient* Client = GetClient(Caller);
	if (!Client)
	{
		return FGuid();
	}
	if (!Provider.Address.IsValid())
	{
		UE::LiveLinkEditor::Private::RaiseError(Caller, TEXT("Provider has no address; pass an entry returned by FindMessageBusProviders."));
		return FGuid();
	}

	// Same as ULiveLinkMessageBusFinder::ConnectToProvider, returning the GUID instead of a source handle.
	TSharedPtr<FLiveLinkMessageBusSource> NewSource = MakeShared<FLiveLinkMessageBusSource>(FText::FromString(Provider.Name), FText::FromString(Provider.MachineName), Provider.Address, Provider.MachineTimeOffset);
	const FGuid NewGuid = Client->AddSource(NewSource);
	if (!NewGuid.IsValid())
	{
		UE::LiveLinkEditor::Private::RaiseError(Caller, FString::Printf(TEXT("the client refused a source for provider '%s' on '%s'."), *Provider.Name, *Provider.MachineName));
		return FGuid();
	}
	if (ULiveLinkSourceSettings* Settings = Client->GetSourceSettings(NewGuid))
	{
		Settings->ConnectionString = ULiveLinkMessageBusSourceFactory::CreateConnectionString(Provider);
		Settings->Factory = ULiveLinkMessageBusSourceFactory::StaticClass();
	}
	return NewGuid;
}

// --- Subjects --------------------------------------------------------------------------------------------------------

FLiveLinkSubjectInfo ULiveLinkEditorSubsystem::GetSubjectInfo(const FLiveLinkSubjectKey& SubjectKey) const
{
	if (FLiveLinkClient* Client = GetClientForSubject(TEXT("GetSubjectInfo"), SubjectKey))
	{
		return UE::LiveLinkEditor::Private::MakeSubjectInfo(*Client, SubjectKey);
	}
	return FLiveLinkSubjectInfo();
}

TArray<FLiveLinkSubjectInfo> ULiveLinkEditorSubsystem::GetSubjectInfos(bool bIncludeDisabledSubjects, bool bIncludeVirtualSubjects) const
{
	TArray<FLiveLinkSubjectInfo> Result;
	if (FLiveLinkClient* Client = GetClient(TEXT("GetSubjectInfos")))
	{
		for (const FLiveLinkSubjectKey& SubjectKey : Client->GetSubjects(bIncludeDisabledSubjects, bIncludeVirtualSubjects))
		{
			Result.Add(UE::LiveLinkEditor::Private::MakeSubjectInfo(*Client, SubjectKey));
		}
	}
	return Result;
}

TArray<FLiveLinkSubjectKey> ULiveLinkEditorSubsystem::GetSubjectsSupportingRole(TSubclassOf<ULiveLinkRole> Role, bool bIncludeDisabledSubjects, bool bIncludeVirtualSubjects) const
{
	static const TCHAR* Caller = TEXT("GetSubjectsSupportingRole");
	if (FLiveLinkClient* Client = GetClient(Caller))
	{
		if (!Role)
		{
			UE::LiveLinkEditor::Private::RaiseError(Caller, TEXT("Role must not be null."));
			return {};
		}
		return Client->GetSubjectsSupportingRole(Role, bIncludeDisabledSubjects, bIncludeVirtualSubjects);
	}
	return {};
}

bool ULiveLinkEditorSubsystem::DoesSubjectSupportRole(const FLiveLinkSubjectKey& SubjectKey, TSubclassOf<ULiveLinkRole> Role) const
{
	if (FLiveLinkClient* Client = GetClientForSubject(TEXT("DoesSubjectSupportRole"), SubjectKey))
	{
		return Role && Client->DoesSubjectSupportsRole_AnyThread(SubjectKey, Role);
	}
	return false;
}

UObject* ULiveLinkEditorSubsystem::GetSubjectSettings(const FLiveLinkSubjectKey& SubjectKey) const
{
	if (FLiveLinkClient* Client = GetClientForSubject(TEXT("GetSubjectSettings"), SubjectKey))
	{
		return Client->GetSubjectSettings(SubjectKey);
	}
	return nullptr;
}

void ULiveLinkEditorSubsystem::NotifySubjectSettingsChanged(const FLiveLinkSubjectKey& SubjectKey, FName PropertyName)
{
	if (FLiveLinkClient* Client = GetClientForSubject(TEXT("NotifySubjectSettingsChanged"), SubjectKey))
	{
		if (Client->IsVirtualSubject(SubjectKey))
		{
			// What FLiveLinkVirtualSubjectDetailCustomization triggers after an edit.
			Client->ReinitializeVirtualSubject(SubjectKey);
		}
		else
		{
			// What SLiveLinkDataView::OnPropertyChanged does: the source gets to re-cache the subject's settings.
			Client->OnPropertyChanged(SubjectKey.Source, UE::LiveLinkEditor::Private::MakeChangedEvent(Client->GetSubjectSettings(SubjectKey), PropertyName));
		}
	}
}

void ULiveLinkEditorSubsystem::RemoveSubject(const FLiveLinkSubjectKey& SubjectKey)
{
	if (FLiveLinkClient* Client = GetClientForSubject(TEXT("RemoveSubject"), SubjectKey))
	{
		if (Client->IsVirtualSubject(SubjectKey))
		{
			Client->RemoveVirtualSubject(SubjectKey);
		}
		else
		{
			Client->RemoveSubject_AnyThread(SubjectKey);
		}
	}
}

void ULiveLinkEditorSubsystem::ClearSubjectFrames(const FLiveLinkSubjectKey& SubjectKey)
{
	if (FLiveLinkClient* Client = GetClientForSubject(TEXT("ClearSubjectFrames"), SubjectKey))
	{
		Client->ClearSubjectsFrames_AnyThread(SubjectKey);
	}
}

void ULiveLinkEditorSubsystem::ClearAllSubjectFrames()
{
	if (FLiveLinkClient* Client = GetClient(TEXT("ClearAllSubjectFrames")))
	{
		Client->ClearAllSubjectsFrames_AnyThread();
	}
}

FLiveLinkSubjectKey ULiveLinkEditorSubsystem::AddVirtualSubject(FName SubjectName, TSubclassOf<ULiveLinkVirtualSubject> VirtualSubjectClass)
{
	static const TCHAR* Caller = TEXT("AddVirtualSubject");
	FLiveLinkClient* Client = GetClient(Caller);
	if (!Client)
	{
		return FLiveLinkSubjectKey();
	}
	if (SubjectName.IsNone())
	{
		UE::LiveLinkEditor::Private::RaiseError(Caller, TEXT("SubjectName must not be None."));
		return FLiveLinkSubjectKey();
	}
	if (!VirtualSubjectClass || VirtualSubjectClass->HasAnyClassFlags(CLASS_Abstract))
	{
		UE::LiveLinkEditor::Private::RaiseError(Caller, TEXT("VirtualSubjectClass must be a concrete LiveLinkVirtualSubject subclass."));
		return FLiveLinkSubjectKey();
	}

	// The default virtual-subject source always exists (the panel's SVirtualSubjectCreateDialog relies on the same).
	const TArray<FGuid> VirtualSources = Client->GetVirtualSources();
	if (VirtualSources.IsEmpty())
	{
		UE::LiveLinkEditor::Private::RaiseError(Caller, TEXT("the client has no virtual-subject source."));
		return FLiveLinkSubjectKey();
	}

	const FLiveLinkSubjectKey NewKey(VirtualSources[0], SubjectName);
	if (UE::LiveLinkEditor::Private::SubjectExists(*Client, NewKey))
	{
		UE::LiveLinkEditor::Private::RaiseError(Caller, FString::Printf(TEXT("a virtual subject named '%s' already exists."), *SubjectName.ToString()));
		return FLiveLinkSubjectKey();
	}
	if (!Client->AddVirtualSubject(NewKey, VirtualSubjectClass))
	{
		UE::LiveLinkEditor::Private::RaiseError(Caller, FString::Printf(TEXT("the client refused virtual subject '%s' of class %s."), *SubjectName.ToString(), *VirtualSubjectClass->GetName()));
		return FLiveLinkSubjectKey();
	}
	return NewKey;
}

// --- Frame data ------------------------------------------------------------------------------------------------------

bool ULiveLinkEditorSubsystem::EvaluateFrameImpl(const TCHAR* Caller, FName SubjectName, TSubclassOf<ULiveLinkRole> Role, TFunctionRef<bool(FLiveLinkClient&, FLiveLinkSubjectFrameData&)> Evaluate, FInstancedStruct& OutStaticData, FInstancedStruct& OutFrameData)
{
	OutStaticData.Reset();
	OutFrameData.Reset();

	FLiveLinkClient* Client = GetClient(Caller);
	if (!Client)
	{
		return false;
	}
	const FLiveLinkSubjectName LiveLinkSubjectName(SubjectName);
	if (!UE::LiveLinkEditor::Private::SubjectExists(*Client, LiveLinkSubjectName))
	{
		UE::LiveLinkEditor::Private::RaiseError(Caller, FString::Printf(TEXT("'%s' is not a current Live Link subject."), *SubjectName.ToString()));
		return false;
	}
	if (!Role || Role->HasAnyClassFlags(CLASS_Abstract))
	{
		UE::LiveLinkEditor::Private::RaiseError(Caller, TEXT("Role must be a concrete LiveLinkRole subclass."));
		return false;
	}
	if (!Client->DoesSubjectSupportsRole_AnyThread(LiveLinkSubjectName, Role))
	{
		UE::LiveLinkEditor::Private::RaiseError(Caller, FString::Printf(TEXT("'%s' cannot be evaluated as %s."), *SubjectName.ToString(), *Role->GetName()));
		return false;
	}

	FLiveLinkSubjectFrameData Frame;
	if (!Evaluate(*Client, Frame))
	{
		return false;
	}
	UE::LiveLinkEditor::Private::CopyToInstancedStruct(Frame.StaticData, OutStaticData);
	UE::LiveLinkEditor::Private::CopyToInstancedStruct(Frame.FrameData, OutFrameData);
	return true;
}

bool ULiveLinkEditorSubsystem::EvaluateFrame(FName SubjectName, TSubclassOf<ULiveLinkRole> Role, FInstancedStruct& OutStaticData, FInstancedStruct& OutFrameData)
{
	return EvaluateFrameImpl(TEXT("EvaluateFrame"), SubjectName, Role, [SubjectName, Role](FLiveLinkClient& Client, FLiveLinkSubjectFrameData& Frame)
	{
		return Client.EvaluateFrame_AnyThread(SubjectName, Role, Frame);
	}, OutStaticData, OutFrameData);
}

bool ULiveLinkEditorSubsystem::EvaluateFrameAtWorldTime(FName SubjectName, TSubclassOf<ULiveLinkRole> Role, double WorldTime, FInstancedStruct& OutStaticData, FInstancedStruct& OutFrameData)
{
	return EvaluateFrameImpl(TEXT("EvaluateFrameAtWorldTime"), SubjectName, Role, [SubjectName, Role, WorldTime](FLiveLinkClient& Client, FLiveLinkSubjectFrameData& Frame)
	{
		return Client.EvaluateFrameAtWorldTime_AnyThread(SubjectName, WorldTime, Role, Frame);
	}, OutStaticData, OutFrameData);
}

bool ULiveLinkEditorSubsystem::EvaluateFrameAtSceneTime(FName SubjectName, TSubclassOf<ULiveLinkRole> Role, const FQualifiedFrameTime& SceneTime, FInstancedStruct& OutStaticData, FInstancedStruct& OutFrameData)
{
	return EvaluateFrameImpl(TEXT("EvaluateFrameAtSceneTime"), SubjectName, Role, [SubjectName, Role, &SceneTime](FLiveLinkClient& Client, FLiveLinkSubjectFrameData& Frame)
	{
		return Client.EvaluateFrameAtSceneTime_AnyThread(SubjectName, SceneTime, Role, Frame);
	}, OutStaticData, OutFrameData);
}

FInstancedStruct ULiveLinkEditorSubsystem::GetSubjectStaticData(const FLiveLinkSubjectKey& SubjectKey, bool bGetOverrideData) const
{
	FInstancedStruct Result;
	if (FLiveLinkClient* Client = GetClientForSubject(TEXT("GetSubjectStaticData"), SubjectKey))
	{
		if (const FLiveLinkStaticDataStruct* StaticData = Client->GetSubjectStaticData_AnyThread(SubjectKey, bGetOverrideData))
		{
			UE::LiveLinkEditor::Private::CopyToInstancedStruct(*StaticData, Result);
		}
	}
	return Result;
}

TArray<FLiveLinkTime> ULiveLinkEditorSubsystem::GetSubjectFrameTimes(const FLiveLinkSubjectKey& SubjectKey) const
{
	if (FLiveLinkClient* Client = GetClientForSubject(TEXT("GetSubjectFrameTimes"), SubjectKey))
	{
		return Client->GetSubjectFrameTimes(SubjectKey);
	}
	return {};
}

void ULiveLinkEditorSubsystem::ForceTick()
{
	if (FLiveLinkClient* Client = GetClient(TEXT("ForceTick")))
	{
		Client->ForceTick();
	}
}

bool ULiveLinkEditorSubsystem::HasPendingSubjectFrames() const
{
	if (FLiveLinkClient* Client = GetClient(TEXT("HasPendingSubjectFrames")))
	{
		return Client->HasPendingSubjectFrames();
	}
	return false;
}

// --- Presets ---------------------------------------------------------------------------------------------------------

ULiveLinkPreset* ULiveLinkEditorSubsystem::GetLastSavedPreset() const
{
	if (FLiveLinkClient* Client = GetClient(TEXT("GetLastSavedPreset")))
	{
		return Client->GetLastSavedPreset();
	}
	return nullptr;
}

void ULiveLinkEditorSubsystem::SetLastSavedPreset(ULiveLinkPreset* Preset)
{
	if (FLiveLinkClient* Client = GetClient(TEXT("SetLastSavedPreset")))
	{
		Client->SetLastSavedPreset(Preset);
	}
}

void ULiveLinkEditorSubsystem::BuildPresetFromSelection(ULiveLinkPreset* Preset, const TArray<FGuid>& SourceGuids, const TArray<FLiveLinkSubjectKey>& SubjectKeys) const
{
	static const TCHAR* Caller = TEXT("BuildPresetFromSelection");
	FLiveLinkClient* Client = GetClient(Caller);
	if (!Client)
	{
		return;
	}
	if (!Preset)
	{
		UE::LiveLinkEditor::Private::RaiseError(Caller, TEXT("Preset must not be null."));
		return;
	}
	for (const FGuid& SourceGuid : SourceGuids)
	{
		if (!GetClientForSource(Caller, SourceGuid))
		{
			return;
		}
	}
	for (const FLiveLinkSubjectKey& SubjectKey : SubjectKeys)
	{
		if (!GetClientForSubject(Caller, SubjectKey))
		{
			return;
		}
	}

	// Per-item counterparts of what ULiveLinkPreset::BuildFromClient does for the whole client.
	TArray<FLiveLinkSourcePreset> SourcePresets;
	SourcePresets.Reserve(SourceGuids.Num());
	for (const FGuid& SourceGuid : SourceGuids)
	{
		SourcePresets.Add(Client->GetSourcePreset(SourceGuid, Preset));
	}
	TArray<FLiveLinkSubjectPreset> SubjectPresets;
	SubjectPresets.Reserve(SubjectKeys.Num());
	for (const FLiveLinkSubjectKey& SubjectKey : SubjectKeys)
	{
		SubjectPresets.Add(Client->GetSubjectPreset(SubjectKey, Preset));
	}
	Preset->Modify();
	Preset->SetSourcePresets(SourcePresets);
	Preset->SetSubjectPresets(SubjectPresets);
}

UAsyncFunctionResult* ULiveLinkEditorSubsystem::ApplyPreset(ULiveLinkPreset* Preset)
{
	static const TCHAR* Caller = TEXT("ApplyPreset");
	if (!GetClient(Caller))
	{
		return nullptr;
	}
	if (!Preset)
	{
		UE::LiveLinkEditor::Private::RaiseError(Caller, TEXT("Preset must not be null."));
		return nullptr;
	}

	UAsyncFunctionResultBool* Result = NewObject<UAsyncFunctionResultBool>(this);
	Preset->ApplyToClientLatent([WeakResult = TWeakObjectPtr<UAsyncFunctionResultBool>(Result)](bool bSuccess)
	{
		if (UAsyncFunctionResultBool* PinnedResult = WeakResult.Get())
		{
			if (bSuccess)
			{
				PinnedResult->SetValue(true);
			}
			else
			{
				PinnedResult->SetError(TEXT("the preset could not be applied, or another apply was already in progress (see the Live Link log)."));
			}
		}
	});
	return Result;
}

// --- Events ----------------------------------------------------------------------------------------------------------

void ULiveLinkEditorSubsystem::HandleSourceAdded(FGuid SourceGuid)
{
	OnSourceAdded.Broadcast(SourceGuid);
}

void ULiveLinkEditorSubsystem::HandleSourceRemoved(FGuid SourceGuid)
{
	OnSourceRemoved.Broadcast(SourceGuid);
}

void ULiveLinkEditorSubsystem::HandleSubjectAdded(FLiveLinkSubjectKey SubjectKey)
{
	OnSubjectAdded.Broadcast(SubjectKey);
}

void ULiveLinkEditorSubsystem::HandleSubjectRemoved(FLiveLinkSubjectKey SubjectKey)
{
	OnSubjectRemoved.Broadcast(SubjectKey);
}

void ULiveLinkEditorSubsystem::HandleSubjectStateChanged(FLiveLinkSubjectKey SubjectKey, ELiveLinkSubjectState NewState)
{
	OnSubjectStateChanged.Broadcast(SubjectKey, NewState);
}

void ULiveLinkEditorSubsystem::HandleSubjectEnabledChanged(FLiveLinkSubjectKey SubjectKey, bool bEnabled)
{
	OnSubjectEnabledChanged.Broadcast(SubjectKey, bEnabled);
}

#undef LOCTEXT_NAMESPACE
