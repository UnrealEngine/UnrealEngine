// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectHandleDefines.h"

class ITargetPlatform;

#define UE_WITH_PACKAGE_ACCESS_TRACKING UE_WITH_OBJECT_HANDLE_TRACKING

#if UE_WITH_PACKAGE_ACCESS_TRACKING
#define UE_TRACK_REFERENCING_PACKAGE_SCOPED(Object, OpName) PackageAccessTracking_Private::FPackageAccessRefScope ANONYMOUS_VARIABLE(PackageAccessTracker_)(Object, OpName);
#define UE_TRACK_REFERENCING_PACKAGE_DELAYED_SCOPED(TrackerName, OpName) TOptional<PackageAccessTracking_Private::FPackageAccessRefScope> TrackerName; FName TrackerName##_OpName(OpName);
#define UE_TRACK_REFERENCING_PACKAGE_DELAYED(TrackerName, Package) if (TrackerName) TrackerName->SetPackageName(Package->GetFName()); else TrackerName.Emplace(Package->GetFName(), TrackerName##_OpName);
#define UE_TRACK_REFERENCING_PLATFORM_SCOPED(TargetPlatform) PackageAccessTracking_Private::FPackageAccessRefScope ANONYMOUS_VARIABLE(PackageAccessTracker_)(TargetPlatform);
#define UE_TRACK_REFERENCING_OPNAME_SCOPED(OpName) PackageAccessTracking_Private::FPackageAccessRefScope ANONYMOUS_VARIABLE(PackageAccessTracker_)(OpName);
#define UE_TRACK_REFERENCING_PACKAGE_DECLARE_SCOPE_VARIABLE(VariableName) TOptional<PackageAccessTracking_Private::FPackageAccessRefScope> VariableName;
#define UE_TRACK_REFERENCING_PACKAGE_ACTIVATE_SCOPE_VARIABLE(VariableName, Object, OpName) check(!VariableName.IsSet()); VariableName.Emplace(Object, OpName);
#define UE_TRACK_REFERENCING_PACKAGE_DEACTIVATE_SCOPE_VARIABLE(VariableName) VariableName.Reset();
#else
#define UE_TRACK_REFERENCING_PACKAGE_SCOPED(Package, OpName)
#define UE_TRACK_REFERENCING_PACKAGE_DELAYED_SCOPED(TrackerName, OpName)
#define UE_TRACK_REFERENCING_PACKAGE_DELAYED(TrackerName, Package)
#define UE_TRACK_REFERENCING_PLATFORM_SCOPED(TargetPlatform)
#define UE_TRACK_REFERENCING_OPNAME_SCOPED(OpName)
#define UE_TRACK_REFERENCING_PACKAGE_DECLARE_SCOPE_VARIABLE(VariableName)
#define UE_TRACK_REFERENCING_PACKAGE_ACTIVATE_SCOPE_VARIABLE(VariableName, Object, OpName)
#define UE_TRACK_REFERENCING_PACKAGE_DEACTIVATE_SCOPE_VARIABLE(VariableName)
#endif //UE_WITH_PACKAGE_ACCESS_TRACKING

// Cook-specific AccessTracking Scopes
#if WITH_EDITOR && UE_WITH_PACKAGE_ACCESS_TRACKING
/**
 * Specify that within the current scope, dereferenced TObjectPtrs cause a dependency on the specified
 * ResultProjection of the dereferenced object and package, instead of the outer scope's projection or the default
 * projection of UE::Cook::ResultProjection::All. ProjectionName must be either one of the generic terms provided
 * in UE::Cook::ResultProjection or it must be a name declared as a result projection by one of the objects in
 * the target package.
 */
#define UE_COOK_RESULTPROJECTION_SCOPED(ProjectionName) \
	PackageAccessTracking_Private::FPackageAccessRefScope ANONYMOUS_VARIABLE(PackageAccessTracker_)( \
		PackageAccessTracking_Private::FPackageAccessRefScope::CookResultProjectionType, ProjectionName)

/**
 * Record nothing for the package in scope: no TObjectPtr, config, cached-config or AssetRegistry reads, and warnings
 * and errors logged here are not stored for incremental cook replay, including by tasks launched here. Nested scopes
 * record again only if they name their own package with a build op (load, save or NAME_CookerBuildObject), and store
 * their own logs; nested scopes that only set an op keep recording and log storage disabled.
 */
#define UE_COOK_DISABLE_PACKAGE_ACCESS_TRACKING_SCOPED() UE_COOK_RESULTPROJECTION_SCOPED(UE::Cook::ResultProjection::None)

/**
 * Store the warnings and errors logged in the current scope on PackageName for incremental cook replay. Reads made
 * directly in the scope are not recorded on PackageName. For code that finishes work of a package from inside another
 * package's scope or a UE_COOK_DISABLE_PACKAGE_ACCESS_TRACKING_SCOPED scope. Does nothing if PackageName is None.
 */
#define UE_COOK_STORE_LOGS_ON_PACKAGE_SCOPED(PackageName) \
	PackageAccessTracking_Private::FPackageLogScope ANONYMOUS_VARIABLE(PackageLogScope_)(PackageName)

#else
#define UE_COOK_RESULTPROJECTION_SCOPED(ProjectionName)
#define UE_COOK_DISABLE_PACKAGE_ACCESS_TRACKING_SCOPED()
#define UE_COOK_STORE_LOGS_ON_PACKAGE_SCOPED(PackageName)
#endif //WITH_EDITOR && UE_WITH_PACKAGE_ACCESS_TRACKING

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#if UE_WITH_PACKAGE_ACCESS_TRACKING
namespace UE { struct FInheritedContextExtension; class FInheritedContextExtensionScope; }

namespace PackageAccessTracking_Private
{
	struct FTrackedData
	{
		/** Standard constructor; sets variables from DirectData passed to a FPackageAccessRefScope. */
		COREUOBJECT_API FTrackedData(FName PackageNameIn, FName InOpName, FName InCookResultProjection,
			const ITargetPlatform* InTargetPlatform, const UObject* InObject);

		/** Direct-init constructor; copies all fields as-is without recomputing BuildOpName via IsBuildOpName. */
		COREUOBJECT_API FTrackedData(FName InPackageName, FName InOpName, FName InBuildOpName,
			FName InCookResultProjection, const ITargetPlatform* InTargetPlatform, const UObject* InObject);

		/** Accumulating constructor; sets new AccumulatedData by combining DirectData with Outer's AccumulatedData. */
		COREUOBJECT_API FTrackedData(FTrackedData& DirectData, FTrackedData* OuterAccumulatedData);

		FName PackageName;
		FName OpName;
		FName BuildOpName;
		FName CookResultProjection;
		const UObject* Object = nullptr;
		const ITargetPlatform* TargetPlatform = nullptr;
	};

	class FPackageAccessRefScope
	{
	public:
		COREUOBJECT_API FPackageAccessRefScope(FName InPackageName, FName InOpName);
		COREUOBJECT_API FPackageAccessRefScope(const UObject* InObject, FName InOpName);
		COREUOBJECT_API FPackageAccessRefScope(FName InOpName);
		COREUOBJECT_API FPackageAccessRefScope(const ITargetPlatform* InTargetPlatform);
		enum ECookResultProjectionType
		{
			CookResultProjectionType,
		};
		COREUOBJECT_API FPackageAccessRefScope(ECookResultProjectionType, FName InCookResultProjection);

		COREUOBJECT_API ~FPackageAccessRefScope();

		COREUOBJECT_API void SetPackageName(FName InPackageName);

		UE_FORCEINLINE_HINT FName GetPackageName() const { return DirectData.PackageName; }
		UE_FORCEINLINE_HINT FName GetOpName() const { return DirectData.OpName; }
		UE_FORCEINLINE_HINT FPackageAccessRefScope* GetOuter() const { return Outer; }
		UE_FORCEINLINE_HINT const ITargetPlatform* GetTargetPlatform() const { return DirectData.TargetPlatform; }
		UE_FORCEINLINE_HINT FName GetCookResultProjection() const { return DirectData.CookResultProjection; }

		static COREUOBJECT_API FPackageAccessRefScope* GetCurrentThreadScope();
		static COREUOBJECT_API FTrackedData* GetCurrentThreadAccumulatedData();
	private:
		COREUOBJECT_API FPackageAccessRefScope(FName InPackageName, FName InOpName, FName InCookResultProjection,
			const ITargetPlatform* InTargetPlatform, const UObject* InObject);

		// Tag type + constructor for restoring from inherited context
		struct FInheritedContextTag { explicit FInheritedContextTag() = default; };
		COREUOBJECT_API explicit FPackageAccessRefScope(FInheritedContextTag,
			FName InPackageName, FName InOpName, FName InBuildOpName,
			FName InCookResultProjection, const UObject* InObject,
			const ITargetPlatform* InTargetPlatform);

		// Extension factory (lambdas inside have private access)
		static UE::FInheritedContextExtension& GetInheritedContextExtension();

		FTrackedData DirectData;
		FTrackedData AccumulatedData;
		FPackageAccessRefScope* Outer = nullptr;
		// Extension scope, active only for outermost scope per thread
		TUniquePtr<UE::FInheritedContextExtensionScope> InheritedExtensionScope;
		static thread_local FPackageAccessRefScope* CurrentThreadScope;
	};

#if WITH_EDITOR
	/** The scope of UE_COOK_STORE_LOGS_ON_PACKAGE_SCOPED. */
	class FPackageLogScope
	{
	public:
		COREUOBJECT_API explicit FPackageLogScope(FName PackageName);

	private:
		TOptional<FPackageAccessRefScope> Scope;
	};

	/**
	 * Returns whether the cooker has committed PackageName for TargetPlatform, or for every session platform if
	 * TargetPlatform is null. Its build dependencies have then already been collected, so records made for it are not
	 * used. Returns false off the game thread and when no cooker has set the query.
	 */
	COREUOBJECT_API bool IsReferencerCommitted(FName PackageName, const ITargetPlatform* TargetPlatform);

	/** Set by the cooker for its lifetime, on the game thread. Pass an empty function to clear it. */
	COREUOBJECT_API void SetIsReferencerCommittedQuery(TFunction<bool(FName, const ITargetPlatform*)>&& Query);
#endif
};
#endif // UE_WITH_PACKAGE_ACCESS_TRACKING

