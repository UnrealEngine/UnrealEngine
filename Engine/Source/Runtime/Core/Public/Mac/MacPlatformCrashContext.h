// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Apple/ApplePlatformCrashContext.h"

struct FMacCrashContext : public FApplePlatformCrashContext
{
	/** Constructor */
	CORE_API FMacCrashContext(ECrashContextType InType, const TCHAR* InErrorMessage);

	static CORE_API void SetHandler(UE::HAL::FCrashHandlerFunction CrashHandler);

	/** Copies the PLCrashReporter minidump */
	CORE_API void CopyMinidump(char const* OutputPath, char const* InputPath) const;

	/** Generates the ensure/crash info into the given folder */
	CORE_API void GenerateInfoInFolder(char const* const InfoFolder) const;
	
	/** Generates crash or ensure information for reporter */
	CORE_API void GenerateInfoAndLaunchCrashReporter(bool IsCrash /* false means ensure */) const;
	
	/** Generates information for crash reporter */
	CORE_API void GenerateCrashInfoAndLaunchReporter() const;
	
	/** Generates information for ensures sent via the CrashReporter */
	CORE_API void GenerateEnsureInfoAndLaunchReporter() const;

	/** Captures all information about all threads */
	CORE_API void CaptureAllThreadContext(uint32 ThreadIdEnteredOn) const;

protected:
	CORE_API virtual bool GetPlatformAllThreadContextsString(FString& OutStr) const override;
	virtual void AddPlatformSpecificProperties() const override;

private:
	/** Captured on the reporting thread, before stack walking or crash serialization can reenter Cocoa. */
	uint64 CocoaThreadCallState;
	double CocoaThreadCallWaitSeconds;

	void AddThreadContext(
		uint32 ThreadIdEnteredOn, 
		uint32 ThreadId,
		const FString& ThreadName,
		const TArray<FCrashStackFrame>& PortableCallStack) const;

	/**
	* <Thread>
	*   <CallStack>...</CallStack>
	*   <IsCrashed>...</IsCrashed>
	*   <Registers>...</Registers>
	*   <ThreadID>...</ThreadID>
	*   <ThreadName>...</ThreadName>
	* </Thead>
	* <Thread>...</Thread>
	* ...
	*/
};

typedef FMacCrashContext FPlatformCrashContext;
