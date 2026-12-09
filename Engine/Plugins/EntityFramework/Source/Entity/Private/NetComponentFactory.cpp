// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetComponentFactory.h"

#include "Component.h"
#include "Entity.h"
#include "ReplicationEntityComponent.h"

#include "Engine/NetDriver.h"
#include "Engine/World.h"

#include "Iris/Core/IrisLog.h"

#include "Iris/Serialization/NetBitStreamUtil.h"
#include "Iris/Serialization/NetBitStreamReader.h"
#include "Iris/Serialization/NetBitStreamWriter.h"
#include "Iris/Serialization/NetSerializationContext.h"
#include "Iris/Serialization/ObjectNetSerializer.h"

#include "Misc/PackageName.h"

#include "Net/UnrealNetwork.h"

#include "Net/Iris/ReplicationSystem/EngineReplicationBridge.h"

#include "Utils/ContentScopeRepository.h"

//------------------------------------------------------------------------

#include UE_INLINE_GENERATED_CPP_BY_NAME(NetComponentFactory)

namespace UE::Net
{

//------------------------------------------------------------------------
// FNetStaticComponentCreationHeader
//------------------------------------------------------------------------
bool FNetStaticComponentCreationHeader::Serialize(const FCreationHeaderContext& Context) const
{
	if (!Super::Serialize(Context))
	{
		return false;
	}

	AccessOverride.Serialize(Context.Serialization.GetBitStreamWriter());
	return true;
}

bool FNetStaticComponentCreationHeader::Deserialize(const FCreationHeaderContext& Context)
{
	if (!Super::Deserialize(Context))
	{
		return false;
	}

	AccessOverride.Deserialize(Context.Serialization.GetBitStreamReader());
	return true;
}

FString FNetStaticComponentCreationHeader::ToString() const
{
	return FString::Printf(TEXT("\n\tFNetStaticComponentCreationHeader (ProtocolId:0x%x):\n\t"
								"ObjectReference=%s\n\t"
								"AccessOverride=%s\n\t")
							, GetProtocolId()
						   	, *ObjectReference.ToString()
						   	, *AccessOverride.ToString()
						   );
}

//------------------------------------------------------------------------
// FNetDynamicComponentCreationHeader
//------------------------------------------------------------------------

bool FNetDynamicComponentCreationHeader::Serialize(const FCreationHeaderContext& Context) const
{
	if (!Super::Serialize(Context))
	{
		return false;
	}

	AccessOverride.Serialize(Context.Serialization.GetBitStreamWriter());
	return true;
}

bool FNetDynamicComponentCreationHeader::Deserialize(const FCreationHeaderContext& Context)
{
	if (!Super::Deserialize(Context))
	{
		return false;
	}

	AccessOverride.Deserialize(Context.Serialization.GetBitStreamReader());
	return true;
}

FString FNetDynamicComponentCreationHeader::ToString() const
{
	return FString::Printf(TEXT("\n\tFNetDynamicComponentCreationHeader (ProtocolId:0x%x):\n\t"
								"TemplateReference=%s\n\t"
								"OuterReference=%s\n\t"
								"bUsePersistenLevel=%u\n\t"
								"bOuterIsTransientLevel=%u\n\t"
								"bOuterIsRootObject=%u\n\t"
								"AccessOverride=%s\n\t")
						   , GetProtocolId()
						   , *TemplateReference.ToString()
						   , *OuterReference.ToString()
						   , bUsePersistentLevel
						   , bOuterIsTransientLevel
						   , bOuterIsRootObject
						   , *AccessOverride.ToString()
						   );
}

} // end namespace UE::Net

//------------------------------------------------------------------------


namespace UE::Net::Private
{
	static bool bMarkForGarbageComponent = true;
	static FAutoConsoleVariableRef CVarMarkForGarbageComponent(
		TEXT("Entity.Net.MarkForGarbageComponent"),
		bMarkForGarbageComponent,
		TEXT("When false we stop marking for garbage dynamic replicated components when they are no longer relevant to a client."),
		ECVF_Default);


	static FName ComponentFactoryName(TEXT("NetComponentFactory"));
};

FName UNetComponentFactory::GetFactoryName()
{
	return UE::Net::Private::ComponentFactoryName;
}

UNetObjectFactory::FInstantiateResult UNetComponentFactory::InstantiateReplicatedObjectFromHeader(const FInstantiateContext& Context, const UE::Net::FNetObjectCreationHeader* Header)
{
	using namespace UE::Net;

	check(Context.IsSubObject());

	// Find the entity bound to this object
	verse::entity* Entity = Cast<verse::entity>(Bridge->GetReplicatedObject(Context.RootObjectOfSubObject));
	if (!Entity)
	{
		FInstantiateResult InstantiateResult;
		if (UE_LOG_ACTIVE(LogNetEntity, Error))
		{
			const FString RootHandleStr = Context.RootObjectOfSubObject.ToString();
			UE_LOGF(LogNetEntity, Error, "%s Component: %ls cannot find the entity: %ls it is attached to.", __FUNCTION__, *Context.Handle.ToString(), *RootHandleStr);
			InstantiateResult.FailureDiagnosticMessage = FString::Printf(TEXT("Root entity not found. RootHandle: %s"), *RootHandleStr);
		}

		ensure(false);

		return InstantiateResult;
	}

	auto OnComponentInstantiated = [](verse::component* ReplicatedComponent)
	{
		FComponentNetworkAccess::OnNetAttach(ReplicatedComponent);
	};
	
	const FNetBaseSubObjectCreationHeader* BaseHeader = static_cast<const FNetBaseSubObjectCreationHeader*>(Header);

	// For static components
	if (!BaseHeader->IsDynamic())
	{
		const FNetStaticComponentCreationHeader* ComponentHeader = static_cast<const FNetStaticComponentCreationHeader*>(BaseHeader);

		// Find the stable object
		UObject* StableObject = Bridge->ResolveObjectReference(ComponentHeader->ObjectReference, Context.ResolveContext);
		if (StableObject == nullptr || IsValid(StableObject) == false)
		{
			FInstantiateResult ErrorResult;
			if (UE_LOG_ACTIVE(LogNetEntity, Error))
			{
				const FString ObjectReferenceStr = Bridge->DescribeObjectReference(ComponentHeader->ObjectReference, Context.ResolveContext);
				UE_LOGF(LogNetEntity, Error, "%s %ls: Failed to find stable component from reference: %ls | Entity: %ls",
					__FUNCTION__, *Context.Handle.ToString(), *ObjectReferenceStr, *GetNameSafe(Entity));

				// If we got an invalid object trigger an ensure because this means something is very wrong.
				ensureMsgf(StableObject == nullptr, TEXT("Received an invalid object via reference: %s"), *ObjectReferenceStr);

				ErrorResult.FailureDiagnosticMessage = FString::Printf(TEXT("Stable component not found. Reference: %s"), *ObjectReferenceStr);
			}
			else
			{
				// Still ensure even if LogIris Error is disabled.
				ensureMsgf(StableObject == nullptr, TEXT("Received an invalid object via reference: %s"), *Bridge->DescribeObjectReference(ComponentHeader->ObjectReference, Context.ResolveContext));
			}
			return ErrorResult;
		}

		const TSubclassOf<verse::component> ComponentClass = StableObject->GetClass();
		if (ComponentClass.Get() == nullptr)
		{
			FInstantiateResult ErrorResult;
			if (UE_LOG_ACTIVE(LogNetEntity, Error))
			{
				const FString ComponentStr = GetNameSafe(StableObject);
				const FString ComponentClassStr = GetNameSafe(StableObject->GetClass());
				UE_LOGF(LogNetEntity, Error, "%s %ls: stable component: %ls of class: %ls is not derived from verse::component.", __FUNCTION__, *Context.Handle.ToString(), *ComponentStr, *ComponentClassStr);
				ErrorResult.FailureDiagnosticMessage = FString::Printf(TEXT("Stable component not derived from verse::component. Component: %s, ComponentClass: %s"), *ComponentStr, *ComponentClassStr);
			}

			ensure(false);

			return ErrorResult;
		}

		verse::component* StableComponent = CastChecked<verse::component>(StableObject);

		// Look if a component of this type already exists in the entity
		const TSubclassOf<verse::component> KeyClass = verse::component::GetComponentKeyType(ComponentClass);	
		verse::component* CompatibleComponent = Entity->GetComponentByType(KeyClass);
		if (CompatibleComponent && CompatibleComponent != StableComponent)
		{
			ensureMsgf(IsValid(CompatibleComponent), TEXT("Invalid component held by entity: %s of key class: %s"), *GetNameSafe(Entity), *GetNameSafe(KeyClass));

			UE_LOGF(LogNetEntity, Verbose, "%s %ls: Found compatible component: %ls of key class: %ls in Entity: %ls. Removing component using handle: %ls to allow %ls to be added.", __FUNCTION__, *Context.Handle.ToString(), *GetNameSafe(CompatibleComponent), *GetNameSafe(KeyClass), *Bridge->PrintObjectFromNetRefHandle(Context.RootObjectOfSubObject), *Bridge->PrintObjectFromNetRefHandle(Bridge->GetReplicatedRefHandle(CompatibleComponent)), *GetNameSafe(StableComponent));

			CompatibleComponent->RemoveFromEntity();
		}

		UE_LOGF(LogNetEntity, Verbose, "UNetComponentFactory::InstantiateReplicatedObjectFromHeader %ls: Attached to stable component: '%ls(0x%p)' in Entity: '%ls(0x%p)'.",
			*Context.Handle.ToString(),
			*GetNameSafe(StableComponent), StableComponent,
			*GetNameSafe(Entity), Entity);

		ComponentHeader->AccessOverride.ApplyTo(StableComponent);
		OnComponentInstantiated(StableComponent);
		
		// Attach to this stable component
		return FInstantiateResult
		{
			.Instance = StableComponent,
			.Flags = EReplicationBridgeCreateNetRefHandleResultFlags::ShouldCallSubObjectCreatedFromReplication,
		};
	}

	// Dynamic object header
	const FNetDynamicComponentCreationHeader* ComponentHeader = static_cast<const FNetDynamicComponentCreationHeader*>(BaseHeader);

	// Load the template from the reference
	UObject* Template = Bridge->ResolveObjectReference(ComponentHeader->TemplateReference, Context.ResolveContext);
	if (!Template)
	{
		FInstantiateResult ErrorResult;
		if (UE_LOG_ACTIVE(LogNetEntity, Error))
		{
			const FString TemplateReferenceStr = Bridge->DescribeObjectReference(ComponentHeader->TemplateReference, Context.ResolveContext);
			UE_LOGF(LogNetEntity, Error, "%s Unable to resolve template: %ls, cannot instantiate dynamic component: %ls", __FUNCTION__, *TemplateReferenceStr, *Context.Handle.ToString());
			ErrorResult.FailureDiagnosticMessage = FString::Printf(TEXT("Dynamic component template not found. TemplateReference: %s"), *TemplateReferenceStr);
		}

		ensure(Template);
		return ErrorResult;
	}

	// Use the template's class to find compatible components.
	const TSubclassOf<verse::component> ComponentClass = Template->GetClass();

	// If the template class is not derived from verse::component
	if (ComponentClass.Get() == nullptr)
	{
		FInstantiateResult ErrorResult;
		if (UE_LOG_ACTIVE(LogNetEntity, Error))
		{
			const FString TemplateClassStr = GetNameSafe(Template->GetClass());
			UE_LOGF(LogNetEntity, Error, "%s resolved template: %ls of class: %ls but it isn't a verse::component subclass. Cannot instantiate %ls.", __FUNCTION__, *GetNameSafe(Template), *TemplateClassStr, *Context.Handle.ToString());
			ErrorResult.FailureDiagnosticMessage = FString::Printf(TEXT("Dynamic component template isn't a verse::component subclass. TemplateClass: %s"), *TemplateClassStr);
		}

		ensure(Template->GetClass()->IsChildOf<verse::component>());
		return ErrorResult;
	}

	// Look if a component of this type already exists in the entity
	TSubclassOf<verse::component> KeyClass = verse::component::GetComponentKeyType(ComponentClass);
	if (verse::component* ExistingComponent = Entity->GetComponentByType(KeyClass))
	{
		// Make sure the component is of the exact same class as the template
		bool bIsAttachable = ExistingComponent->IsA(ComponentClass);

		// Make sure the existing component was not already replicated and attached to a different handle.
		bIsAttachable = bIsAttachable && (Bridge->GetReplicatedRefHandle(ExistingComponent).IsValid() == false);

		// Attach to this compatible component instead of creating a new one
		if (bIsAttachable)
		{
			UE_LOGF(LogNetEntity, Verbose, "%s %ls: Found existing component: %ls of class: %ls in Entity: %ls. Reusing it instead of spawning a new component", __FUNCTION__, *Context.Handle.ToString(), *GetNameSafe(ExistingComponent), *GetNameSafe(ComponentClass), *Bridge->PrintObjectFromNetRefHandle(Context.RootObjectOfSubObject));

			ComponentHeader->AccessOverride.ApplyTo(ExistingComponent);
			OnComponentInstantiated(ExistingComponent);

			return FInstantiateResult
			{
				.Instance = ExistingComponent,
				.Template = Template, // Force the template to be used as the default init state source. It's possible GetArchetype() will be different then the template
				.Flags = EReplicationBridgeCreateNetRefHandleResultFlags::AllowDestroyInstanceFromRemote, // Ask replication system to destroy this object.
			};
		}
		
		// This similar component should be detached soon. Remove it from the entity here so the new component can be added in NetEntityFactory::SubObjectCreatedFromReplication
		UE_LOGF(LogNetEntity, Verbose, "%s removing component: %ls mapped to: %ls to make way for %ls of class: %ls in entity: %ls", __FUNCTION__, *GetNameSafe(ExistingComponent), ToCStr(Bridge->GetReplicatedRefHandle(ExistingComponent).ToString()), *Context.Handle.ToString(), *GetNameSafe(ComponentClass), *Bridge->PrintObjectFromNetRefHandle(Context.RootObjectOfSubObject));

		ExistingComponent->RemoveFromEntity();
	}

	UE_LOGF(LogNetEntity, Verbose, "UNetComponentFactory::InstantiateReplicatedObjectFromHeader %ls: Spawning new component of class: %ls in Entity: %ls.",
		*Context.Handle.ToString(),
		*GetNameSafe(ComponentClass),
		*Bridge->PrintObjectFromNetRefHandle(Context.RootObjectOfSubObject));

	const FInstantiateResult Result = Super::InstantiateReplicatedObjectFromHeader(Context, Header);
	if (Result.Instance)
	{
		verse::component* NewComponent = CastChecked<verse::component>(Result.Instance);
		ComponentHeader->AccessOverride.ApplyTo(NewComponent);
		OnComponentInstantiated(NewComponent);
	}

	return Result;
}

void UNetComponentFactory::DetachedFromReplication(const FDetachContext& Context, const TOptional<FSubObjectDetachContext>& SubObjectContext)
{
	using namespace UE::Net;

	if (!SubObjectContext.IsSet())
	{
		ensureMsgf(false, TEXT("The SubObjectContext should always exist for the NetComponentFactory"));
		return;
	}

	UE_LOGF(LogNetEntity, Verbose, "%s for %ls in entity: %ls | Reason: %ls", __FUNCTION__, *GetNameSafe(Context.DetachedInstance), *GetNameSafe(SubObjectContext->RootObject), LexToString(Context.Reason));

	if (!Context.DetachedInstance)
	{
		// If the instance was already detached, nothing to do
		return;
	}

	if (Context.Reason == EDetachReason::TornOff)
	{
		// Don't do anything to the component if it is TornOff.
		return;
	}

	verse::component* DetachedComponent = CastChecked<verse::component>(Context.DetachedInstance);
	FComponentNetworkAccess::OnNetDetach(DetachedComponent);

	if (verse::entity* Entity = DetachedComponent->GetEntity())
	{
		UE_LOGF(LogNetEntity, Verbose, "%s removing from entity: %ls", __FUNCTION__, *Bridge->PrintObjectFromNetRefHandle(Context.DetachedObjectHandle));
		DetachedComponent->RemoveFromEntity();
	}

	if (UE::Net::Private::bMarkForGarbageComponent)
	{
		// Have the NetSubObjectFactory deal with the actual destruction for now
		Super::DetachedFromReplication(Context, SubObjectContext);
	}
}

TUniquePtr<UE::Net::FNetObjectCreationHeader> UNetComponentFactory::CreateAndFillHeader(UE::Net::FNetRefHandle Handle)
{
	using namespace UE::Net;

	verse::component* Component = CastChecked<verse::component>(Bridge->GetReplicatedObject(Handle));
	if (!Component)
	{
		UE_LOGF(LogNetEntity, Error, "UNetComponentFactory::CreateAndFillHeader asked to replicate an invalid handle: %ls", *Handle.ToString());
		return nullptr;
	}

	FNetObjectReference ComponentRef = Bridge->GetOrCreateObjectReference(Component);

	// Static objects
	if (ComponentRef.GetRefHandle().IsStatic() || Component->IsNameStableForNetworking())
	{
		FNetObjectReference ClassRef = Bridge->GetOrCreateObjectReference(Component->GetClass());

		// Very little needed since we don't need to spawn the object on the remote.
		TUniquePtr<FNetStaticComponentCreationHeader> Header(new FNetStaticComponentCreationHeader);
		Header->ObjectReference = ComponentRef;
		Header->AccessOverride.FillFrom(Component);
		return Header;
	}
	// Dynamic objects
	else
	{
		TUniquePtr<FNetDynamicComponentCreationHeader> Header(new FNetDynamicComponentCreationHeader);
		if (Super::FillDynamicHeader(Header.Get(), Component, Handle))
		{
			Header->AccessOverride.FillFrom(Component);
			return Header;
		}
	}

	return nullptr;
}

TUniquePtr<UE::Net::FNetObjectCreationHeader> UNetComponentFactory::CreateAndDeserializeHeader(const UE::Net::FCreationHeaderContext& Context)
{
	using namespace UE::Net;

	FNetBitStreamReader* Reader = Context.Serialization.GetBitStreamReader();

	// Dynamic objects
	if (Reader->ReadBool())
	{
		TUniquePtr<FNetDynamicComponentCreationHeader> Header(new FNetDynamicComponentCreationHeader);
		Header->Deserialize(Context);
		return Header;
	}
	// Static objects
	else
	{
		TUniquePtr<FNetStaticComponentCreationHeader> Header(new FNetStaticComponentCreationHeader);
		Header->Deserialize(Context);
		return Header;
	}
}



