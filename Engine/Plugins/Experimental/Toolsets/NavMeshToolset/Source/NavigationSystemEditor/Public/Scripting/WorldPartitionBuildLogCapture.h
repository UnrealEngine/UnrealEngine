// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"
#include "Internationalization/Regex.h"
#include "Misc/OutputDevice.h"

namespace UE::NavigationEditor
{

/**
 * Collects, while in scope, what the World Partition editor module logs about a failed builder run: the child's log path and the
 * child's Error and Fatal lines from the module's relay of its log, which the module frames under LogWorldPartitionEditor.
 * A script raise built with Describe carries them, where the module's own reason only points at the editor log.
 * Registered on GLog for the scope; reads one log category and leaves the editor log as it is.
 */
class FScopedWorldPartitionBuildLogCapture final : public FOutputDevice
{
public:
	/** Lines beyond this many are counted, not copied, into Describe's text. */
	static constexpr int32 MaxDescribedLines = 20;

	NAVIGATIONSYSTEMEDITOR_API FScopedWorldPartitionBuildLogCapture();
	NAVIGATIONSYSTEMEDITOR_API virtual ~FScopedWorldPartitionBuildLogCapture() override;

	/**
	 * Reason followed by the captured log path and error lines, at most MaxDescribedLines of them with a count of the rest.
	 * @param Reason the failure text the World Partition module reported
	 * @return Reason alone when nothing was captured
	 */
	NAVIGATIONSYSTEMEDITOR_API FString Describe(const FString& Reason) const;

	/** The child process log path, empty until the module's failure dump names it. */
	NAVIGATIONSYSTEMEDITOR_API FString GetLogPath() const;

	/** The child's error lines captured so far, the module's relay prefix removed. */
	NAVIGATIONSYSTEMEDITOR_API TArray<FString> GetErrorLines() const;

	//~ Begin FOutputDevice Interface
	NAVIGATIONSYSTEMEDITOR_API virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override;
	// an unbuffered device is called on whichever thread logs, hence Lock; a buffered one may not have been fed by the time Describe runs
	virtual bool CanBeUsedOnMultipleThreads() const override
	{
		return true;
	}
	//~ End FOutputDevice Interface

private:
	/** Compiled once per capture; only read, from whichever thread logs. */
	const FRegexPattern ChildVerbosityRegex;
	mutable FCriticalSection Lock;
	FString LogPath;
	TArray<FString> ErrorLines;
	/** Set from the path line to the end marker; only relayed lines inside are read. */
	bool bInsideDump = false;
};

} // namespace UE::NavigationEditor
