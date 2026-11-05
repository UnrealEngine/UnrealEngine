// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR
#include "Containers/Array.h"
#include "Cooker/CookDependency.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectSaveContext.h"

class ITargetPlatform;
class UClass;
class UObject;
namespace UE::Cook { class ICookInfo; }
#endif // WITH_EDITOR

#if WITH_EDITOR

namespace UE::Cook
{

/**
 * The list of possible events that the cooker can call on UObjects during load/transform/save. Native UObject
 * classes can respond to these events by overriding UObject::OnCookEvent. All UObject classes should call their Super
 * class's version of the function during their call.
 */
enum class ECookEvent : uint32
{
	/**
	 * Called when saving the package to fetch the list of build and runtime dependencies required by the object that
	 * are not automaticallyd detected and need to be manually declared. For example, a dependency on an AssetRegistry
	 * query, or a runtime dependency for platforms that enabled Nanite materials on the nanite material that is
	 * declared as editoronly for non-Nanite-enabled platforms. When called for objects in packages being saved for th
	 * cook, it is calledfor each object immediately after PreSave on that object.
	 * 
	 * This event is also called on objects in packages that are transitive build dependencies of other packages but
	 * are not cooked themselves. For example, a DataTable can include another DataTable, and needs to depend on all of the
	 * dependencies of the DataTable it includes, but the DataTable it includes is not needed at runtime. When called for
	 * objects in these build dependency packages, it is called by itself, with no BeginCacheForCookedPlatformData,
	 * PreSave, or save-Serialize functions being called on the Object.
	 * 
	 * This event is also be called when NOT cooking. In that case, it provides the UObject a way to declare build
	 * dependencies that are registered with the AssetRegistry and cause propagation of AssetManager chunk assignments
	 * without causing the target to be cooked. @see UE::Cook::FCookEventContext::AddLoadBuildDependency.
	 * 
	 * UObjects that need to declare dependencies should call the Add*Dependency functions on the
	 * UE::Cook::FCookEventContext passed into UObject::OnCookEvent.
	 * 
	 * This event is called from gamethread only and does not require subscribers to FCoreUObjectDelegates::OnCookEvent
	 * to be threadsafe.
	 */
	PlatformCookDependencies,

	/**
	 * Called during cook saves to decide whether an object of the class needs to be cooked for the target platform.
	 * Called only on the class default object of native classes; for an object of a non-native class it is called on
	 * the class default object of its closest native superclass. The object being decided is GetTargetObject(), which
	 * is null when only the class is known, for example for the target of a SoftObjectPath that is not loaded.
	 *
	 * Classes report their decision by calling SetNeedsCook, or SetNeedsCookInGame, SetNeedsCookOnServer, and
	 * SetNeedsCookOnClient for the separate parts of the decision, and then calling Super if they have not fully
	 * decided. When GetTargetObject() is null and the decision depends on data in the object, report
	 * ENeedsCook::NeedsInstanceData. Values that no class reports are decided by UObject::OnCookEvent from
	 * IsEditorOnly, NeedsLoadForClient, NeedsLoadForServer, and NeedsLoadForTargetPlatform, called on
	 * GetTargetObject(), or on the class default object if GetTargetObject() is null.
	 * 
	 * This event is called from task threads when the cooker is cooking multithreaded; subscribers to
	 * FCoreUObjectDelegates::OnCookEvent must be threadsafe when handling this event.
	 */
	NeedsCook,
};

/**
 * Context structure to provide information about the cook and the event being called on an object during
 * UObject::OnCookEvent, and to receive output from those events. The available input and output depend on the event
 * being called, @see UE::Cook::ECookEvent.
 */
class FCookEventContext
{
public:
	explicit FCookEventContext(FObjectSaveContextData& InData)
		: Data(InData)
	{
	}
	FCookEventContext(const UE::Cook::FCookEventContext& Other)
		: Data(Other.Data)
	{
	}

	/**
	 * Report whether this OnCookEvent was called during a cook. Some cook events (such as
	 * UE::Cook::PlatformCookDependencies) can also be called during editor saves of a package.
	 */
	bool IsCooking() const;
	/**
	 * Return the CookInfo that provides information about the overall cook. Returns null if not cooking.
	 * Can sometimes be null even if IsCooking is true. (TODO: Fix these cases, make it guaranteed not null.)
	 */
	ICookInfo* GetCookInfo() const;
	/**
	 * Return the TargetPlatform on behalf of which the event was called on the UObject. In multiprocess cooks,
	 * this will be the specific platform being saved; each platform will get its own call. Non-null if and only if
	 * IsCooking().
	 */
	const ITargetPlatform* GetTargetPlatform() const;

	/**
	 * Available during the event UE::Cook::PlatformCookDependencies, ignored in other events.
	 * 
	 * Add the given FCookDependency to the build dependencies for the package being cook-saved. Incremental cooks will
	 * invalidate the package and recook it if the CookDependency changes. Other packages that incorporate the loaded
	 * data of the package into their own cooked results will also be recooked if this build dependency changes.
	 * Calling this function during editor save (rather than cook save) has another meaning. It is ignored for
	 * FCookDependency of type other than FCookDependency::Package, but for FCookDependency::Package it identifies
	 * a reference that propagates chunk management in the AssetRegistry, but does not cause its target to be cooked.
	 */
	COREUOBJECT_API void AddLoadBuildDependency(FCookDependency CookDependency);
	/**
	 * Available during the event UE::Cook::PlatformCookDependencies, ignored in other events.
	 * 
	 * Add the given FCookDependency to the build dependencies for the package being cook-saved. Incremental cooks will
	 * invalidate the package and recook it if the CookDependency changes.
	 */
	COREUOBJECT_API void AddSaveBuildDependency(FCookDependency CookDependency);
	/**
	 * Available during the event UE::Cook::PlatformCookDependencies, ignored in other events.
	 * 
	 * Report that the given PackageName is a runtime dependency of the current package and needs to be cooked.
	 */
	COREUOBJECT_API void AddRuntimeDependency(FSoftObjectPath PackageName);
	/**
	 * Available during the event UE::Cook::PlatformCookDependencies, ignored in other events.
	 * 
	 * Serialize an object to find all packages that it references, and AddCookRuntimeDependency for each one.
	 */
	COREUOBJECT_API void HarvestCookRuntimeDependencies(UObject* HarvestReferencesFrom);

	/**
	 * Available during the event ECookEvent::NeedsCook. Returns the object whose NeedsCook is being decided, or null if
	 * only its class is known.
	 */
	UObject* GetTargetObject() const;
	/** Returns whether the target platform runs a server. Returns false if not cooking. */
	COREUOBJECT_API bool IsCookingServer() const;
	/** Returns whether the target platform runs a client. Returns false if not cooking. */
	COREUOBJECT_API bool IsCookingClient() const;
	/** Returns whether the target platform loads editor objects. Returns false if not cooking. */
	COREUOBJECT_API bool IsCookingEditor() const;

	/**
	 * Available during the event ECookEvent::NeedsCook. Set the decision for the target platform, overriding the
	 * separate parts of the decision.
	 */
	void SetNeedsCook(ENeedsCook InNeedsCook);
	ENeedsCook GetNeedsCook() const;
	/**
	 * Available during the event ECookEvent::NeedsCook. Set whether the object is used in game, the inverse of
	 * IsEditorOnly. Used only for target platforms that do not load editor objects. Even if this is set to Yes, the
	 * object might still be excluded from the cook for the game on a given TargetPlatform by the other NeedsCook
	 * functions that vary between TargetPlatforms.
	 */
	void SetNeedsCookInGame(ENeedsCook InNeedsCook);
	ENeedsCook GetNeedsCookInGame() const;
	/** Available during the event ECookEvent::NeedsCook. Set whether the object is needed on servers. */
	void SetNeedsCookOnServer(ENeedsCook InNeedsCook);
	ENeedsCook GetNeedsCookOnServer() const;
	/** Available during the event ECookEvent::NeedsCook. Set whether the object is needed on clients. */
	void SetNeedsCookOnClient(ENeedsCook InNeedsCook);
	ENeedsCook GetNeedsCookOnClient() const;

private:
	FObjectSaveContextData& Data;
};

/**
 * Class metadata key set by the UCLASS specifier of the same name. A class declares
 * UCLASS(NeedsCookRequiresInstanceData) to report that its NeedsCook decision is instance-specific rather than uniform
 * across all instances of the class, and so must be computed from an instance rather than from the class default
 * object. NeedsCook is determined for an object by IsEditorOnly, NeedsLoadForServer, NeedsLoadForClient,
 * NeedsLoadForTargetPlatform, and ITargetPlatform->AllowsObject; if any of these virtual functions on a class read
 * instance data from the object, the class must declare the specifier.
 *
 * Read it with UClass::GetBoolMetaDataHierarchical: the specifier is inherited, so once a class declares it no
 * subclass can rescind it, and the default for a class whose parent chain does not declare it is false.
 */
extern COREUOBJECT_API const FName MD_NeedsCookRequiresInstanceData;

} // namespace UE::Cook

namespace UE::Cook::Private
{

/**
 * Diagnostic helper: returns true if SavePackage's cook-need verdict for Instance differs from the verdict for the
 * class default object of Class (i.e. the class's cook-need is actually instance-specific). Used to detect classes
 * that vary per instance but are missing UCLASS(NeedsCookRequiresInstanceData).
 */
COREUOBJECT_API bool DoesNeedsCookVaryForInstance(UClass* Class, UObject* Instance,
	const ITargetPlatform* TargetPlatform);

} // namespace UE::Cook::Private


///////////////////////////////////////////////////////
// Inline implementations
///////////////////////////////////////////////////////


namespace UE::Cook
{

inline bool FCookEventContext::IsCooking() const
{
	return Data.TargetPlatform != nullptr;
}

inline ICookInfo* FCookEventContext::GetCookInfo() const
{
	return Data.CookInfo;
}

inline const ITargetPlatform* FCookEventContext::GetTargetPlatform() const
{
	return Data.TargetPlatform;
}

inline UObject* FCookEventContext::GetTargetObject() const
{
	return Data.Object;
}

inline void FCookEventContext::SetNeedsCook(ENeedsCook InNeedsCook)
{
	Data.NeedsCook = InNeedsCook;
}

inline ENeedsCook FCookEventContext::GetNeedsCook() const
{
	return Data.NeedsCook;
}

inline void FCookEventContext::SetNeedsCookInGame(ENeedsCook InNeedsCook)
{
	Data.NeedsCookInGame = InNeedsCook;
}

inline ENeedsCook FCookEventContext::GetNeedsCookInGame() const
{
	return Data.NeedsCookInGame;
}

inline void FCookEventContext::SetNeedsCookOnServer(ENeedsCook InNeedsCook)
{
	Data.NeedsCookOnServer = InNeedsCook;
}

inline ENeedsCook FCookEventContext::GetNeedsCookOnServer() const
{
	return Data.NeedsCookOnServer;
}

inline void FCookEventContext::SetNeedsCookOnClient(ENeedsCook InNeedsCook)
{
	Data.NeedsCookOnClient = InNeedsCook;
}

inline ENeedsCook FCookEventContext::GetNeedsCookOnClient() const
{
	return Data.NeedsCookOnClient;
}

} // namespace UE::Cook

#endif // WITH_EDITOR
