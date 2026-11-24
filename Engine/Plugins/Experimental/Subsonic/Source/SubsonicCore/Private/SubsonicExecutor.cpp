// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicExecutor.h"

#include "ISubsonicEventRegistry.h"
#include "SubsonicCoreLog.h"
#include "SubsonicEventCollection.h"
#include "SubsonicHandles.h"
#include "SubsonicParameterStore.h"
#include "StructUtils/StructView.h"
#include "UObject/UnrealType.h"


namespace UE::Subsonic::Core
{
	namespace ExecutorPrivate
	{
		constexpr uint32 InvalidId = static_cast<uint32>(INDEX_NONE);
		Audio::FDeviceId InvalidDeviceId = static_cast<Audio::FDeviceId>(INDEX_NONE);
	} // namespace ExecutorPrivate

	FSubsonicExecutor::FSubsonicExecutor()
		: DeviceId(ExecutorPrivate::InvalidDeviceId)
	{
	}

	FSubsonicExecutor::~FSubsonicExecutor()
	{
		Unregister();
	}

	TSharedRef<FSubsonicExecutor> FSubsonicExecutor::Create(Audio::FDeviceId InDeviceId, FSubsonicExecutor::FCollectionAccessorPtr&& CollectionPtr, UObject* Parent)
	{
		static uint32 MaxExecutorId = ExecutorPrivate::InvalidId;
		TSharedRef<FSubsonicExecutor> NewExecutor = MakeShared<FSubsonicExecutor>();
		NewExecutor->CollectionAccessor = MoveTemp(CollectionPtr);
		NewExecutor->ExecutorId = ++MaxExecutorId;
		NewExecutor->DeviceId = InDeviceId;
		NewExecutor->Register();
		NewExecutor->Parent = TWeakObjectPtr<UObject>(Parent);
		return NewExecutor;
	}

	UObject* FSubsonicExecutor::GetParent() const
	{
		return Parent.Get();
	}

	const FSubsonicEventCollectionDefinition* FSubsonicExecutor::GetCollection() const
	{
		if (CollectionAccessor.IsValid())
		{
			return CollectionAccessor->GetDefinition();
		}

		return nullptr;
	}

	FCollectionHandle FSubsonicExecutor::GetCollectionHandle() const
	{
		if (CollectionAccessor.IsValid())
		{
			return CollectionAccessor->GetHandle();
		}

		return FCollectionHandle();
	}

	Audio::FDeviceId FSubsonicExecutor::GetDeviceId() const
	{
		return DeviceId;
	}

	uint32 FSubsonicExecutor::GetId() const
	{
		return ExecutorId;
	}

	bool FSubsonicExecutor::ExecuteEvent(FName EventName, const FSubsonicParameterStore& InParameters) const
	{
		if (CollectionAccessor.IsValid())
		{
			if (const FSubsonicEventCollectionDefinition* Definition = CollectionAccessor->GetDefinition())
			{
				// Editor builds resolve across the effective set so inherited events dispatch through a
				// child executor. Cooked builds folded inherited content into local storage at PostLoad,
				// so FindEvent on the local storage is complete (and avoids the effective-view machinery).
#if WITH_EDITOR
				const FSubsonicEvent* Event = Definition->FindEffectiveEvent(EventName);
#else // !WITH_EDITOR
				const FSubsonicEvent* Event = Definition->FindEvent(EventName);
#endif // WITH_EDITOR
				if (Event != nullptr)
				{
					if (Event->GetAccess() == ESubsonicMemberAccess::Public)
					{
						const FCollectionHandle& CollectionHandle = CollectionAccessor->GetHandle();
						const FEventHandle EventHandle{ .Collection = CollectionHandle, .EventName = EventName };

						ISubsonicEventRegistry& Registry = ISubsonicEventRegistry::GetChecked();
						Registry.OnEventPreExecute(*this, EventHandle);
						// Pass the trigger-time argument (not the executor's `Parameters` member, which
						// would otherwise win the unqualified-name lookup here). FSubsonicEvent::Execute
						// performs the asset/executor/trigger-time overlay.
						Event->Execute(*this, EventHandle, InParameters);
						Registry.OnEventPostExecute(*this, EventHandle);
						return true;
					}
				}

#if !NO_LOGGING
				const FString CollectionString =
#if WITH_EDITORONLY_DATA
					FString::Printf(TEXT(" in collection '%s'"), *CollectionAccessor->GetHandle().CollectionName.ToString());
#else // !WITH_EDITORONLY_DATA
					TEXT("");
#endif // !WITH_EDITORONLY_DATA

				UE_LOGF(LogSubsonic, Warning, "Failed to execute event '%ls'%ls: Event not found or accessible (not public).", *EventName.ToString(), *CollectionString);
#endif // !NO_LOGGING
			}
		}

		return false;
	}

	uint32 FSubsonicExecutor::GetInvalidId()
	{
		return ExecutorPrivate::InvalidId;
	}

	bool FSubsonicExecutor::IsValid() const
	{
		return ExecutorId != ExecutorPrivate::InvalidId;
	}

	void FSubsonicExecutor::Register()
	{
		ISubsonicEventRegistry::GetChecked().OnExecutorRegistered(*this);
	}

	void FSubsonicExecutor::Unregister()
	{
		// An executor that is still referenced at engine exit outlives the registry, and then there is nothing to unregister from.
		ISubsonicEventRegistry* Registry = ISubsonicEventRegistry::Get();
		if (IsValid() && Registry)
		{
			Registry->OnExecutorUnregistered(*this);
		}

		CollectionAccessor.Reset();
		ExecutorId = ExecutorPrivate::InvalidId;
	}

	void FSubsonicExecutor::ClearParameter(FName SanitizedBagName)
	{
		Parameters.RemoveParameter(SanitizedBagName);
	}

	void FSubsonicExecutor::ClearParameters()
	{
		Parameters.Reset();
	}

	void FSubsonicExecutor::SetParameters(FSubsonicParameterStore NewParameters, ESubsonicParameterSetMode Mode)
	{
		if (Mode == ESubsonicParameterSetMode::Replace)
		{
			// Steal the incoming store rather than clearing and re-copying into the existing bag.
			Parameters = MoveTemp(NewParameters);
			return;
		}

		Parameters.MergeFrom(NewParameters);
	}

	const FSubsonicParameterStore& FSubsonicExecutor::GetParameters() const
	{
		return Parameters;
	}

	FString FSubsonicExecutor::ToString() const
	{
		return FString::Printf(TEXT("Id: %u, DeviceId: %u"), ExecutorId, DeviceId);
	}

	FExecutorContext::FBoundParameter FExecutorContext::FindBoundParameter(FName ParamName, TFunctionRef<bool(const FProperty&)> CanRead) const
	{
		for (const FSubsonicParameterStore* Store : ParameterStores)
		{
			if (!Store)
			{
				continue;
			}

			const FPropertyBagPropertyDesc* Desc = Store->FindPropertyDescByName(ParamName);
			if (!Desc || !Desc->CachedProperty)
			{
				continue;
			}

#if WITH_EDITORONLY_DATA
			const bool bIsCollectionStore = CollectionStores.Contains(Store);

			// A cooked build strips it, and reads the value seeding copied into the bound property, or a Public parameter
			// of the name in a store after this one.
			if ((Store == EventStore || bIsCollectionStore) && Store->GetMemberAccess(ParamName) != ESubsonicMemberAccess::Public)
			{
				continue;
			}
#endif // WITH_EDITORONLY_DATA

			if (CanRead(*Desc->CachedProperty))
			{
				const FConstStructView BagView = Store->GetConstParameters().GetValue();
				return { .Property = Desc->CachedProperty, .ValueAddress = Desc->CachedProperty->ContainerPtrToValuePtr<const void>(BagView.GetMemory()) };
			}

#if WITH_EDITORONLY_DATA
			// The cooked collection's store keeps this one of the name, and no store follows it.
			if (bIsCollectionStore)
			{
				break;
			}
#endif // WITH_EDITORONLY_DATA
		}

		return { };
	}
} // namespace UE::Subsonic::Core
