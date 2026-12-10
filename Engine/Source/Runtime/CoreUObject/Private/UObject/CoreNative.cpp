// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UObject/CoreNative.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"
#include "UObject/Class.h"
#include "UObject/LinkerLoad.h"
#include "UObject/ObjectInstancingGraph.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#include "Misc/PackageName.h"
#include "Misc/RuntimeErrors.h"
#include "UObject/DynamicDelegatePayload.h"
#include "UObject/Stack.h"
#include "UObject/OverridableManager.h"
#include "UObject/PropertyBagRepository.h"
#include "UObject/UObjectHash.h"
#include "VerseVM/VVMVerseClass.h"
#include "VerseVM/VVMVerseHangDetection.h"

#if WITH_EDITORONLY_DATA
#include "UObject/InstanceDataObjectUtils.h"
#include "Serialization/PropertyLocalizationDataGathering.h"
#include "StructUtils/InstancedStruct.h"
#endif	// WITH_EDITORONLY_DATA

void UClassRegisterAllCompiledInClasses();
bool IsInAsyncLoadingThreadCoreUObjectInternal();
bool IsAsyncLoadingCoreUObjectInternal();
void SuspendAsyncLoadingInternal();
void ResumeAsyncLoadingInternal();
bool IsAsyncLoadingSuspendedInternal();
bool IsAsyncLoadingMultithreadedCoreUObjectInternal();
ELoaderType GetLoaderTypeInternal();

// CoreUObject module. Handles UObject system pre-init (registers init function with Core callbacks).
class FCoreUObjectModule : public FDefaultModuleImpl
{
public:
	static void RouteRuntimeMessageToBP(ELogVerbosity::Type Verbosity, const ANSICHAR* FileName, int32 LineNumber, const FText& Message)
	{
#if UE_RAISE_RUNTIME_ERRORS && !NO_LOGGING
		check((Verbosity == ELogVerbosity::Error) || (Verbosity == ELogVerbosity::Warning));
		UE::Logging::DynamicLog(FileName, LineNumber, LogScript, Verbosity, /*ProgramCounter*/ nullptr, "%s(%d): Runtime %s: \"%ls\"", FileName, LineNumber, (Verbosity == ELogVerbosity::Error) ? "Error" : "Warning", *Message.ToString());
#endif
		FFrame::KismetExecutionMessage(*Message.ToString(), Verbosity);
	}

#if UE_TRACK_ENSURE_OVERHEAD_DURING_SCRIPTS
	static void HandleEnsureFailed(const ANSICHAR* /*Expr*/, const ANSICHAR* /*File*/, int32 /*Line*/, const TCHAR* /*Msg*/, const TCHAR* /*CombinedErrorMsg*/)
	{
		VerseHangDetection::EndOverheadScope();
	}
#endif // UE_TRACK_ENSURE_OVERHEAD_DURING_SCRIPTS

	virtual void StartupModule() override
	{
#if UE_USE_DYNAMIC_DELEGATE_PAYLOADS
		RegisterDynamicDelegatePayloadCallbacks();
#endif

		// Register all classes that have been loaded so far. This is required for CVars to work.		
		UClassRegisterAllCompiledInClasses();

		void InitUObject();
		FCoreDelegates::OnInit.AddStatic(InitUObject);

		// Substitute Core version of async loading functions with CoreUObject ones.
		IsInAsyncLoadingThread = &IsInAsyncLoadingThreadCoreUObjectInternal;
		IsAsyncLoading = &IsAsyncLoadingCoreUObjectInternal;
		SuspendAsyncLoading = &SuspendAsyncLoadingInternal;
		ResumeAsyncLoading = &ResumeAsyncLoadingInternal;
		IsAsyncLoadingSuspended = &IsAsyncLoadingSuspendedInternal;
		IsAsyncLoadingMultithreaded = &IsAsyncLoadingMultithreadedCoreUObjectInternal;
		GetLoaderType = &GetLoaderTypeInternal;

#if WITH_EDITORONLY_DATA
		FCoreDelegates::GetOnPostEngineInit().AddStatic(&RegisterCustomLocalizationDataGathering);
#endif

#if UE_TRACK_ENSURE_OVERHEAD_DURING_SCRIPTS
		// Register ensure handler for time tracking during script execution.
		FCoreDelegates::OnEnsureFailed.AddStatic(&FCoreUObjectModule::HandleEnsureFailed);
#endif // UE_TRACK_ENSURE_OVERHEAD_DURING_SCRIPTS

		// Register the script callstack callback to the runtime error logging
#if UE_RAISE_RUNTIME_ERRORS
		FRuntimeErrors::OnRuntimeIssueLogged.BindStatic(&FCoreUObjectModule::RouteRuntimeMessageToBP);
#endif

		// Make sure that additional content mount points can be registered after CoreUObject loads
		FPackageName::OnCoreUObjectInitialized();

#if UE_ENABLE_PRINT_SCRIPT_CALLSTACK
		FFrame::InitPrintScriptCallstack();
#endif
	}

#if WITH_EDITORONLY_DATA
	static void RegisterCustomLocalizationDataGathering()
	{
		{
			static const FAutoRegisterLocalizationDataGatheringCallback _(TBaseStructure<FInstancedStruct>::Get(),
				[](const FString& PathToParent, const UScriptStruct* Struct, const void* StructData, const void* DefaultStructData, FPropertyLocalizationDataGatherer& PropertyLocalizationDataGatherer, const EPropertyLocalizationGathererTextFlags GatherTextFlags)
			{
				const FInstancedStruct* ThisInstance = static_cast<const FInstancedStruct*>(StructData);
				const FInstancedStruct* DefaultInstance = static_cast<const FInstancedStruct*>(DefaultStructData);

				PropertyLocalizationDataGatherer.GatherLocalizationDataFromStruct(PathToParent, Struct, StructData, DefaultStructData, GatherTextFlags);

				if (const UScriptStruct* StructTypePtr = ThisInstance->GetScriptStruct())
				{
					const uint8* DefaultInstanceMemory = nullptr;
					if (DefaultInstance)
					{
						// Types must match
						if (StructTypePtr == DefaultInstance->GetScriptStruct())
						{
							DefaultInstanceMemory = DefaultInstance->GetMemory();
						}
					}

					PropertyLocalizationDataGatherer.GatherLocalizationDataFromStructWithCallbacks(PathToParent + TEXT(".StructInstance"), StructTypePtr, ThisInstance->GetMemory(), DefaultInstanceMemory, GatherTextFlags);
				}
			});
		}
	}
#endif
};
IMPLEMENT_MODULE( FCoreUObjectModule, CoreUObject );

// if we are not using compiled in natives, we still need this as a base class for intrinsics
#if !USE_COMPILED_IN_NATIVES
COREUOBJECT_API UClass* Z_Construct_UClass_UObject(ETypeConstructPhase);
extern FClassRegistrationInfo Z_Registration_Info_UClass_UObject;
UClass* Z_Construct_UClass_UObject(ETypeConstructPhase)
{
	if (!Z_Registration_Info_UClass_UObject.OuterSingleton)
	{
		Z_Registration_Info_UClass_UObject.OuterSingleton = UObject::StaticClass();
		UObjectForceRegistration(Z_Registration_Info_UClass_UObject.OuterSingleton);
		Z_Registration_Info_UClass_UObject.OuterSingleton->StaticLink();
	}
	check(Z_Registration_Info_UClass_UObject.OuterSingleton->GetClass());
	return Z_Registration_Info_UClass_UObject.OuterSingleton;
}
IMPLEMENT_CLASS(UObject, 0);
#endif

static TAutoConsoleVariable<bool> CVarEnableLinkerPatchingForReinstancedExports(
	TEXT("s.EnableLinkerPatchingForReinstancedExports"),
	true,
	TEXT("Enable/disable linker patching of existing exports that get moved aside during deferred subobject instancing on load.")
);

static TAutoConsoleVariable<bool> CVarEnableDiscardOfRebasedInstancedSubobjects(
	TEXT("s.EnableDiscardOfRebasedInstancedSubobjects"),
	true,
	TEXT("Enable/disable discarding a serialized subobject whose default object basis on the owner's archetype has changed type.")
);

static TAutoConsoleVariable<bool> CVarEnableDuplicateOfForeignDefaultSubobjects(
	TEXT("s.EnableDuplicateOfForeignDefaultSubobjects"),
	true,
	TEXT("Enable/disable duplicating a serialized reference to a default subobject archetype owned by an unrelated object graph.")
);

/*-----------------------------------------------------------------------------
	FObjectInstancingGraph.
-----------------------------------------------------------------------------*/

FObjectInstancingGraph::FObjectInstancingGraph(bool bDisableInstancing)
	: FObjectInstancingGraph(bDisableInstancing ? EObjectInstancingGraphOptions::DisableInstancing : EObjectInstancingGraphOptions::None)	
{
}

FObjectInstancingGraph::FObjectInstancingGraph(EObjectInstancingGraphOptions InOptions)
	: InstancingOptions(InOptions)
{
}

FObjectInstancingGraph::FObjectInstancingGraph( UObject* DestinationSubobjectRoot, EObjectInstancingGraphOptions InOptions)
	: InstancingOptions(InOptions)
{
	SetDestinationRoot(DestinationSubobjectRoot);
}

void FObjectInstancingGraph::SetDestinationRoot(UObject* DestinationSubobjectRoot, UObject* InSourceRoot /*= nullptr*/)
{
	DestinationRoot = DestinationSubobjectRoot;
	check(DestinationRoot);

	SourceRoot = InSourceRoot ? InSourceRoot : DestinationRoot->GetArchetype();
	check(SourceRoot);

	// add the subobject roots to the Source -> Destination mapping
	SourceToDestinationMap.Add(SourceRoot, DestinationRoot);
	DestinationToSourceMap.Add(DestinationRoot, SourceRoot);

	bCreatingArchetype = DestinationSubobjectRoot->HasAnyFlags(RF_ArchetypeObject);
	if (DestinationSubobjectRoot->GetPackage()->HasAnyPackageFlags(PKG_Cooked))
	{
		//We are never updating archetypes when loading cooked packages,
		//and we can't safely run the reconstruct logic with UObject destruction from the async loading thread.
		//Make sure to never reconstruct found existing destination subobjects in cooked packages,
		//they should always have been created from the correct up-to-date template already.
		bCreatingArchetype = false;
	}

	#if WITH_EDITORONLY_DATA
	if (UE::IsInstanceDataObject(DestinationRoot))
	{
		const UClass* DestinationRootClass = DestinationRoot->GetClass();

		for (const FProperty* Property = DestinationRootClass->RefLink; Property; Property = Property->NextRef)
		{
			if (UE::IsPropertyLoose(Property))
			{
				AddPropertyToSubobjectExclusionList(Property);
			}
		}
	}
	#endif
}

UObject* FObjectInstancingGraph::GetDestinationObject(UObject* SourceObject)
{
	check(SourceObject);
	return SourceToDestinationMap.FindRef(SourceObject);
}

bool FObjectInstancingGraph::IsMappingIdentical(const FObjectInstancingGraph& Other) const
{
	checkf(SourceToDestinationMap.Num() == DestinationToSourceMap.Num(), TEXT("Assuming the 2 maps count is equal"));

	if (SourceToDestinationMap.Num() != Other.SourceToDestinationMap.Num() ||
		DestinationToSourceMap.Num() != Other.DestinationToSourceMap.Num() )
	{
		return false;
	}

	for (const auto& Pair : SourceToDestinationMap)
	{
		if (Other.DestinationToSourceMap.FindRef(Pair.Value) != Pair.Key)
		{
			return false;
		}
	}

	return true;
}

UObject* FObjectInstancingGraph::GetInstancedSubobject( UObject* SourceSubobject, UObject* CurrentValue, UObject* CurrentObject, EInstancePropertyValueFlags Flags )
{
	checkSlow(SourceSubobject);

	const bool bDoNotCreateNewInstance = !!(Flags & EInstancePropertyValueFlags::DoNotCreateNewInstance);
	const bool bAllowSelfReference     = !!(Flags & EInstancePropertyValueFlags::AllowSelfReference);

	UObject* InstancedSubobject = INVALID_OBJECT;

	if ( SourceSubobject != nullptr && CurrentValue != nullptr && !CurrentValue->IsIn(CurrentObject))
	{
		const bool bAllowedSelfReference = bAllowSelfReference && SourceSubobject == SourceRoot;

		bool bShouldInstance = bAllowedSelfReference || SourceSubobject->IsIn(SourceRoot);
		if ( !bShouldInstance && CurrentValue->GetOuter() == CurrentObject->GetArchetype() )
		{
			// this code is intended to catch cases where SourceRoot contains subobjects assigned to instanced object properties, where the subobject's class
			// contains subobjects, and the class of the subobject is outside of the inheritance hierarchy of the SourceRoot, for example, a weapon
			// class which contains UIObject subobject definitions in its defaultproperties, where the property referencing the UIObjects is marked instanced.
			bShouldInstance = true;

			// if this case is triggered, ensure that the CurrentValue of the subobject property is still pointing to the template subobject.
			check(SourceSubobject == CurrentValue);
		}

		if ( bShouldInstance )
		{
			// If the CurrentValue is within the SourceRoot, lets use it to instantiate as it must have come from the merge result of the serialization
			const bool bIsInstantiatingSubObjectForOverridableSerialization = SourceSubobject && FOverridableManager::Get().NeedSubObjectTemplateInstantiation(SourceSubobject);
			if (bIsInstantiatingSubObjectForOverridableSerialization && SourceSubobject != CurrentValue && CurrentValue->IsIn(SourceRoot))
			{
				SourceSubobject = CurrentValue;
			}

			// search for the unique subobject instance that corresponds to this subobject template
			InstancedSubobject = GetDestinationObject(SourceSubobject);
			if ( InstancedSubobject == nullptr )
			{
				if (bDoNotCreateNewInstance)
				{
					InstancedSubobject = INVALID_OBJECT; // leave it unchanged
				}
				else
				{
					// if the Outer for the subobject currently assigned to this property is the same as the object that we're instancing subobjects for,
					// the subobject does not need to be instanced; otherwise, there are two possiblities:
					// 1. CurrentValue is a template and needs to be instanced
					// 2. CurrentValue is an instanced subobject, in which case it should already be in InstanceGraph, UNLESS the subobject was created
					//		at runtime (editinline export properties, for example).  If that is the case, CurrentValue will be an instance that is not linked
					//		to the subobject template referenced by CurrentObject's archetype, and in this case, we also don't want to re-instance the subobject template

					const bool bIsRuntimeInstance = CurrentValue != SourceSubobject && CurrentValue->GetOuter() == CurrentObject;
					if (bIsRuntimeInstance )
					{
						InstancedSubobject = CurrentValue; 
					}
					else
					{
						// If the subobject template is relevant in this context(client vs server vs editor), instance it.
						const bool bShouldLoadForClient = SourceSubobject->NeedsLoadForClient();
						const bool bShouldLoadForServer = SourceSubobject->NeedsLoadForServer();
						const bool bShouldLoadForEditor = ( GIsEditor && ( bShouldLoadForClient || !CurrentObject->RootPackageHasAnyFlags(PKG_PlayInEditor) ) );
						const bool bShouldLoadForStandalone = (!GIsEditor && !GIsClient && !GIsServer);

						if ( (GIsClient && bShouldLoadForClient) || (GIsServer && bShouldLoadForServer) || bShouldLoadForEditor || bShouldLoadForStandalone )
						{
							// this is the first time the instance corresponding to SourceSubobject has been requested

							// get the object instance corresponding to the source subobject's Outer - this is the object that
							// will be used as the Outer for the destination subobject
							UObject* SubobjectOuter = GetDestinationObject(SourceSubobject->GetOuter());

							// If the subobject template is owned directly by CurrentObject's archetype (e.g. a class-default subobject referenced by an
							// instance that never received its own copy), the archetype has no mapping in a graph that was rooted on a non-CDO template.
							// This mirrors the bShouldInstance fallback above - the correct destination outer for the new copy is CurrentObject itself.
							if (SubobjectOuter == nullptr && SourceSubobject->GetOuter() == CurrentObject->GetArchetype())
							{
								SubobjectOuter = CurrentObject;
							}

							// In the event we're templated off a deep nested UObject hierarchy, with several links to objects nested in the object
							// graph, it's entirely possible that we'll encounter UObjects that we haven't yet discovered and instanced a copy of their
							// outer.  In that case - we need to go ahead and instance that outer.
							if ( SubobjectOuter == nullptr )
							{
								SubobjectOuter = GetInstancedSubobject(SourceSubobject->GetOuter(), SourceSubobject->GetOuter(), CurrentObject, Flags);

								checkf(SubobjectOuter && SubobjectOuter != INVALID_OBJECT, TEXT("No corresponding destination object found for '%s' while attempting to instance subobject '%s'"), *SourceSubobject->GetOuter()->GetFullName(), *SourceSubobject->GetFullName());

								// Constructing the outer may have also instanced this subobject - avoid reconstructing it again with the same archetype.
								InstancedSubobject = GetDestinationObject(SourceSubobject);
								if (InstancedSubobject != nullptr)
								{
									return InstancedSubobject;
								}
							}

							FName SubobjectName = SourceSubobject->GetFName();

							// If a property serialized a reference to an instanced subobject and it is not type-compatible with the default value that the
							// serializing (owner) object should be referencing at this point on load, the serialized object needs to be verified against
							// the value the instancing graph will use during subobject instancing, which gets deferred until PostLoadSubobjects() on load.
							UObject* ExistingObject = nullptr;
							if (IsLoadingObject()
								&& CurrentValue == SourceSubobject
								&& SubobjectOuter->GetClass()->HasAnyClassFlags(CLASS_CompiledFromBlueprint)
								&& (FOverridableManager::Get().IsEnabled(SubobjectOuter)
									|| SubobjectOuter->GetClass()->ShouldUseDynamicSubobjectInstancing()))
							{
								// Look for an existing instance with the same name at the outer scope. If we find one, we can infer that it's a subobject
								// that has not been explicitly overridden, but that was serialized on save as a default-instanced subobject. In that case,
								// we need to check the object's type against the type that we're about to instance below. If there's a mismatch, rename
								// the existing object out of the way, as subobject recycling will assert in that case. Any serialized data will be lost.
								ExistingObject = StaticFindObjectFast(nullptr, SubobjectOuter, SubobjectName);
								if (ExistingObject)
								{
									if (!ExistingObject->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad)
										&& SourceSubobject->IsA(ExistingObject->GetClass()))
									{
										if (SourceSubobject->GetClass() == ExistingObject->GetClass())
										{
											InstancedSubobject = ExistingObject;
										}
										else
										{
											// Use the serialized instance data to construct a new object of the correct source type.
											SourceSubobject = ExistingObject;
										}
									}
									else
									{
										// Keep the existing base name and scope in case some other property was overridden and serialized this reference.
										// If nothing else winds up referencing this object after load, the export will be garbage collected (which would
										// happen whether or not we renamed the object below - that is being done in order to free up the name for instancing).
										// Also, don't reset the linker as this object may still be pending load/PostLoad; this is handled by linker patching below.
										FName NewName = MakeUniqueObjectName(SubobjectOuter, ExistingObject->GetClass(), SubobjectName);
										ExistingObject->Rename(*NewName.ToString(), nullptr, REN_DoNotDirty | REN_NonTransactional | REN_DontCreateRedirectors | REN_AllowPackageLinkerMismatch);
									}
								}
							}

							// Don't search for the existing subobjects on Blueprint-generated classes. What we'll find is a subobject
							// created by the constructor which may not have all of its fields initialized to the correct value (which
							// should be coming from a blueprint).
							if (!SubobjectOuter->GetClass()->HasAnyClassFlags(CLASS_CompiledFromBlueprint))
							{
								InstancedSubobject = StaticFindObjectFast(nullptr, SubobjectOuter, SubobjectName);
							}

							if (InstancedSubobject && IsCreatingArchetype() && !InstancedSubobject->HasAnyFlags(RF_LoadCompleted))
							{
								// since we are updating an archetype, this needs to reconstruct as that is the mechanism used to copy properties
								// it will destroy the existing object and overwrite it
								InstancedSubobject = nullptr;
							}

							if (!InstancedSubobject)
							{
								// finally, create the subobject instance
								FStaticConstructObjectParameters Params(SourceSubobject->GetClass());
								Params.Outer = SubobjectOuter;
								Params.Name = SubobjectName;

								// Copy transient flags from template to avoid saving subobjects that shouldn't be saved
								EObjectFlags SourceFlagsToCopy = SourceSubobject->GetFlags() & (EObjectFlags)(RF_Transient | RF_TextExportTransient);
								Params.SetFlags = SubobjectOuter->GetMaskedFlags(RF_PropagateToSubObjects) | SourceFlagsToCopy;
								Params.Template = SourceSubobject;
								Params.bCopyTransientsFromClassDefaults = true;
								Params.InstanceGraph = this;
								InstancedSubobject = StaticConstructObject_Internal(Params);
							}

							// Patch the subobject into the export table when replacing an existing object while loading
							if (IsLoadingObject() && ExistingObject
								&& ExistingObject != InstancedSubobject
								&& CVarEnableLinkerPatchingForReinstancedExports.GetValueOnAnyThread())
							{
								if (FLinkerLoad* Linker = ExistingObject->GetLinker())
								{
									// This should only be happening on the game thread or for outer objects that are still in the construction loading phase.
									check(IsInGameThread() || (IsInAsyncLoadingThread() && SubobjectOuter->HasAnyInternalFlags(EInternalObjectFlags::AsyncLoadingPhase1)));

									// Acquire the linker's mutex first in case this is an async load
									UE::TUniqueLock LinkerLock(Linker->Mutex);
									Linker->PRIVATE_PatchNewObjectIntoExport(ExistingObject->GetLinkerIndex(), InstancedSubobject);
								}
							}
						}
					}
				}
			}
			else if ( IsLoadingObject() && InstancedSubobject->GetClass()->HasAnyClassFlags(CLASS_HasInstancedReference) )
			{
				/* When loading an object from disk, in some cases we have a subobject which has a reference to another subobject in DestinationObject which
					wasn't serialized and hasn't yet been instanced.  For example, the PointLight class declared two component templates:

						Begin DrawLightRadiusComponent0
						End
						Components.Add(DrawLightRadiusComponent0)

						Begin MyPointLightComponent
							SomeProperty=DrawLightRadiusComponent
						End
						LightComponent=MyPointLightComponent

					The components array will be processed by UClass::InstanceSubobjectTemplates after the LightComponent property is processed.  If the instance
					of DrawLightRadiusComponent0 that was created during the last session (i.e. when this object was saved) was identical to the component template
					from the PointLight class's defaultproperties, and the instance of MyPointLightComponent was serialized, then the MyPointLightComponent instance will
					exist in the InstanceGraph, but the instance of DrawLightRadiusComponent0 will not.  To handle this case and make sure that the SomeProperty variable of
					the MyPointLightComponent instance is correctly set to the value of the DrawLightRadiusComponent0 instance that will be created as a result of calling
					InstanceSubobjectTemplates on the PointLight actor from ConditionalPostLoad, we must call ConditionalPostLoad on each existing component instance that we
					encounter, while we still have access to all of the component instances owned by the PointLight.
				*/
				InstancedSubobject->ConditionalPostLoadSubobjects(this);
			}
		}
	}

	return InstancedSubobject;
}


UObject* FObjectInstancingGraph::InstancePropertyValue(UObject* SubObjectTemplate, TNotNull<UObject*> CurrentValue, TNotNull<UObject*> Owner, EInstancePropertyValueFlags Flags)
{
	bool bCausesInstancing   = !!(Flags & EInstancePropertyValueFlags::CausesInstancing);
	bool bAllowSelfReference = !!(Flags & EInstancePropertyValueFlags::AllowSelfReference);

	UObject* CurrentSourceRoot = SourceRoot;

	// A serialized reference may no longer be based on the default subobject that the owner's archetype holds for this property. In that case,
	// we discard it and revert to the default value so that instancing resolves to the subobject's archetype and instances a new copy from it.
	// Note that when dynamic instancing is enabled, we rely on the current value to determine whether or not instancing should occur. For that
	// reason we do this check first so that we have the right context for the current value below.
	if (ShouldDiscardCurrentValue(SubObjectTemplate, CurrentValue, Owner, Flags))
	{
		UE_LOGF(LogUObjectGlobals, Warning,
			"Discarding the serialized subobject %ls because its archetype no longer resolves to its current default subobject basis %ls.\n"
			"The object will be replaced with a new instance of type %ls on load - any data that was serialized with the discarded object will be lost.\n"
			"Resaving %ls will remove this warning and permanently discard the serialized subobject, along with any overridden values it may have saved.",
			*CurrentValue->GetFullName(),
			*SubObjectTemplate->GetFullName(),
			*SubObjectTemplate->GetClass()->GetName(),
			*CurrentValue->GetOutermost()->GetPathName());

		CurrentValue = SubObjectTemplate;
	}
	else
	{
		// A serialized value might reference a subobject template that belongs to an unrelated object graph (e.g. - a value that was copied between
		// objects without being instanced, or serialized before a change to the owner's class). Templates that cause instancing are generally treated
		// as immutable, so an owner left referencing one ends up sharing it with every other object that does, which can lead to undefined behavior
		// at runtime, since the property was expected to hold its own copy of the template.
		//
		// If instancing would not otherwise replace the value with a unique instance of the owner archetype's basis, we duplicate the referenced
		// template into the object graph to simulate instancing, to ensure that the owner ends up referencing its own unique copy of the template.
		//
		// As with the discard case, note that when dynamic instancing is enabled, we rely on the current value to determine whether or not instancing
		// should occur. We check it first here, ahead of that analysis, because a foreign template reference would neither cause instancing nor be
		// resolved through the owner's archetype, and would otherwise fall through those checks and fail to be instanced, leaving the value as-is.
		if (ShouldDuplicateCurrentValue(SubObjectTemplate, CurrentValue, Owner, Flags))
		{
			UE_LOGF(LogUObjectGlobals, Warning,
				"Duplicating %ls because this object cannot be referenced from %ls.\n"
				"Resaving %ls will remove this warning and make the fixup permanent.",
				*CurrentValue->GetPathName(),
				*Owner->GetPathName(),
				*Owner->GetPackage()->GetPathName());

			UObject* DuplicateValue = DuplicateCurrentValue(CurrentValue, Owner);
			return DuplicateValue;
		}
	}

	if (CurrentValue->GetClass()->HasAnyClassFlags(CLASS_DefaultToInstanced))
	{
		bCausesInstancing = true; // these are always instanced no matter what
	}
	else if (!bCausesInstancing && !bAllowSelfReference && Owner->GetClass()->ShouldUseDynamicSubobjectInstancing())
	{
		// Dynamic instancing means that we'll analyze the current value to determine how instancing should proceed. At
		// construction time for example, the current value will have been initialized to the value from the default data
		// object, so in that case we'll compare that value against the owner's archetype to see if it should be instanced.
		// As an optimization, we only need to do this even if the Owner is the same as destination root during reinstantiation.
		if (Owner != DestinationRoot || GIsReinstancing)
		{
			// In this case, we're initializing an owner as a subgraph within the context of its outer destination root. If
			// the owner archetype does not exist within the outer object's source hierarchy, we need to adjust the source
			// root that we're using for analysis to match the archetype of the owner of the subgraph that we're instancing.
			if (UObject** SourceSubobjectPtr = DestinationToSourceMap.Find(Owner))
			{
				// We only need to adjust the source root if it falls outside of the current source object hierarchy.
				// This allows for subobjects to reference their outer chains back to their instance hierarchy's root.
				UObject* SourceSubobject = *SourceSubobjectPtr;
				if (!SourceSubobject->IsIn(SourceRoot))
				{
					while (SourceToDestinationMap.Contains(SourceSubobject))
					{
						CurrentSourceRoot = SourceSubobject;
						SourceSubobject = SourceSubobject->GetOuter();
					}
				}
			}
		}

		if (CurrentValue == CurrentSourceRoot)
		{
			// In this case, the current value was initialized to reference the source graph's root. The instancing
			// graph will already contain the mapping from the archetype source to the root instance, so we'll allow
			// instancing to proceed, where it will resolve the archetype and return the current root as the new value.
			bAllowSelfReference = true;

			// Must also set the flag here b/c it's required later on (unlike the instancing flag)
			Flags |= EInstancePropertyValueFlags::AllowSelfReference;
		}
		else if (CurrentValue->IsIn(CurrentSourceRoot))
		{
			// In this case, the current value was initialized from the default data to reference an archetype that's
			// exists within the source object graph. The instancing graph may not yet contain a mapping for this
			// archetype, so we allow instancing to proceed, where it will either construct a new instance under the
			// current owner, or return a reference to the instance that was already created for the source archetype.
			bCausesInstancing = true;
		}
		else if (CurrentValue->HasAllFlags(RF_ArchetypeObject)
				 && SubObjectTemplate && CurrentValue->GetOuter() == SubObjectTemplate->GetOuter()->GetClass()->GetDefaultObject())
		{
			// In this case, the source may have been instanced from class default data (e.g. a transient reference).
			// It is similar to the case above in that if the instancing graph does not yet contain a mapping for this
			// archetype, we'll allow instancing to proceed and construct a new instance under the current owner. But
			// in this scenario, the current value is referencing an archetype that's based outside of its source graph.
			bCausesInstancing = true;
		}
	}

	if (!IsSubobjectInstancingEnabled() || // if instancing is off
		(!bCausesInstancing && // or if this class isn't forced to be instanced and this var did not have the instance keyword
		!bAllowSelfReference)) // and this isn't a delegate
	{
		return CurrentValue; // not instancing
	}

	if (!!(InstancingOptions & EObjectInstancingGraphOptions::InstanceTemplatesOnly) && // if we're allowed to instance templates only
		!CurrentValue->IsTemplate()) // and the current value is not a template
	{
		return CurrentValue; // not instancing
	}

	UObject* NewValue = CurrentValue;

	// if the object we're instancing the subobjects for (Owner) has the current subobject's outer in its archetype chain, and its archetype has a nullptr value
	// for this subobject property it means that the archetype didn't instance its subobject, so we shouldn't either.

	if (SubObjectTemplate == nullptr && Owner->IsBasedOnArchetype(CurrentValue->GetOuter()))
	{
		NewValue = nullptr;
	}
	else
	{
		TGuardValue<UObject*> ScopedSourceRoot(SourceRoot, CurrentSourceRoot);

		if (SubObjectTemplate == nullptr )
		{
			// should only be here if our archetype doesn't contain this subobject property
			SubObjectTemplate = CurrentValue;
		}

		UObject* MaybeNewValue = GetInstancedSubobject(SubObjectTemplate, CurrentValue, Owner, Flags);
		if ( MaybeNewValue != INVALID_OBJECT )
		{
			NewValue = MaybeNewValue;
		}
	}
	return NewValue;
}

void FObjectInstancingGraph::AddNewObject(UObject* ObjectInstance, UObject* InArchetype /*= nullptr*/)
{
	if (HasDestinationRoot())
	{
		AddNewInstance(ObjectInstance, InArchetype);
	}
	else
	{
		SetDestinationRoot(ObjectInstance, InArchetype);
	}
}

void FObjectInstancingGraph::AddNewInstance(UObject* ObjectInstance, UObject* InArchetype /*= nullptr*/)
{
	checkf(HasDestinationRoot(), TEXT("Expecting the destination root to be set before calling this method"));

	if (ObjectInstance != nullptr)
	{
		UObject* SourceObject = InArchetype ? InArchetype : ObjectInstance->GetArchetype();
		check(SourceObject);

		SourceToDestinationMap.Add(SourceObject, ObjectInstance);
		DestinationToSourceMap.Add(ObjectInstance, SourceObject);
	}
}

void FObjectInstancingGraph::PrepopulateWithInstance(TNotNull<UObject*> ObjectInstance, TNotNull<UObject*> InArchetype)
{
	checkf(!HasDestinationRoot(), TEXT("Expecting destination root to NOT be set before calling method"));

	if (UObject** ExistingInstance = SourceToDestinationMap.Find(InArchetype))
	{
		ensureMsgf(ObjectInstance == *ExistingInstance, TEXT("An instance:%s(0x%p) already exist for the specified archetype:%s(0x%p), unable to add new instance %s(0x%p)"),
			*GetNameSafe(*ExistingInstance), *ExistingInstance,
			*GetNameSafe(InArchetype), NotNullGet(InArchetype),
			*GetNameSafe(ObjectInstance), NotNullGet(ObjectInstance));
	}
	else
	{
		SourceToDestinationMap.Add(InArchetype, ObjectInstance);
		DestinationToSourceMap.Add(ObjectInstance, InArchetype);
	}
}

void FObjectInstancingGraph::ResetForReuse(TNotNull<UObject*> OldObjectInstance, TArray<UObject*>& GarbageArchetypeInstances)
{
	// Reset all member so this graph can be reused
	SourceRoot = nullptr;
	DestinationRoot = nullptr;
	InstancingOptions = EObjectInstancingGraphOptions::None;
	bCreatingArchetype = false;
	bLoadingObject = false;
	// SourceToDestinationMap skipped for reuse
	// DestinationToSourceMap skipped for reuse
	SubobjectInstantiationExclusionList.Reset();

	auto RemoveInstanceFromMaps = [this](TNotNull<UObject*> ObjectInstanceToRemove)
	{
		UObject** FoundArchetype = DestinationToSourceMap.Find(ObjectInstanceToRemove);

		if (FoundArchetype)
		{
			check(*FoundArchetype);
			SourceToDestinationMap.Remove(*FoundArchetype);
			DestinationToSourceMap.Remove(ObjectInstanceToRemove);
		}
	};

	auto RemoveInstancesAndSubobjectFromMap = [this, RemoveInstanceFromMaps](TNotNull<UObject*> ObjectInstanceToRemove)
	{
		// Remove the old instance and its subobject from the map
		RemoveInstanceFromMaps(ObjectInstanceToRemove);
		ForEachObjectWithOuter(ObjectInstanceToRemove, [&RemoveInstanceFromMaps](UObject* OldSubObject)
		{
			RemoveInstanceFromMaps(OldSubObject);
		}, EGetObjectsFlags::IncludeNestedObjects);
	};

	RemoveInstancesAndSubobjectFromMap(OldObjectInstance);

	// Build a list of instances with a garbage archetype
	for (TMap<class UObject*, class UObject*>::TIterator It(SourceToDestinationMap); It; ++It)
	{
		if (It.Key()->HasAnyFlags(RF_MirroredGarbage))
		{
			GarbageArchetypeInstances.Add(It.Value());
			It.RemoveCurrent();
		}
	}

	// Remove those garbage archetypes
	for (UObject* InstanceToRemove : GarbageArchetypeInstances)
	{
		RemoveInstancesAndSubobjectFromMap(InstanceToRemove);
	}
}

void FObjectInstancingGraph::RetrieveObjectInstances( UObject* SearchOuter, TArray<UObject*>& out_Objects )
{
	if ( HasDestinationRoot() && SearchOuter != nullptr && (SearchOuter == DestinationRoot || SearchOuter->IsIn(DestinationRoot)) )
	{
		for ( TMap<UObject*,UObject*>::TIterator It(SourceToDestinationMap); It; ++It )
		{
			UObject* InstancedObject = It.Value();
			if ( InstancedObject->GetOuter() == SearchOuter )
			{
				out_Objects.AddUnique(InstancedObject);
			}
		}
	}
}

/**
 * Determines whether a serialized subobject reference should be discarded in favor of the default subobject that the owner's archetype
 * currently holds for the property, so that subobject instancing constructs a new instance from that basis instead of keeping the value.
 *
 * All subobject exports are expected to have been instanced from the default subobject that the owner's archetype holds for the property.
 * If it is not, then the default object that it was instanced from no longer exists (e.g. the type of the instantiation changed in the
 * owner's schema after the value had been saved), and any of its fields that were not explicitly serialized with it will no longer be
 * initialized from their original default values. Deferring to the archetype's value lets instancing construct a new instance of the type
 * that the archetype now holds, and enables all fields to be properly default-initialized based on the archetype's default instantiation.
 *
 * @todo - Needs a migration path to preserve any base data from the serialized object that is still compatible with the archetype's schema.
 * For now, reinstancing the referenced subobject will cause any base data overrides that were previously saved to also be discarded on load.
 */
bool FObjectInstancingGraph::ShouldDiscardCurrentValue(UObject* SubObjectTemplate, TNotNull<UObject*> CurrentValue, TNotNull<UObject*> Owner, EInstancePropertyValueFlags Flags) const
{
	if (!CVarEnableDiscardOfRebasedInstancedSubobjects.GetValueOnAnyThread())
	{
		return false;
	}

	// Restrict to loading paths where instancing is enabled to reconstruct the value from a reference to its archetype basis.
	// Any current value references to deferred export placeholders and object redirectors should now be resolved at this point.
	if (!IsLoadingObject() || !IsSubobjectInstancingEnabled())
	{
		return false;
	}

	// Restrict to instancing paths where discarding the current value would result in a new instance being constructed in its place.
	const bool bDoNotCreateNewInstances = !!(Flags & EInstancePropertyValueFlags::DoNotCreateNewInstance);
	const bool bIsInstancingTemplatesOnly = !!(InstancingOptions & EObjectInstancingGraphOptions::InstanceTemplatesOnly);
	if (bDoNotCreateNewInstances || bIsInstancingTemplatesOnly)
	{
		return false;
	}

	// We can ignore CDOs because construction is explicit and does not rely on archetypes to restore default subobject instantiations.
	if (Owner->HasAnyFlags(RF_ClassDefaultObject) || !Owner->HasAnyFlags(RF_WasLoaded))
	{
		return false;
	}

	// Restrict to non-native script owner types. Native types are constructed explicitly and do not rely on instancing.
	const UClass* OwnerClass = Owner->GetClass();
	if (!OwnerClass->HasAnyClassFlags(CLASS_CompiledFromBlueprint))
	{
		return false;
	}

	// Restrict to types that are enabled for dynamic instancing, or to paths that directly cause instancing on owners that are
	// also enabled for override serialization, where an instanced subobject relies on its archetype to initialize it as an export.
	//
	// Ex: We have native UHT 'Instanced' properties that are inherited by non-native Verse classes. These can have values injected
	// into them at compile time through a Verse class constructor. Since archetype instantiations are the basis for initialization,
	// it's possible those archetypes can change after instanced copies have already been serialized. Since the ptrs in those cases
	// are also explicitly serialized as overrides, we need to discard this value if the basis has changed, because they cannot be
	// fully re-initialized from the serialized data on load. In that case, we need the archetype basis to initialize its defaults.
	//
	// However, since fields that directly cause instancing are also inherited by legacy non-native BPs, we prevent them from being
	// discarded by additionally requiring the owner to be enabled for override serialization, which also depends on the archetype.
	const bool bCausesInstancing = !!(Flags & EInstancePropertyValueFlags::CausesInstancing);
	if (!OwnerClass->ShouldUseDynamicSubobjectInstancing()
		&& (!bCausesInstancing || !FOverridableManager::Get().IsEnabled(Owner)))
	{
		return false;
	}

	// We need a default subobject basis on the owner's archetype to fall back to. There's nothing to do if we're already referencing it.
	if (!SubObjectTemplate || !SubObjectTemplate->IsTemplate() || CurrentValue == SubObjectTemplate)
	{
		return false;
	}

	// The value should be a serialized export that was constructed directly within the current owner's scope (i.e. - exclude nested values).
	if (!CurrentValue->HasAnyFlags(RF_WasLoaded) || CurrentValue->GetOuter() != Owner)
	{
		return false;
	}

	// A placeholder-typed export is not a rebased instantiation; its type simply did not resolve on load, and the placeholder exists to keep the
	// serialized data intact until it does. Discarding it in favor of the archetype's basis would throw away the data it was created to preserve.
	if (UE::FPropertyBagRepository::IsPropertyBagPlaceholderObject(CurrentValue))
	{
		return false;
	}

	// If the owner's archetype has no match, or if the archetype resolves to a matching basis that we find at that scope, we are good to go.
	// Otherwise, if the archetype resolves to a different basis (e.g. CDO), we discard the current value and let instancing construct a new one.
	UObject* OwnerArchetype = Owner->GetArchetype();
	UObject* ArchetypeBasis = OwnerArchetype ? StaticFindObjectFast(UObject::StaticClass(), OwnerArchetype, CurrentValue->GetFName()) : nullptr;
	if (!ArchetypeBasis || CurrentValue->GetArchetype() == ArchetypeBasis)
	{
		return false;
	}

	return true;
}

bool FObjectInstancingGraph::ShouldDuplicateCurrentValue(UObject* SubObjectTemplate, TNotNull<UObject*> CurrentValue, TNotNull<UObject*> Owner, EInstancePropertyValueFlags Flags) const
{
	if (!CVarEnableDuplicateOfForeignDefaultSubobjects.GetValueOnAnyThread())
	{
		return false;
	}

	// Restrict to loading paths where instancing is enabled.
	if (!IsLoadingObject() || !IsSubobjectInstancingEnabled())
	{
		return false;
	}

	// Restrict to instancing paths where a new object may be constructed for the current value.
	const bool bDoNotCreateNewInstances = !!(Flags & EInstancePropertyValueFlags::DoNotCreateNewInstance);
	const bool bIsInstancingTemplatesOnly = !!(InstancingOptions & EObjectInstancingGraphOptions::InstanceTemplatesOnly);
	if (bDoNotCreateNewInstances || bIsInstancingTemplatesOnly)
	{
		return false;
	}

	// Defer to normal instancing for cases that always replace the current value - only handle cases where it might leave the reference as-is.
	const bool bIsExplicitlyInstanced = !!(Flags & EInstancePropertyValueFlags::CausesInstancing);
	if (bIsExplicitlyInstanced
		|| CurrentValue->GetClass()->HasAnyClassFlags(CLASS_DefaultToInstanced))
	{
		// Explicitly instanced properties and DefaultToInstanced types are resolved by GetInstancedSubobject() against the default basis that
		// the owner's archetype holds for the property. As long as that basis exists within the source graph, it will resolve to a unique instance,
		// and the current value is always discarded, regardless of the value that was serialized. So there is no need to duplicate the reference here.
		if (SubObjectTemplate && SubObjectTemplate->IsIn(SourceRoot))
		{
			return false;
		}
	}
	else if (!Owner->GetClass()->ShouldUseDynamicSubobjectInstancing())
	{
		// Non-explicitly instanced values are only handled for owner types that use "dynamic" instancing. Otherwise, a non-instanced value will
		// always preserve the current value as a reference, even to a foreign template, to maintain backwards-compatibility with legacy BPs, etc.
		return false;
	}

	// Restrict to subobject /archetypes/ (templates) at any level. Direct references to /instanced/ subobjects are otherwise allowed between owners.
	if (!CurrentValue->IsTemplateForSubobjects())
	{
		return false;
	}

	// Allow references within the owner's scope. For example, the owner might be a prefab or an archetype within a prefab, which can reference its own graph.
	if (CurrentValue->IsIn(Owner) || Owner->IsIn(CurrentValue))
	{
		return false;
	}

	// Find the outermost archetype or CDO that this value's own template lineage is rooted in.
	UObject* TemplateRoot = nullptr;
	for (UObject* Iter = CurrentValue; Iter && !Iter->IsA<UPackage>(); Iter = Iter->GetOuter())
	{
		if (Iter->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
		{
			TemplateRoot = Iter;
		}
	}

	// A free-standing template with nothing above it (e.g. an inherited component template override) has no foreign root to speak of.
	if (!TemplateRoot || TemplateRoot == CurrentValue)
	{
		return false;
	}

	// Assume references within the same authored graph are not foreign aliases: the same package, or the same outermost object,
	// since an object stored in an external package (one file per entity) still belongs to the graph of the object it is outered to.
	if (TemplateRoot->GetPackage() == Owner->GetPackage() || TemplateRoot->GetOutermostObject() == Owner->GetOutermostObject())
	{
		return false;
	}

	// Verse modules are currently an exception - module classes are not instanced, and references to subobject templates are shared read-only state.
	// @todo - Make this more of a generic attribute to decouple from the UVerseClass dependency. Could be part of a future copy-on-write abstraction?
	if (const UVerseClass* VerseClass = Cast<UVerseClass>(TemplateRoot->GetClass()))
	{
		if (VerseClass->IsVerseModule())
		{
			return false;
		}
	}

	// Allow references that resolve through the owner's own archetype chain back to this template's root.
	UObject* OwnerArchetype = Owner->GetArchetype();
	while (OwnerArchetype)
	{
		if (OwnerArchetype == TemplateRoot || OwnerArchetype->IsIn(TemplateRoot))
		{
			return false;
		}

		UObject* NextArchetype = OwnerArchetype->GetArchetype();
		if (NextArchetype == OwnerArchetype)
		{
			break;
		}

		OwnerArchetype = NextArchetype;
	}

	// Duplicating the value constructs and serializes objects. It's expected that this code path should only be reachable on
	// the game thread, or for an owner that is still in the construction phase during an async load - or it's not thread safe.
	if (!(IsInGameThread() || (IsInAsyncLoadingThread() && Owner->HasAnyInternalFlags(EInternalObjectFlags::AsyncLoadingPhase1))))
	{
		ensureMsgf(false, TEXT("Unable to duplicate invalid reference to: %ls, from owner: %ls (not thread safe)"), *CurrentValue->GetPathName(), *Owner->GetPathName());
		return false;
	}

	// If the reference graph is not fully loaded, that could duplicate non-loaded state, and saving will make that permanent.
	// @todo - In practice this has not been observed, so for now, ensure() to catch existing cases, and do not allow duplication.
	bool bNeedsLoad = CurrentValue->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad | RF_NeedPostLoadSubobjects);
	if (!bNeedsLoad)
	{
		TArray<UObject*> CurrentSubObjects;
		GetObjectsWithOuter(CurrentValue, CurrentSubObjects);
		for (UObject* SubObject : CurrentSubObjects)
		{
			if (SubObject->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad | RF_NeedPostLoadSubobjects))
			{
				bNeedsLoad = true;
				break;
			}
		}
	}

	if (bNeedsLoad)
	{
		ensureMsgf(false, TEXT("Unable to duplicate invalid reference to: %ls (still pending load), from owner: %ls"), *CurrentValue->GetPathName(), *Owner->GetPathName());
		return false;
	}

	return true;
}

UObject* FObjectInstancingGraph::DuplicateCurrentValue(TNotNull<UObject*> CurrentValue, TNotNull<UObject*> Owner)
{
	FName NewName = CurrentValue->GetFName();

	// Names are checked against the archetype that the duplicate will actually resolve against, as well as the source the graph
	// instances this owner from if it differs, since normal instancing would later construct its subobjects using those same names.
	UObject* OwnerArchetype = Owner->GetArchetype();
	UObject* OwnerSource = DestinationToSourceMap.FindRef(Owner);
	auto IsNameInUse = [Owner, OwnerArchetype, OwnerSource](FName InName)
	{
		return FindObjectFast<UObject>(Owner, InName) != nullptr
			|| (OwnerArchetype && FindObjectFast<UObject>(OwnerArchetype, InName) != nullptr)
			|| (OwnerSource && OwnerSource != OwnerArchetype && FindObjectFast<UObject>(OwnerSource, InName) != nullptr);
	};

	// Find a unique name if anything already holds this one, either at the owner's scope or as a default basis on its archetype.
	// The duplicate is not an instance of that basis, so it must not claim the name that the owner would resolve that basis by.
	const UClass* NewClass = CurrentValue->GetClass();
	while (IsNameInUse(NewName))
	{
		NewName = MakeUniqueObjectName(Owner, NewClass, NewName);
	}

	// Keep flags consistent with how the instancing path would apply them.
	FObjectDuplicationParameters DuplicationParams = InitStaticDuplicateObjectParams(CurrentValue, Owner, NewName);
	DuplicationParams.FlagMask = (EObjectFlags)(RF_Transient | RF_TextExportTransient);
	DuplicationParams.ApplyFlags = Owner->GetMaskedFlags(RF_PropagateToSubObjects);

	// Duplicate the referenced object into the current owner's scope as a unique subobject with the same data. Since it never
	// takes the name of a default basis, the archetype for the new instance will always resolve to the CDO for the source type.
	UObject* DuplicatedValue = StaticDuplicateObjectEx(DuplicationParams);
	check(DuplicatedValue);

	// With the CDO as its archetype, there is no meaningful default for the duplicate's state to be recorded against. Override
	// everything on it so that the value is serialized self-contained, rather than relying on defaults it will not resolve to.
	FOverridableManager::Get().OverrideAllObjectProperties(DuplicatedValue);

	// This is now a unique value and it no longer needs to be instanced for this owner. The duplicate is intentionally not
	// registered with the instancing graph, since its archetype cannot be mapped to the source object. This means that other
	// properties that reference the same source object will be replaced with their own reference to another unique copy of it,
	// because the source object itself is not allowed to be referenced as a shared value.
	return DuplicatedValue;
}