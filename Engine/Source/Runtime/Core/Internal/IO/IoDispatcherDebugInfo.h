// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#ifndef UE_WITH_IODISPATCHER_DEBUG_INFO
	#define UE_WITH_IODISPATCHER_DEBUG_INFO (!UE_BUILD_SHIPPING && !IS_PROGRAM)
#endif // UE_WITH_IODISPATCHER_DEBUG_INFO

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Features/IModularFeature.h"
#include "Internationalization/Text.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/Tuple.h"
#include "UObject/NameTypes.h"

/**
 * A debug/development reporting system for the I/O Dispatcher system.
 *
 * This system is designed to be development only and is not expected to be run in shipping. It is entirely compiled out
 * when UE_WITH_IODISPATCHER_DEBUG_INFO is 0.
 */
namespace UE::IoDispatcherDebug
{

/** Describes the type of file that was mounted. */
enum class EMountFileType : uint8
{
	Pak = 0,
	IoStoreToc,
	OnDemandToc,
	Other,
};

/** Describes the state of the mounted file. */
enum class EMountState : uint8
{
	Mounted = 0,
	Unmounted,
	Pending,
	Failed,
	Excluded,
};

/** Why a file is Pending, Failed or Excluded. */
enum class EMountStateReason : uint8
{
	None = 0,
	/** Excluded by the startup pak wildcard. */
	StartupWildcard,
	/** Excluded by a command line switch such as -SkipOptionalPakFiles. The switch is reported in FMountFileRecord::Details. */
	CommandLine,
	/** The platform reported the file as not installed. */
	NotInstalled,
	/** Waiting for an encryption key. */
	EncryptionKey,
	/** On-demand only: waiting for a host group. */
	HostGroup,
	/** A mount was attempted and failed. */
	MountError,
};

/** On-demand container flags. Typed because tools make decisions on them. */
enum class EMountOnDemandFlags : uint8
{
	None = 0,
	StreamOnDemand = 1 << 0,
	InstallOnDemand = 1 << 1,
	VirtuallyUnmounted = 1 << 2,
};
ENUM_CLASS_FLAGS(EMountOnDemandFlags);

/** A full description of a mounted file. */
struct FMountFileRecord
{
	/** Full path, extension included. */
	FString Path;
	FString MountId;

	int32 Order = INDEX_NONE;

	EMountFileType Type = EMountFileType::Other;
	EMountState State = EMountState::Unmounted;
	EMountStateReason Reason = EMountStateReason::None;
	EMountOnDemandFlags OnDemandFlags = EMountOnDemandFlags::None;

	/** Display-only extras such as the mount point. Tools print these and never parse them. */
	TArray<TPair<FString, FString>> Details;
};

/** Everything one provider reported in one call to IIoDispatcherDebugInfoProvider::GatherMountInfo. */
struct FMountInfoSummary
{
	TArray<FMountFileRecord> Files;
	/** Provider-level values such as "StartupWildcard" or "PakFolder". A key may appear more than once. */
	TArray<TPair<FString, FString>> Properties;
};

/** Passed to IIoDispatcherDebugInfoProvider::GatherMountInfo and used to build the FMountInfoSummary. */
class FMountInfoBuilder
{
public:
	explicit FMountInfoBuilder(FMountInfoSummary& InMountInfo)
		: MountInfo(InMountInfo)
	{
	}

	CORE_API void AddFile(FMountFileRecord&& Record);
	CORE_API void AddProperty(FString Key, FString Value);

private:
	FMountInfoSummary& MountInfo;
};

struct FActionInfo
{
	/** Provider-defined, e.g. "Mount" or "Unmount". */
	FName ActionName;
	FText DisplayName;
	/** True for actions that remove content that may be in use. The tool decides what that means for its own policy. */
	bool bDestructive = false;
	/** Shown to the user before a destructive action runs. */
	FString Warning;
};

/** How to reverse an action. Built by the provider, because only it knows how to restore its own state. */
struct FActionUndo
{
	FName ActionName;
	FString TargetId;
	/** Passed back to IIoDispatcherDebugInfoProvider::ExecuteAction, e.g. "Order" or "MountId". */
	TArray<TPair<FString, FString>> Params;
};

struct FActionResult
{
	bool bSucceeded = false;
	FString Message;
	/** Set when the action can be undone. */
	TOptional<FActionUndo> Undo;
};

class IIoDispatcherDebugInfoProvider : public IModularFeature
{
public:
	/** Modular feature name that providers register under: "IoDispatcherDebugInfoProvider". */
	static CORE_API const FName FeatureName;

	virtual ~IIoDispatcherDebugInfoProvider() = default;

	virtual FName GetProviderName() const = 0;

	/** Called on the game thread. Tools may call it repeatedly while open, so keep it reasonably cheap. Implementations take their own locks. */
	virtual void GatherMountInfo(FMountInfoBuilder& Builder) const = 0;

	/** Actions available for a target, identified by FMountFileRecord::Path. Providers that support no actions add none. */
	virtual void GetActions(const FString& TargetId, TArray<FActionInfo>& OutActions) const = 0;

	/** Runs an action. OnComplete is called on the game thread. */
	virtual void ExecuteAction(
		FName ActionName,
		const FString& TargetId,
		TConstArrayView<TPair<FString, FString>> Params,
		TUniqueFunction<void(FActionResult&&)>&& OnComplete) = 0;
};

} // namespace UE::IoDispatcherDebug

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
